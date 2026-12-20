#pragma once

#include "pluginterfaces/base/funknown.h"

namespace oxo {

// Fresh UIDs (2026-09-26): Oxo Drums is a new product. Do not reuse Oxo
// Simple's / Sample's class IDs — hosts resolve duplicates unpredictably.
static const Steinberg::FUID kOxoDrumsProcessorUID(0x0B8316E2, 0xA7BD44DE, 0x9F91E814, 0xFA53A190);
static const Steinberg::FUID kOxoDrumsControllerUID(0x7C818C70, 0x62B24CFC, 0xBA7FDEE7, 0xFD59F179);

} // namespace oxo
