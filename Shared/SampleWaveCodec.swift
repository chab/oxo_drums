//
//  SampleWaveCodec.swift
//  Shared between the standalone app and the AU extension.
//
//  In-memory encode/decode of the embedded sample format. HD: audio is kept
//  at the SOURCE's rate and never requantized — the writer emits 32-bit
//  float WAV (rate in the header), the reader takes any RIFF/WAVE PCM
//  (8/16/24/32-bit int, 32/64-bit float, plain or EXTENSIBLE) so a file
//  dropped straight from a DAW is embedded as is. Every `SampleSlot
//  .sampleData` blob goes through here, so the UI (waveform, trim) and the
//  kernel (load) never touch files.
//

import Foundation

enum SampleWaveCodec {

    struct DecodedSample {
        var samples: [Float] // -1...1, interleaved if channels == 2
        var sampleRate: Int
        var channels: Int = 1

        var frameCount: Int { samples.count / max(channels, 1) }
    }

    // MARK: - Encoding

    /// 32-bit float WAV, mono or stereo interleaved.
    static func wavData(samples: [Float], sampleRate: Int, channels: Int = 1) -> Data {
        let ch = (channels == 2) ? 2 : 1
        let dataSize = samples.count * 4
        var wav = Data(capacity: 44 + dataSize)

        func append(_ string: String) { wav.append(contentsOf: string.utf8) }
        func append32(_ value: Int) {
            var v = UInt32(value).littleEndian
            withUnsafeBytes(of: &v) { wav.append(contentsOf: $0) }
        }
        func append16(_ value: Int) {
            var v = UInt16(value).littleEndian
            withUnsafeBytes(of: &v) { wav.append(contentsOf: $0) }
        }

        let blockAlign = ch * 4
        append("RIFF")
        append32(36 + dataSize)
        append("WAVE")
        append("fmt ")
        append32(16)
        append16(3) // IEEE float
        append16(ch)
        append32(sampleRate)
        append32(sampleRate * blockAlign)
        append16(blockAlign)
        append16(32) // bits per sample
        append("data")
        append32(dataSize)
        samples.withUnsafeBufferPointer { buffer in
            buffer.baseAddress.map { base in
                wav.append(UnsafeBufferPointer(
                    start: UnsafeRawPointer(base).assumingMemoryBound(to: UInt8.self),
                    count: dataSize))
            }
        }

        return wav
    }

    // MARK: - Decoding

