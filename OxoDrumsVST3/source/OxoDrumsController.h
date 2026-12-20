#pragma once

#include "base/source/timer.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"

namespace oxo {

namespace vst3 {
class OxoDrumsVst3Engine;
}

// The sampler's own state lives in the SwiftUI store, not in parameters. What
// the controller does expose: the hidden MIDI proxy parameters (IMidiMapping,
// see OxoDrumsParamIDs.h) so hosts deliver CC/pitch-bend, the AUTOMATABLE
// element parameters (one per slot x MIDI-learn element, grouped in a unit per
// slot, plus the global SCENE selector), and the editor view bridged to the
// engine.
//
// EditControllerEx1 for the UNITS: they are what the AUv2 wrapper turns into AU
// parameter clumps, i.e. the per-slot folders in Logic's automation list.
class OxoDrumsController : public Steinberg::Vst::EditControllerEx1,
                            public Steinberg::Vst::IMidiMapping,
                            public Steinberg::ITimerCallback {
public:
    static Steinberg::FUnknown* createInstance(void* /*context*/) {
        return (Steinberg::Vst::IEditController*)new OxoDrumsController();
    }

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API terminate() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage* message) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API disconnect(Steinberg::Vst::IConnectionPoint* other) SMTG_OVERRIDE;
    // The document sync timer (see syncTimer_).
    void onTimer(Steinberg::Timer* timer) SMTG_OVERRIDE;
    // The processor's state chunk: decode the preset and set every element
    // parameter's VALUE from it, so a host reading parameters after a session
    // load sees the document, not the defaults.
    Steinberg::tresult PLUGIN_API setComponentState(Steinberg::IBStream* state) SMTG_OVERRIDE;
    Steinberg::IPlugView* PLUGIN_API createView(Steinberg::FIDString name) SMTG_OVERRIDE;

    // IMidiMapping
    Steinberg::tresult PLUGIN_API getMidiControllerAssignment(
        Steinberg::int32 busIndex,
        Steinberg::int16 channel,
        Steinberg::Vst::CtrlNumber midiControllerNumber,
        Steinberg::Vst::ParamID& id) SMTG_OVERRIDE;

    OBJ_METHODS(OxoDrumsController, EditControllerEx1)
    DEFINE_INTERFACES
        DEF_INTERFACE(Steinberg::Vst::IMidiMapping)
    END_DEFINE_INTERFACES(EditControllerEx1)
    REFCOUNT_METHODS(EditControllerEx1)

private:
    // The editor moved a control the host has a parameter for: report it as a
    // real gesture so the host can RECORD automation. Installed on the engine
    // as its parameter-edit sink (the Swift / VSTGUI editors only know the
    // engine), and called on the UI thread.
    void reportEditorParameterEdit(int slotIndex, int element, int value);
    void reportEditorSceneEdit(int sceneIndex);
    void reportEditorDrumsEdit(int index, int value);
    // Value only, no gesture: the document changed without a user edit.
    void syncParameterValue(int slotIndex, int element, int value);
    void syncDrumsParameterValue(int index, int value);

    void stopSyncTimer();

    vst3::OxoDrumsVst3Engine* engine_ = nullptr;
    // ~10 Hz on the UI thread while connected: the values the kernel applied
    // itself (mapped CCs, automation) into the document and back into these
    // parameters — WITH OR WITHOUT an editor (OxoDrumsDocumentEngine::
    // SyncKernelEdits), so a save never misses them.
    Steinberg::Timer* syncTimer_ = nullptr;
};

} // namespace oxo
