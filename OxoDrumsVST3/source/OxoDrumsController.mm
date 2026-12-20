#include "OxoDrumsController.h"

#include "OxoDrumsParamIDs.h"
#include "OxoDrumsVst3Engine.h"
#include "public.sdk/source/vst/vstparameters.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/base/ibstream.h"

#include "DrumsCore/DrumsDocument.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// macOS: the SwiftUI editor. Windows: the VSTGUI editor (see the "Windows
// VST3" section of AGENTS.md).
#if SMTG_OS_MACOS
#include "OxoDrumsEditorView.h"
#else
#include "editor/OxoDrumsEditorViewWin.h"
#endif

using namespace Steinberg;

namespace oxo {

tresult PLUGIN_API OxoDrumsController::initialize(FUnknown* context) {
    tresult result = EditControllerEx1::initialize(context);
    if (result != kResultOk) {
        return result;
    }
    // ---- The automatable parameters: one per PAD x MIDI-learn element, each
    // pad in its own UNIT ("A1" .. "D16" — the AUv2 wrapper turns units into
    // Logic's automation folders) and titled "A1 LPF" so the flat lists of
    // other hosts stay readable. stepCount IS the element's native range, so
    // a host writes exactly the values the engine uses (all 1000 steps of
    // START/END/LOOP — a 7-bit CC could only reach 128 of them).
    for (int slot = 0; slot < oxo::sampler::kSlotCount; ++slot) {
        char padName[8];
        snprintf(padName, sizeof(padName), "%c%d", 'A' + oxo::sampler::SlotEngine(slot),
                 oxo::sampler::SlotPad(slot) + 1);
        const Vst::UnitID unitId = (Vst::UnitID)(slot + 1);
        addUnit(new Vst::Unit(USTRING(padName), unitId, Vst::kRootUnitId));
        for (int element = 0; element < oxo::sampler::kMidiMapElementCount; ++element) {
            if (!IsAutomatableSlotElement(element)) continue;
            const oxo::sampler::MidiMapRange range =
                oxo::sampler::RangeForMidiMapElement(element);
            if (range.hi <= range.lo) continue;
            const Vst::ParamID id = (Vst::ParamID)ElementParamID(slot, element);
            char title[64];
            snprintf(title, sizeof(title), "%s %s", padName,
                     oxo::sampler::MidiMapElementDisplayName(element));
            const int defaultValue = DefaultElementValue(element);
            if (oxo::sampler::IsSwitchMidiMapElement(element)) {
                // FILTER reads OFF / ON instead of 0 / 1.
                auto *parameter = new Vst::StringListParameter(
                    USTRING(title), id, nullptr, Vst::ParameterInfo::kCanAutomate, unitId);
                parameter->appendString(USTRING("OFF"));
                parameter->appendString(USTRING("ON"));
                parameters.addParameter(parameter);
                parameter->setNormalized(defaultValue != 0 ? 1.0 : 0.0);
                continue;
            }
            auto *parameter = new Vst::RangeParameter(
                USTRING(title), id, nullptr,
                (Vst::ParamValue)range.lo, (Vst::ParamValue)range.hi,
                (Vst::ParamValue)defaultValue,
                range.hi - range.lo, // stepCount = the native resolution
                Vst::ParameterInfo::kCanAutomate, unitId);
            parameters.addParameter(parameter);
        }
    }

    // ---- Drums-level parameters: Master/Global, Track 1..4, Kit Send FX A..C
    // (139 params, units 65..81). Stable IDs in OxoDrumsParamIDs.h.
    constexpr Vst::UnitID kMasterUnitId = (Vst::UnitID)(oxo::sampler::kSlotCount + 1);
    constexpr Vst::UnitID kTrackUnitBase = (Vst::UnitID)(kMasterUnitId + 1);
    constexpr Vst::UnitID kFxUnitBase = (Vst::UnitID)(kTrackUnitBase + oxo::sampler::kEngineCount);
    addUnit(new Vst::Unit(USTRING("Master"), kMasterUnitId, Vst::kRootUnitId));
    for (int e = 0; e < oxo::sampler::kEngineCount; ++e) {
        char trackUnit[16];
        snprintf(trackUnit, sizeof(trackUnit), "Track %d", e + 1);
        addUnit(new Vst::Unit(USTRING(trackUnit), (Vst::UnitID)(kTrackUnitBase + e), Vst::kRootUnitId));
    }
    static const char *const kFxUnitSuffix[oxo::sampler::kFxCount] = {
        "FX A (Reverb)", "FX B (Delay)", "FX C (Phaser)"
    };
    for (int e = 0; e < oxo::sampler::kEngineCount; ++e) {
        for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
            char fxUnit[32];
            snprintf(fxUnit, sizeof(fxUnit), "Track %d %s", e + 1, kFxUnitSuffix[fx]);
            addUnit(new Vst::Unit(USTRING(fxUnit),
                                  (Vst::UnitID)(kFxUnitBase + e * oxo::sampler::kFxCount + fx),
                                  Vst::kRootUnitId));
        }
    }
    auto registerDrumsParam = [&](int index, Vst::UnitID unitId) {
        if (!oxo::drums::IsActiveDrumsAutoParam(index)) return;
        const oxo::drums::DrumsAutoRange range = oxo::drums::DrumsAutoParamRange(index);
        if (range.hi <= range.lo) return;
        const Vst::ParamID id = (Vst::ParamID)DrumsAutoParamID(index);
        char title[64];
        oxo::drums::FormatDrumsAutoParamTitle(index, title, sizeof(title));
        const oxo::drums::DrumsAutoDisplayKind kind = oxo::drums::DrumsAutoParamDisplayKind(index);
        if (kind == oxo::drums::DrumsAutoDisplayKind::Range) {
            const char *units = oxo::drums::DrumsAutoParamUnits(index);
            const UString256 unitsStr(units);
            auto *parameter = new Vst::RangeParameter(
                USTRING(title), id, units[0] != '\0' ? (const Vst::TChar *)unitsStr : nullptr,
                (Vst::ParamValue)range.lo, (Vst::ParamValue)range.hi,
                (Vst::ParamValue)range.def,
                range.hi - range.lo,
                Vst::ParameterInfo::kCanAutomate, unitId);
            parameters.addParameter(parameter);
            return;
        }
        auto *parameter = new Vst::StringListParameter(
            USTRING(title), id, nullptr, Vst::ParameterInfo::kCanAutomate, unitId);
        switch (kind) {
            case oxo::drums::DrumsAutoDisplayKind::OnOff:
                parameter->appendString(USTRING("OFF"));
                parameter->appendString(USTRING("ON"));
                break;
            case oxo::drums::DrumsAutoDisplayKind::ReverbType:
                parameter->appendString(USTRING("PLATE"));
                parameter->appendString(USTRING("SPRING"));
                break;
            case oxo::drums::DrumsAutoDisplayKind::DelaySync:
                parameter->appendString(USTRING("FREE"));
                parameter->appendString(USTRING("SYNC"));
                break;
            case oxo::drums::DrumsAutoDisplayKind::DelayDivision:
                for (int i = 0; i < oxo::sampler::kDelayDivisionCount; ++i) {
                    parameter->appendString(USTRING(oxo::drums::kDrumsDelayDivisionLabels[i]));
                }
                break;
            case oxo::drums::DrumsAutoDisplayKind::Scene:
                for (int i = 0; i < oxo::drums::kSceneCount; ++i) {
                    char label[16];
                    snprintf(label, sizeof(label), "%d", i + 1);
                    parameter->appendString(USTRING(label));
                }
                break;
            case oxo::drums::DrumsAutoDisplayKind::Pattern:
                for (int i = 0; i < oxo::drums::kPatternsPerEngine; ++i) {
                    char label[16];
                    snprintf(label, sizeof(label), "%d", i + 1);
                    parameter->appendString(USTRING(label));
                }
                break;
            default:
                break;
        }
        const Vst::ParamValue defNorm = parameter->toNormalized((Vst::ParamValue)range.def);
        parameter->getInfo().defaultNormalizedValue = defNorm;
        parameters.addParameter(parameter);
        parameter->setNormalized(defNorm);
    };
    registerDrumsParam(oxo::drums::kDrumsAutoMasterOutput, kMasterUnitId);
    registerDrumsParam(oxo::drums::kDrumsAutoSwing, kMasterUnitId);
    registerDrumsParam(oxo::drums::kDrumsAutoScene, kMasterUnitId);
    for (int e = 0; e < oxo::sampler::kEngineCount; ++e) {
        const Vst::UnitID trackUnitId = (Vst::UnitID)(kTrackUnitBase + e);
        for (int field = 0; field < oxo::drums::kDrumsAutoTrackFieldCount; ++field) {
            registerDrumsParam(oxo::drums::DrumsAutoTrackIndex(e, field), trackUnitId);
        }
    }
    for (int e = 0; e < oxo::sampler::kEngineCount; ++e) {
        for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
            const Vst::UnitID fxUnitId = (Vst::UnitID)(kFxUnitBase + e * oxo::sampler::kFxCount + fx);
            for (int param = 0; param < oxo::sampler::kFxParamCount; ++param) {
                registerDrumsParam(oxo::drums::DrumsAutoKitFxIndex(e, fx, param), fxUnitId);
            }
        }
    }

    // ---- Hidden proxy parameters for every channel x controller the host may
    // want to deliver. kIsHidden keeps them out of the lists: hosts that read
    // the flag (and the AUv2 wrapper, which needed a patch to — see
    // OxoDrumsVST3/CMakeLists.txt) would otherwise show 2080 "MIDI ch1 #0"
    // entries next to the real parameters. NOT automatable: they are a
    // transport for live controller moves, nothing to record.
    for (int32 channel = 0; channel < kMidiProxyChannelCount; ++channel) {
        for (int32 controller = 0; controller < kMidiProxyControllerCount; ++controller) {
            Vst::ParameterInfo info{};
            info.id = (Vst::ParamID)MidiProxyParamID(channel, controller);
            char title[48];
            snprintf(title, sizeof(title), "MIDI ch%d #%d", (int)(channel + 1), (int)controller);
            UString(info.title, str16BufferSize(Vst::String128)).assign(title);
            info.stepCount = 0;
            info.defaultNormalizedValue =
                controller == Vst::kPitchBend ? 0.5 : 0.0;
            info.unitId = Vst::kRootUnitId;
            info.flags = Vst::ParameterInfo::kIsHidden;
            parameters.addParameter(info);
        }
    }
    return kResultOk;
}

