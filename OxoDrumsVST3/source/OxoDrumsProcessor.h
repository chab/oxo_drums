#pragma once

#include "public.sdk/source/vst/vstaudioeffect.h"

#include <memory>

namespace oxo {

namespace vst3 {
class OxoDrumsVst3Engine;
}

// Instrument with a stereo sidechain input: the sidechain (Vst::kAux) is the
// sampling source (stereo capture, like the AUv3 effect's input bus), MIDI
// comes in through the event input, and the sampler voices
// render onto the stereo main output. All DSP lives in OxoDrumsVst3Engine,
// which wraps the shared AU kernel.
class OxoDrumsProcessor : public Steinberg::Vst::AudioEffect {
public:
    OxoDrumsProcessor();
    ~OxoDrumsProcessor() SMTG_OVERRIDE;

    static Steinberg::FUnknown* createInstance(void* /*context*/) {
        return (Steinberg::Vst::IAudioProcessor*)new OxoDrumsProcessor();
    }

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API terminate() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setActive(Steinberg::TBool state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API connect(Steinberg::Vst::IConnectionPoint* other) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API canProcessSampleSize(Steinberg::int32 symbolicSampleSize) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setupProcessing(Steinberg::Vst::ProcessSetup& setup) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData& data) SMTG_OVERRIDE;

private:
    std::unique_ptr<vst3::OxoDrumsVst3Engine> engine_;
};

} // namespace oxo
