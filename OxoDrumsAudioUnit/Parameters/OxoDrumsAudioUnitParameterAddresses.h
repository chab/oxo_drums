//
//  OxoDrumsAudioUnitParameterAddresses.h
//  OxoDrumsAudioUnit
//

#pragma once

#if __has_include(<AudioToolbox/AUParameters.h>) && defined(__OBJC__)
#include <AudioToolbox/AUParameters.h>
typedef NS_ENUM(AUParameterAddress, OxoDrumsAudioUnitParameterAddress) {
    gain = 0
};
#else
#include <cstdint>
#include "../DSP/OxoPortableAppleAudioTypes.hpp"
enum OxoDrumsAudioUnitParameterAddress : AUParameterAddress {
    gain = 0
};
#endif
