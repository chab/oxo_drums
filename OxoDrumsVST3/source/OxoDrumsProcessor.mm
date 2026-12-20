#include "OxoDrumsProcessor.h"

#include "OxoDrumsCIDs.h"
#include "OxoDrumsVst3Engine.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstmessage.h"

#include <cstring>
#include <vector>

using namespace Steinberg;

namespace oxo {

OxoDrumsProcessor::OxoDrumsProcessor()
    : engine_(std::make_unique<vst3::OxoDrumsVst3Engine>()) {
    setControllerClass(kOxoDrumsControllerUID);
}

OxoDrumsProcessor::~OxoDrumsProcessor() = default;

tresult PLUGIN_API OxoDrumsProcessor::initialize(FUnknown* context) {
    tresult result = AudioEffect::initialize(context);
    if (result != kResultOk) {
        return result;
    }
    addAudioOutput(STR16("Stereo Out"), Vst::SpeakerArr::kStereo);
    // INDIVIDUAL OUTPUTS: MASTER above, then one stereo bus per individual out
    // (a pad's OUTPUT setting picks one). Stereo so SPREAD/PAN survive the
    // split; kAux so a host that ignores them keeps a plain stereo plugin.
    static const Steinberg::tchar *const kIndividualOutNames[] = {
        STR16("Out 1"), STR16("Out 2"), STR16("Out 3"), STR16("Out 4"),
        STR16("Out 5"), STR16("Out 6"), STR16("Out 7"),
    };
    static_assert(sizeof(kIndividualOutNames) / sizeof(*kIndividualOutNames) ==
                      (std::size_t)oxo::sampler::kIndividualOutputCount,
                  "one bus name per individual output");
    for (auto *name : kIndividualOutNames) {
        addAudioOutput(name, Vst::SpeakerArr::kStereo, Vst::kAux);
    }
    // The sampling source: stereo capture (a mono host bus feeds both
    // channels), mirroring the AUv3 effect's input bus.
    addAudioInput(STR16("Sampling In"), Vst::SpeakerArr::kStereo, Vst::kAux);
    // 16 channels, not 1: this instrument IS multitimbral (engine A..D listen
    // on their own channel, 1..4 by default; pad = note) and the count is
    // what a host reads to decide how many
    // channels to ask IMidiMapping about. The SDK's AUv2 wrapper builds its
    // CC->parameter cache strictly over busInfo.channelCount, so with 1 only
    // channel 1's CCs and pitch bend would ever reach the sampler in Logic.
    addEventInput(STR16("MIDI In"), 16);
    return kResultOk;
}

tresult PLUGIN_API OxoDrumsProcessor::terminate() {
    return AudioEffect::terminate();
}

tresult PLUGIN_API OxoDrumsProcessor::setActive(TBool state) {
    engine_->SetActive(state != 0);
    return AudioEffect::setActive(state);
}

// The controller needs the engine to bridge the SwiftUI editor (kernel
// mailboxes, runtime polls, preset blob). Both components live in one
// module in every deployment we target, so hand the pointer over via the
// connection message (same scheme as Oxo Steps).
tresult PLUGIN_API OxoDrumsProcessor::connect(Vst::IConnectionPoint* other) {
    tresult result = AudioEffect::connect(other);
    if (result != kResultOk) {
        return result;
    }
    if (Vst::IMessage* message = allocateMessage()) {
        message->setMessageID("OxoEngineHooks");
        if (Vst::IAttributeList* attributes = message->getAttributes()) {
            attributes->setInt("enginePtr", (int64)(intptr_t)engine_.get());
        }
        sendMessage(message);
        message->release();
    }
    return kResultOk;
}

tresult PLUGIN_API OxoDrumsProcessor::getState(IBStream* state) {
    if (state == nullptr) {
        return kResultFalse;
    }
    std::vector<uint8_t> buffer;
    engine_->SaveHostState(buffer);
    if (buffer.empty()) {
        return kResultOk;
    }
    int32 written = 0;
    return state->write(buffer.data(), (int32)buffer.size(), &written);
}

tresult PLUGIN_API OxoDrumsProcessor::setState(IBStream* state) {
    if (state == nullptr) {
        return kResultFalse;
    }
    std::vector<uint8_t> buffer;
    uint8_t chunk[4096];
    while (true) {
        int32 read = 0;
        if (state->read(chunk, (int32)sizeof(chunk), &read) != kResultOk || read <= 0) {
            break;
        }
        buffer.insert(buffer.end(), chunk, chunk + read);
        if (read < (int32)sizeof(chunk)) {
            break;
        }
    }
    if (buffer.empty()) {
        return kResultOk;
    }
    // Headless restore included: LoadHostState decodes the document and
    // pushes samples + config + patterns into the kernel, so the session
    // plays without the editor ever opening. An open editor reloads its view
    // via the restored-generation poll.
    engine_->LoadHostState(buffer.data(), buffer.size());
    return kResultOk;
}

tresult PLUGIN_API OxoDrumsProcessor::canProcessSampleSize(int32 symbolicSampleSize) {
    return symbolicSampleSize == Vst::kSample32 ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API OxoDrumsProcessor::setupProcessing(Vst::ProcessSetup& setup) {
    engine_->SetupProcessing(setup.sampleRate, setup.maxSamplesPerBlock);
    return AudioEffect::setupProcessing(setup);
}

tresult PLUGIN_API OxoDrumsProcessor::process(Vst::ProcessData& data) {
    engine_->Process(data);
    return kResultOk;
}

} // namespace oxo
