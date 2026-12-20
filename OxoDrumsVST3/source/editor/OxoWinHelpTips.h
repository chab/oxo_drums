// Every HELP tooltip text, in one place (mac twin: Shared/OxoHelpTips.swift,
// same names). Help tips are OPTIONAL: Settings > "Show help tooltips".
#pragma once

namespace helptips {

// Sampler panel: the label-less mini knobs.
inline constexpr const char *kPortamento = "Portamento (legato only)";
inline constexpr const char *kAnalog = "Analog voice drift";
inline constexpr const char *kLpfKeyTracking = "Key tracking > LPF";
inline constexpr const char *kBassCompensation = "Resonance bass compensation";
inline constexpr const char *kVelocityToEnv = "Velocity > filter envelope";
inline constexpr const char *kEnv2Attack = "ENV2 attack";
inline constexpr const char *kEnv2Decay = "ENV2 decay";
inline constexpr const char *kEnv2Sustain = "ENV2 sustain";
inline constexpr const char *kEnv2Release = "ENV2 release";
inline constexpr const char *kSampleDelay = "Sample delay";
inline constexpr const char *kVelocityToLevel = "Velocity > level";

// Pads bar (the TRIGGER chip also sits in the mixer).
inline constexpr const char *kChromatic = "Chromatic: the whole MIDI keyboard plays the selected pad";
inline constexpr const char *kPadTrigger = "Trigger the pad when you select it";

// Browser footers.
inline constexpr const char *kBrowserAdd = "Add a shortcut to a folder on your disk";
inline constexpr const char *kBrowserAutoload = "Load a file as soon as you click it";

// Top bar.
inline constexpr const char *kMixer = "Mixer";
inline constexpr const char *kMasterVolume = "Master volume";
inline constexpr const char *kMidiInCapture = "Send all incoming MIDI to the selected track";

// Scene row.
inline constexpr const char *kResync = "Restart all patterns from step 1 on the next bar";
inline constexpr const char *kSceneLaunchGrid = "When the next scene starts";

// Pages row.
inline constexpr const char *kLastStepAll = "Set the last step of all pads (click then click a step)";
inline constexpr const char *kLastStepPad = "Set the last step of one pad (click then click a step)";
inline constexpr const char *kLastStepLane = "Set the last step of one lane (click then click a step)";
inline constexpr const char *kResolution = "Duration of each step";
inline constexpr const char *kDirection = "Playback direction";
inline constexpr const char *kChordMemory = "Chord memory: notes added to every note of the selected pad in this pattern";
inline constexpr const char *kDoublePattern = "Double the pattern length (events copied)";
inline constexpr const char *kHalvePattern = "Halve the pattern length";
inline constexpr const char *kShiftLeft = "Shift all events one step left";
inline constexpr const char *kShiftRight = "Shift all events one step right";

// Patterns row.
inline constexpr const char *kPatternLaunchGrid = "When the next pattern starts";

} // namespace helptips