    /// Tolerant chunk walk over a RIFF/WAVE blob. Integer PCM is scaled to
    /// -1...1 (full scale = 2^(bits-1)); a source with more than two channels
    /// keeps its first two.
    static func decode(_ data: Data) -> DecodedSample? {
        // Work on a raw buffer with local offsets (Data slices keep parent
        // indices, so plain subscripting is error-prone).
        return data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> DecodedSample? in
            guard raw.count >= 44 else { return nil }

            func u16(_ offset: Int) -> Int {
                Int(raw.loadUnaligned(fromByteOffset: offset, as: UInt16.self).littleEndian)
            }
            func u32(_ offset: Int) -> Int {
                Int(raw.loadUnaligned(fromByteOffset: offset, as: UInt32.self).littleEndian)
            }
            func tag(_ offset: Int) -> String {
                let bytes = [raw[offset], raw[offset + 1], raw[offset + 2], raw[offset + 3]]
                return String(bytes: bytes, encoding: .ascii) ?? ""
            }

            guard tag(0) == "RIFF", tag(8) == "WAVE" else { return nil }

            var sampleRate = 0
            var sourceChannels = 0
            var bitsPerSample = 0
            var isFloat = false
            var formatValid = false
            var pcmRange: Range<Int>?

            var offset = 12
            while offset + 8 <= raw.count {
                let chunkID = tag(offset)
                let chunkSize = u32(offset + 4)
                let bodyStart = offset + 8
                guard chunkSize >= 0, bodyStart + chunkSize <= raw.count else { break }

                if chunkID == "fmt ", chunkSize >= 16 {
                    var audioFormat = u16(bodyStart)
                    sourceChannels = u16(bodyStart + 2)
                    sampleRate = u32(bodyStart + 4)
                    bitsPerSample = u16(bodyStart + 14)
                    // WAVE_FORMAT_EXTENSIBLE hides the real format in the
                    // sub-format GUID's first two bytes.
                    if audioFormat == 0xFFFE, chunkSize >= 40 { audioFormat = u16(bodyStart + 24) }
                    isFloat = audioFormat == 3
                    let intBits = [8, 16, 24, 32].contains(bitsPerSample)
                    let floatBits = bitsPerSample == 32 || bitsPerSample == 64
                    formatValid = sourceChannels >= 1 &&
                        ((audioFormat == 1 && intBits) || (isFloat && floatBits))
                } else if chunkID == "data" {
                    pcmRange = bodyStart..<(bodyStart + chunkSize)
                }

                // Chunks are word-aligned.
                offset = bodyStart + chunkSize + (chunkSize % 2)
            }

            guard formatValid, sampleRate > 0, let pcmRange, !pcmRange.isEmpty else { return nil }

            let bytesPerValue = bitsPerSample / 8
            let frameBytes = bytesPerValue * sourceChannels
            let frames = pcmRange.count / frameBytes
            guard frames > 0 else { return nil }
            let channels = min(sourceChannels, 2)
            let base = pcmRange.lowerBound

            func value(at byteOffset: Int) -> Float {
                if isFloat {
                    if bitsPerSample == 64 {
                        return Float(Double(bitPattern: raw.loadUnaligned(fromByteOffset: byteOffset, as: UInt64.self).littleEndian))
                    }
                    return Float(bitPattern: raw.loadUnaligned(fromByteOffset: byteOffset, as: UInt32.self).littleEndian)
                }
                switch bitsPerSample {
                case 8: return (Float(raw[byteOffset]) - 128) / 128 // unsigned, 128 = silence
                case 16: return Float(Int16(bitPattern: UInt16(raw[byteOffset]) | (UInt16(raw[byteOffset + 1]) << 8))) / 32768
                case 24:
                    let bits = UInt32(raw[byteOffset]) << 8 | UInt32(raw[byteOffset + 1]) << 16 | UInt32(raw[byteOffset + 2]) << 24
                    return Float(Int32(bitPattern: bits) >> 8) / 8388608
                default:
                    return Float(Double(Int32(bitPattern: raw.loadUnaligned(fromByteOffset: byteOffset, as: UInt32.self).littleEndian)) / 2147483648)
                }
            }

            var samples = [Float](repeating: 0, count: frames * channels)
            for frame in 0..<frames {
                let frameStart = base + frame * frameBytes
                for channel in 0..<channels {
                    samples[frame * channels + channel] = value(at: frameStart + channel * bytesPerValue)
                }
            }
            return DecodedSample(samples: samples, sampleRate: sampleRate, channels: channels)
        }
    }

    /// Interleaved float samples (-1...1) for the kernel load.
    static func floatSamples(_ decoded: DecodedSample) -> [Float] {
        decoded.samples
    }

    /// One float per FRAME (-1...1) of a single channel (stereo display,
    /// one lane per channel). Mono: the only channel whatever is asked.
    static func channelFloatSamples(_ decoded: DecodedSample, channel: Int) -> [Float] {
        let channels = max(decoded.channels, 1)
        guard channels > 1 else { return decoded.samples }
        let frames = decoded.samples.count / channels
        let ch = min(max(channel, 0), channels - 1)
        return (0..<frames).map { decoded.samples[$0 * channels + ch] }
    }

    /// One float per FRAME (-1...1): stereo is mixed to mono so a display
    /// indexed in frames (markers, playhead) lines up with the picture.
    static func monoFloatSamples(_ decoded: DecodedSample) -> [Float] {
        let channels = max(decoded.channels, 1)
        guard channels > 1 else { return decoded.samples }
        let frames = decoded.samples.count / channels
        let scale = 1.0 / Float(channels)
        return (0..<frames).map { frame in
            var sum: Float = 0
            for channel in 0..<channels {
                sum += decoded.samples[frame * channels + channel]
            }
            return sum * scale
        }
    }
}
