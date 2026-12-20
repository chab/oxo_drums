//
//  SampleFileIO.swift
//  OxoDrumsAudioUnit
//
//  Audio file reading for the sample library: any AVAudioFile-readable
//  format, at the file's NATIVE rate (HD: nothing is resampled, the engine
//  steps the file rate against the host rate), mono or stereo. Files with
//  more than two channels keep their first two. A stereo file whose channels
//  are identical is treated as mono (same rule as the recorder).
//  Writing is SampleWaveCodec's (float WAV).
//

import AVFoundation

enum SampleFileIOError: Error {
    case emptyFile
    case unreadableFile
}

enum SampleFileIO {

    /// Interleaved float frames, 1 or 2 channels.
    struct Sample {
        var samples: [Float]
        var channels: Int
        var sampleRate: Double

        var frameCount: Int { samples.count / max(channels, 1) }
    }

    /// The file at its native rate, untouched; stereo unless the source is
    /// mono (or a stereo file whose channels never differ).
    static func loadRaw(url: URL) throws -> Sample {
        let file = try AVAudioFile(forReading: url, commonFormat: .pcmFormatFloat32, interleaved: false)
        let frameCount = AVAudioFrameCount(file.length)
        guard frameCount > 0 else { throw SampleFileIOError.emptyFile }
        guard let buffer = AVAudioPCMBuffer(pcmFormat: file.processingFormat, frameCapacity: frameCount) else {
            throw SampleFileIOError.unreadableFile
        }
        try file.read(into: buffer)
        guard let data = buffer.floatChannelData, buffer.frameLength > 0 else {
            throw SampleFileIOError.emptyFile
        }

        let sourceChannels = Int(buffer.format.channelCount)
        let frames = Int(buffer.frameLength)
        let rate = file.processingFormat.sampleRate
        guard sourceChannels >= 2 else {
            return Sample(samples: Array(UnsafeBufferPointer(start: data[0], count: frames)), channels: 1, sampleRate: rate)
        }
        let left = data[0], right = data[1]
        var identical = true
        for frame in 0..<frames where left[frame] != right[frame] {
            identical = false
            break
        }
        if identical {
            return Sample(samples: Array(UnsafeBufferPointer(start: left, count: frames)), channels: 1, sampleRate: rate)
        }
        var interleaved = [Float](repeating: 0, count: frames * 2)
        for frame in 0..<frames {
            interleaved[frame * 2] = left[frame]
            interleaved[frame * 2 + 1] = right[frame]
        }
        return Sample(samples: interleaved, channels: 2, sampleRate: rate)
    }
}
