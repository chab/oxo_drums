#pragma once

// oxo_simple engine core: pure, host-independent sampler logic.
// Header-only C++17. No Objective-C, no AudioToolbox includes: this compiles
// both into the AU extension and into the macOS test runner in
// EngineCoreTests/.

#include "SamplerTypes.hpp"
#include "SlotRegion.hpp"
#include "VoicePlayhead.hpp"
#include "VoicePool.hpp"
#include "VoiceTuning.hpp"
#include "SampleQuant.hpp"
#include "AmpEnvelope.hpp"
#include "VoiceFilter.hpp"
#include "VoiceLfo.hpp"
#include "AnalyzerTap.hpp"
#include "Chorus.hpp"
#include "Eq.hpp"
#include "SampleDelay.hpp"
#include "SendEffects.hpp"
#include "Voice.hpp"
#include "SamplerEngine.hpp"
#include "ConfigBuffer.hpp"
#include "MidiMap.hpp"
#include "MidiEventOrder.hpp"
#include "SampleWaveCodec.hpp"
#include "SampleEditOps.hpp"
#include "SampleImportOps.hpp"

namespace oxo {
namespace sampler {

inline constexpr int kEngineCoreVersion = 1;

} // namespace sampler
} // namespace oxo