tresult PLUGIN_API OxoDrumsController::notify(Vst::IMessage* message) {
    if (message != nullptr && message->getMessageID() != nullptr &&
        strcmp(message->getMessageID(), "OxoEngineHooks") == 0) {
        int64 pointerValue = 0;
        if (Vst::IAttributeList* attributes = message->getAttributes()) {
            if (attributes->getInt("enginePtr", pointerValue) == kResultOk) {
                engine_ = (vst3::OxoDrumsVst3Engine*)(intptr_t)pointerValue;
                // The editors only know the ENGINE, so their control moves
                // reach the host through it: this is the sink that turns one
                // into a real parameter gesture (UI thread).
                engine_->SetParameterEditSink(
                    [this](int slotIndex, int element, int value) {
                        reportEditorParameterEdit(slotIndex, element, value);
                    },
                    [this](int sceneIndex) { reportEditorSceneEdit(sceneIndex); },
                    [this](int slotIndex, int element, int value) {
                        syncParameterValue(slotIndex, element, value);
                    });
                engine_->SetDrumsParameterEditSink(
                    [this](int index, int value) { reportEditorDrumsEdit(index, value); },
                    [this](int index, int value) { syncDrumsParameterValue(index, value); });
                // Headless MIDI-learn parity: the AU pushes the persisted
                // table at AU init so mapped CCs work in sessions whose
                // editor never opens.
                OxoVst3EngineHooks hooks = vst3::MakeEngineHooks(engine_);
                OxoVst3PushPersistedMIDIMappings(&hooks);
                if (syncTimer_ == nullptr) syncTimer_ = Timer::create(this, 100);
            }
        }
        return kResultOk;
    }
    return EditController::notify(message);
}

