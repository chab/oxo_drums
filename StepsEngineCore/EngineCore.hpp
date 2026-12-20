#pragma once

// OxoSteps engine core: pure, host-independent sequencing logic.
// Header-only C++17. No Objective-C, no AudioToolbox includes: this compiles
// both into the AU extension (via relative #include from OxoStepsAudioUnit.mm)
// and into the macOS test runner in EngineCoreTests/.

#include "EngineTypes.hpp"
#include "ConfigTimeline.hpp"
#include "TrackGenerator.hpp"
#include "NoteReconciler.hpp"
#include "RangeDriver.hpp"

namespace oxo {
namespace engine {

inline constexpr int kEngineCoreVersion = 1;

} // namespace engine
} // namespace oxo
