#pragma once

// Portable fallback for the small subset of AudioToolbox/CoreMIDI types
// OxoDrumsAudioUnitDSPKernel.hpp needs on platforms without those headers
// (Windows - see the "Windows VST3 port" section of AGENTS.md). Only
// included when <AudioToolbox/AudioToolbox.h> is not available; mac/iOS
// keep using Apple's real headers/types unchanged.
//
// These types never cross an ABI/persistence boundary: the producer
// (OxoDrumsVst3Engine.h, building a MIDIUniversalMessage) and the consumer
// (the kernel's handleMIDI2VoiceMessage) always compile against the SAME
// definition in the SAME build. So this only needs to be SOURCE-compatible
// with the members actually referenced (matched to the compiler, not to
// Apple's header) - not byte-identical to Apple's real struct layout.
//
// The MIDI 2.0 enum values below come from the public Universal MIDI
// Packet spec (MIDI Association M2-104-UM, "MIDI 2.0 Channel Voice
// Messages": message type 0x4, status nibble NoteOff=0x8/NoteOn=0x9/
// ControlChange=0xB/PitchBend=0xE) - not copied from Apple's header.

#include <cstdint>

using AUAudioFrameCount = std::uint32_t;
using AUEventSampleTime = std::int64_t;
using UInt32 = std::uint32_t;
using AUParameterAddress = std::int64_t;
using AUValue = float;

enum MIDIUniversalMessageType : std::uint8_t {
    kMIDIMessageTypeChannelVoice2 = 0x4,
};

enum MIDICVStatus : std::uint8_t {
    kMIDICVStatusNoteOff = 0x8,
    kMIDICVStatusNoteOn = 0x9,
    kMIDICVStatusControlChange = 0xB,
    kMIDICVStatusPitchBend = 0xE,
};

// Only the channelVoice2 shape is modeled - it is the only union member the
// kernel/VST3 engine touch (handleMIDIEventList, which visits the other UMP
// message kinds too, is AU-only and excluded entirely on this platform).
struct MIDIUniversalMessage {
    MIDIUniversalMessageType type = kMIDIMessageTypeChannelVoice2;

    struct ChannelVoice2 {
        std::uint8_t channel = 0;
        MIDICVStatus status = kMIDICVStatusNoteOff;

        struct Note {
            std::uint8_t number = 0;
            std::uint16_t velocity = 0; // MIDI 2.0: 16-bit velocity
        } note{};

        struct ControlChange {
            std::uint32_t index = 0;
            std::uint32_t data = 0; // MIDI 2.0: 32-bit CC data, high bits carry the 7-bit value
        } controlChange{};

        struct PitchBend {
            std::uint32_t data = 0; // MIDI 2.0: 32-bit unsigned, center = 0x80000000
        } pitchBend{};
    } channelVoice2{};
};