tresult PLUGIN_API OxoDrumsController::terminate() {
    stopSyncTimer();
    return EditControllerEx1::terminate();
}

tresult PLUGIN_API OxoDrumsController::disconnect(Vst::IConnectionPoint* other) {
    stopSyncTimer(); // the processor (and its engine) may go next
    return EditControllerEx1::disconnect(other);
}

void OxoDrumsController::stopSyncTimer() {
    if (syncTimer_ == nullptr) return;
    syncTimer_->stop();
    syncTimer_->release();
    syncTimer_ = nullptr;
}

void OxoDrumsController::onTimer(Timer* /*timer*/) {
    if (engine_ != nullptr) engine_->SyncKernelEdits();
}

IPlugView* PLUGIN_API OxoDrumsController::createView(FIDString name) {
    if (name == nullptr || strcmp(name, Vst::ViewType::kEditor) != 0 || engine_ == nullptr) {
        return nullptr;
    }
#if SMTG_OS_MACOS
    return new OxoDrumsEditorView(engine_);
#else
    return new vst3::OxoDrumsEditorViewWin(this, engine_);
#endif
}

// One editor control move -> one host gesture. beginEdit / performEdit /
// endEdit around EVERY change rather than a real touch: the sampler's controls
// are the shared SwiftUI/VSTGUI ones and do not report drag start/end, and a
// host only needs the gesture pair to record the value. Called on the UI thread.
//
// Deliberately NOT called for values the ENGINE changed itself (mapped CCs,
// automation): those mirror into the document through the kernel's change
// mailbox, and echoing them back as edits would fight the host's own lane.
void OxoDrumsController::reportEditorParameterEdit(int slotIndex, int element, int value) {
    if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return;
    if (!IsAutomatableSlotElement(element)) return;
    const Vst::ParamID id = (Vst::ParamID)ElementParamID(slotIndex, element);
    Vst::Parameter *parameter = getParameterObject(id);
    if (parameter == nullptr) return;
    const Vst::ParamValue normalized = parameter->toNormalized((Vst::ParamValue)value);
    if (parameter->getNormalized() == normalized) return;
    if (engine_ != nullptr) engine_->ExpectAutomationEcho(slotIndex, element, value);
    beginEdit(id);
    setParamNormalized(id, normalized);
    performEdit(id, normalized);
    endEdit(id);
}

