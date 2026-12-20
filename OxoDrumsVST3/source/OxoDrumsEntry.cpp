#include "OxoDrumsCIDs.h"
#include "OxoDrumsController.h"
#include "OxoDrumsProcessor.h"

#include "public.sdk/source/main/pluginfactory.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"

#define stringPluginName "Oxo Drums"

using namespace Steinberg;
using namespace Steinberg::Vst;

BEGIN_FACTORY_DEF("Oxo", "https://oxo-music.com", "mailto:contact@oxo-music.com")

DEF_CLASS2(INLINE_UID_FROM_FUID(oxo::kOxoDrumsProcessorUID),
           PClassInfo::kManyInstances,
           kVstAudioEffectClass,
           stringPluginName,
           Vst::kDistributable,
           Vst::PlugType::kInstrumentDrum,
           "1.0.0",
           kVstVersionString,
           oxo::OxoDrumsProcessor::createInstance)

DEF_CLASS2(INLINE_UID_FROM_FUID(oxo::kOxoDrumsControllerUID),
           PClassInfo::kManyInstances,
           kVstComponentControllerClass,
           stringPluginName "Controller",
           0,
           "",
           "1.0.0",
           kVstVersionString,
           oxo::OxoDrumsController::createInstance)

END_FACTORY
