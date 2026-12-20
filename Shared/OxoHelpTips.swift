//
//  OxoHelpTips.swift
//  Every HELP tooltip text, in one place (Windows twin: OxoWinHelpTips.h,
//  same names). Help tips are OPTIONAL: Settings > "Show help tooltips".
//

enum OxoHelpTip {
    // Sampler panel: the label-less mini knobs.
    static let portamento = "Portamento (legato only)"
    static let analog = "Analog voice drift"
    static let lpfKeyTracking = "Key tracking > LPF"
    static let bassCompensation = "Resonance bass compensation"
    static let velocityToEnv = "Velocity > filter envelope"
    static let env2Attack = "ENV2 attack"
    static let env2Decay = "ENV2 decay"
    static let env2Sustain = "ENV2 sustain"
    static let env2Release = "ENV2 release"
    static let sampleDelay = "Sample delay"
    static let velocityToLevel = "Velocity > level"

    // Pads bar (the TRIGGER chip also sits in the mixer).
    static let chromatic = "Chromatic: the whole MIDI keyboard plays the selected pad"
    static let padTrigger = "Trigger the pad when you select it"

    // Browser footers.
    static let browserAdd = "Add a shortcut to a folder on your disk"
    static let browserAutoload = "Load a file as soon as you click it"

    // Top bar.
    static let mixer = "Mixer"
    static let masterVolume = "Master volume"
    static let midiInCapture = "Send all incoming MIDI to the selected track"

    // Scene row.
    static let resync = "Restart all patterns from step 1 on the next bar"
    static let sceneLaunchGrid = "When the next scene starts"

    // Pages row.
    static let lastStepAll = "Set the last step of all pads (click then click a step)."
    static let lastStepPad = "Set the last step of one pad (click then click a step)"
    static let lastStepLane = "Set the last step of one lane (click then click a step)"
    static let resolution = "Duration of each step"
    static let direction = "Playback direction"
    static let chordMemory = "Chord memory: notes added to every note of the selected pad in this pattern"
    static let doublePattern = "Double the pattern length (events copied)"
    static let halvePattern = "Halve the pattern length"
    static let shiftLeft = "Shift all events one step left"
    static let shiftRight = "Shift all events one step right"

    // Patterns row.
    static let patternLaunchGrid = "When the next pattern starts"
}