void OxoDrumsController::syncParameterValue(int slotIndex, int element, int value) {
    if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return;
    if (!IsAutomatableSlotElement(element)) return;
    const Vst::ParamID id = (Vst::ParamID)ElementParamID(slotIndex, element);
    Vst::Parameter *parameter = getParameterObject(id);
    if (parameter == nullptr) return;
    setParamNormalized(id, parameter->toNormalized((Vst::ParamValue)value));
}

void OxoDrumsController::reportEditorDrumsEdit(int index, int value) {
    if (!oxo::drums::IsActiveDrumsAutoParam(index)) return;
    const Vst::ParamID id = (Vst::ParamID)DrumsAutoParamID(index);
    Vst::Parameter *parameter = getParameterObject(id);
    if (parameter == nullptr) return;
    const Vst::ParamValue normalized = parameter->toNormalized((Vst::ParamValue)value);
    if (parameter->getNormalized() == normalized) return;
    if (engine_ != nullptr) engine_->ExpectDrumsAutomationEcho(index, value);
    beginEdit(id);
    setParamNormalized(id, normalized);
    performEdit(id, normalized);
    endEdit(id);
}

void OxoDrumsController::syncDrumsParameterValue(int index, int value) {
    if (!oxo::drums::IsActiveDrumsAutoParam(index)) return;
    const Vst::ParamID id = (Vst::ParamID)DrumsAutoParamID(index);
    Vst::Parameter *parameter = getParameterObject(id);
    if (parameter == nullptr) return;
    setParamNormalized(id, parameter->toNormalized((Vst::ParamValue)value));
}

// Same chunk layout as OxoDrumsVst3Engine::SaveHostState:
// [magic][version][blobLength][blob = .oxodrums preset JSON][editor size tail].
tresult PLUGIN_API OxoDrumsController::setComponentState(IBStream* state) {
    if (state == nullptr) return kResultFalse;
    std::vector<uint8_t> buffer;
    uint8_t chunk[4096];
    while (true) {
        int32 read = 0;
        if (state->read(chunk, (int32)sizeof(chunk), &read) != kResultOk || read <= 0) break;
        buffer.insert(buffer.end(), chunk, chunk + read);
        if (read < (int32)sizeof(chunk)) break;
    }
    if (buffer.size() < 12) return kResultOk;
    auto read32 = [&buffer](std::size_t offset) -> std::uint32_t {
        return (std::uint32_t)buffer[offset] | ((std::uint32_t)buffer[offset + 1] << 8)
            | ((std::uint32_t)buffer[offset + 2] << 16) | ((std::uint32_t)buffer[offset + 3] << 24);
    };
    if (read32(0) != kOxoDrumsHostStateMagic) return kResultOk;
    const std::uint32_t blobLength = read32(8);
    if (blobLength == 0 || 12 + (std::size_t)blobLength > buffer.size()) return kResultOk;

    oxo::drums::PresetDoc doc;
    if (oxo::drums::DecodePresetJSON(std::string((const char *)buffer.data() + 12, blobLength), doc)
        != oxo::drums::DecodeStatus::kSuccess) {
        return kResultOk;
    }
    const oxo::sampler::EngineConfig config = oxo::drums::BuildEngineConfig(doc);
    for (int slot = 0; slot < oxo::sampler::kSlotCount; ++slot) {
        for (int element = 0; element < oxo::sampler::kMidiMapElementCount; ++element) {
            if (!IsAutomatableSlotElement(element)) continue;
            syncParameterValue(slot, element, ElementValueInConfig(config, slot, element));
        }
    }
    for (int index = 0; index < oxo::drums::kDrumsAutoParamCount; ++index) {
        if (!oxo::drums::IsActiveDrumsAutoParam(index)) continue;
        syncDrumsParameterValue(index, oxo::drums::ReadDrumsAutoParam(doc, index));
    }
    return kResultOk;
}

void OxoDrumsController::reportEditorSceneEdit(int sceneIndex) {
    reportEditorDrumsEdit(oxo::drums::kDrumsAutoScene, sceneIndex);
}

tresult PLUGIN_API OxoDrumsController::getMidiControllerAssignment(
    int32 busIndex, int16 channel, Vst::CtrlNumber midiControllerNumber, Vst::ParamID& id) {
    if (busIndex != 0 || channel < 0 || channel >= kMidiProxyChannelCount) {
        return kResultFalse;
    }
    if (midiControllerNumber < 0 || midiControllerNumber >= kMidiProxyControllerCount) {
        return kResultFalse;
    }
    id = (Vst::ParamID)MidiProxyParamID(channel, midiControllerNumber);
    return kResultTrue;
}

} // namespace oxo
