cmake_minimum_required(VERSION 3.25)

# ONE version line for the whole product: the xcodeproj's MARKETING_VERSION /
# CURRENT_PROJECT_VERSION (same source prepare_mac_installer and
# prepare_win_installer.cmd read). OXO_VERSION / OXO_BUILD override.
set(OXO_PBXPROJ_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../OxoDrums.xcodeproj/project.pbxproj")
file(READ "${OXO_PBXPROJ_PATH}" OXO_PBXPROJ)
string(REGEX MATCH "MARKETING_VERSION = ([0-9.]+);" _ "${OXO_PBXPROJ}")
set(OXO_MARKETING_VERSION "${CMAKE_MATCH_1}")
string(REGEX MATCH "CURRENT_PROJECT_VERSION = ([0-9]+);" _ "${OXO_PBXPROJ}")
set(OXO_BUILD_NUMBER "${CMAKE_MATCH_1}")
if(NOT OXO_MARKETING_VERSION OR NOT OXO_BUILD_NUMBER)
    message(FATAL_ERROR "Could not read MARKETING_VERSION / CURRENT_PROJECT_VERSION "
                        "from ${OXO_PBXPROJ_PATH}")
endif()
# file(READ) adds no dependency of its own — reconfigure on a version bump.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OXO_PBXPROJ_PATH}")
if(DEFINED ENV{OXO_VERSION} AND NOT "$ENV{OXO_VERSION}" STREQUAL "")
    set(OXO_MARKETING_VERSION "$ENV{OXO_VERSION}")
endif()
if(DEFINED ENV{OXO_BUILD} AND NOT "$ENV{OXO_BUILD}" STREQUAL "")
    set(OXO_BUILD_NUMBER "$ENV{OXO_BUILD}")
endif()

# CMAKE_HOST_SYSTEM_NAME is available before project() and reflects the OS
# where the build is running. WIN32/APPLE aren't set until the first
# project()/enable_language() call. Windows and Linux have no Objective-C/Swift
# toolchain and no SwiftUI editor (see the "Windows VST3" section of AGENTS.md)
# — everything Apple-only below is gated behind if(SMTG_MAC), set later by
# smtg_enable_vst3_sdk()'s platform detection.
if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    project(OxoDrumsVST3
        VERSION ${OXO_MARKETING_VERSION}
        DESCRIPTION "Oxo Drums VST3 drum machine (4 engines x 16 pads, Oxo Simple voices)"
        LANGUAGES C CXX
    )
else()
    # macOS 14: the shared UI uses Observation (@Observable/@Bindable).
    set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0 CACHE STRING "macOS deployment target" FORCE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "build architectures")

    project(OxoDrumsVST3
        VERSION ${OXO_MARKETING_VERSION}
        DESCRIPTION "Oxo Drums VST3 drum machine (4 engines x 16 pads, Oxo Simple voices)"
        LANGUAGES C CXX OBJC OBJCXX Swift
    )
endif()

set(vst3sdk_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/vst3sdk")
if(NOT EXISTS "${vst3sdk_SOURCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "VST3 SDK not found. Clone it with:\n"
        "git clone --depth 1 --branch v3.7.12_build_20 --recurse-submodules --shallow-submodules "
        "https://github.com/steinbergmedia/vst3sdk.git third_party/vst3sdk")
endif()

# VSTGUI: the Windows/Linux editor (the mac editor is SwiftUI, but the mac build
# COMPILES the Windows editor as its syntax gate, so VSTGUI builds there too).
# On Linux, SMTG_VstGuiSupport.cmake unconditionally forces VSTGUI_STANDALONE=ON
# (which requires gtkmm-3.0 and sqlite3 solely for VSTGUI's standalone library).
# Add vstgui4 directly with VSTGUI_STANDALONE=OFF instead so Linux builds only
# need X11/XCB/Cairo/Pango/Fontconfig.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "" FORCE)
else()
    set(SMTG_ENABLE_VSTGUI_SUPPORT ON CACHE BOOL "" FORCE)
endif()
set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES OFF CACHE BOOL "" FORCE)
set(VSTGUI_DISABLE_UNITTESTS 1)
set(VSTGUI_STANDALONE OFF CACHE BOOL "" FORCE)
set(VSTGUI_STANDALONE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(VSTGUI_TOOLS OFF CACHE BOOL "" FORCE)
# Hold vstgui's own text-rendering option OFF, always. It is UNUSABLE (see the
# TEXT SHARPNESS block below, which sets the define itself): turning it on
# aborts the configure. Forcing it here also HEALS a build dir that already has
# a stale ON in its CMakeCache.txt from an attempt to use it — otherwise every
# later configure re-reads the cache and fails again, and the only cure is
# wiping the build dir.
set(VSTGUI_TEXTRENDERING_LEGACY_INCONSISTENCY OFF CACHE BOOL "" FORCE)

add_subdirectory(${vst3sdk_SOURCE_DIR} ${PROJECT_BINARY_DIR}/vst3sdk)
smtg_enable_vst3_sdk()
if(SMTG_LINUX AND NOT TARGET vstgui)
    add_subdirectory(${vst3sdk_SOURCE_DIR}/vstgui4 ${PROJECT_BINARY_DIR}/vstgui4)
endif()
if(SMTG_LINUX AND TARGET vstgui)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/PatchLinuxVstgui.cmake")
endif()

# VSTGUI builds with -Werror; newer clangs surface warnings in its code that
# we cannot fix upstream. Downgrade them to warnings for the SDK's UI libs.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    if(TARGET vstgui)
        target_compile_options(vstgui PRIVATE -Wno-error)
        if(SMTG_LINUX)
            target_compile_options(vstgui PRIVATE
                -Wno-cpp
                -Wno-deprecated-declarations
                $<$<CXX_COMPILER_ID:GNU>:-Wno-psabi>
            )
        endif()
    endif()
    if(TARGET vstgui_uidescription)
        target_compile_options(vstgui_uidescription PRIVATE -Wno-error)
    endif()
endif()

# TEXT SHARPNESS ON WINDOWS. VSTGUI's Direct2D backend draws text with
# D2D1_TEXT_ANTIALIAS_MODE_DEFAULT (grayscale AA) unless
# VSTGUI_TEXTRENDERING_LEGACY_INCONSISTENCY is defined, which switches it to
# CLEARTYPE. VSTGUI turned ClearType off for cross-platform visual
# CONSISTENCY, not for quality: at the 7-13pt design sizes this UI uses -
# about one physical pixel per point at 100% display scale - ClearType's
# subpixel rendering is what keeps Segoe UI legible.
#
# Set HERE and not through vstgui's own cache option (which is forced OFF
# above), because that option is UNUSABLE: its lib/CMakeLists.txt calls
# target_compile_definitions(vstgui ...) at line 13 but only creates the
# target at line 342, so turning the option on aborts the configure with
# "target vstgui is not built by this project". Defining it ourselves once
# the target exists is the same thing, minus the bug. PRIVATE is right - only
# vstgui's own sources read it.
#
# WIN32-only on purpose: the same define flips `shouldSmoothFonts` in the
# CoreGraphics backend, and mac retina needs no help.
if(WIN32 AND TARGET vstgui)
    target_compile_definitions(vstgui PRIVATE VSTGUI_TEXTRENDERING_LEGACY_INCONSISTENCY=1)
endif()

# VSTGUI exports -stdlib=libc++ PUBLIC on Apple; that leaks into the
# plugin's OTHER_SWIFT_FLAGS on Xcode. Keep it for VSTGUI itself, but stop
# propagating it to consumers.
if(TARGET vstgui)
    set_target_properties(vstgui PROPERTIES INTERFACE_COMPILE_OPTIONS "")
endif()
if(TARGET vstgui_uidescription)
    set_target_properties(vstgui_uidescription PROPERTIES INTERFACE_COMPILE_OPTIONS "")
endif()

# The SDK adds bare compile options (-Werror=return-type etc.) at directory
# scope; scope them to C-family languages so they don't reach swiftc. Its
# -ffast-math -ffp-contract=fast (mac) / /fp:fast (Windows) are dropped: the
# engine is built with IEEE math on every platform (tools/bench's flags).
get_directory_property(OXO_SDK_COMPILE_OPTIONS COMPILE_OPTIONS)
set_directory_properties(PROPERTIES COMPILE_OPTIONS "")
list(REMOVE_ITEM OXO_SDK_COMPILE_OPTIONS -ffast-math -ffp-contract=fast /fp:fast)
foreach(OXO_OPT IN LISTS OXO_SDK_COMPILE_OPTIONS)
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:${OXO_OPT}>")
endforeach()

# source/OxoDrumsProcessor.mm and source/OxoDrumsController.mm are pure C++
# despite the .mm extension (the controller is #if SMTG_OS_MACOS-gated where
# it picks the editor) — compiled as Objective-C++ on mac (unchanged), forced
# to plain C++ on Windows below, so the SAME file is the source of truth on
# both platforms instead of a duplicated Windows copy. source/
# OxoDrumsEditorView.h/.mm (the SwiftUI/AppKit editor view) has no Windows
# equivalent — the controller creates editor/OxoDrumsEditorViewWin there.
# PACKAGE_NAME: the installed bundle is OxoDrums.vst3 (both platforms) while
# the CMake target keeps the OxoDrumsVST3 name (the AUv2 wrapper's plugin.vst3
# symlink tracks it via $<TARGET_FILE_NAME:...>).

# Theme presets: every <n>.<Name>.json in Shared/Resources/Themes, copied flat
# into Resources on both platforms (the plugin enumerates them by name).
file(GLOB OXO_THEME_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../Shared/Resources/Themes/*.json")

set(OXO_WIN_EDITOR_SOURCES
    source/editor/OxoDrumsEditorViewWin.h
    source/editor/OxoDrumsEditorViewWin.cpp
    source/editor/OxoLinuxPlatform.h
    source/editor/OxoLinuxXdnd.h
    source/editor/OxoWinAudioEditor.h
    source/editor/OxoWinDrumsBrowser.h
    source/editor/OxoWinDrumsLayout.h
    source/editor/OxoWinDrumsModel.h
    source/editor/OxoWinDrumsPads.h
    source/editor/OxoWinDrumsSequencer.h
    source/editor/OxoWinEq.h
    source/editor/OxoWinSimpleUi.h
    source/editor/OxoWinStorage.h
    source/editor/OxoWinTheme.h
    source/editor/OxoWinUi.h
    ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/vstguieditor.cpp
)

set(OXO_CORE_HEADERS
    ../DrumsCore/DrumsPlayEngine.hpp
    ../DrumsCore/PadSequencer.hpp
    ../DrumsCore/DrumsDocument.hpp
    ../DrumsCore/SampleFiles.hpp
    ../DrumsCore/GeistImport.hpp
    ../DrumsCore/GeistSampleLocator.hpp
    ../DrumsCore/GeistXml.hpp
    ../DrumsCore/MidiImport.hpp
    ../DrumsCore/MidiExport.hpp
    ../OxoDrumsAudioUnit/DSP/OxoDrumsAudioUnitDSPKernel.hpp
    ../OxoDrumsAudioUnit/DSP/OxoDrumsDocumentEngine.hpp
    ../OxoDrumsAudioUnit/DSP/OxoDrumsDocumentHost.hpp
)

if(SMTG_MAC)
    smtg_add_vst3plugin(OxoDrumsVST3
        PACKAGE_NAME OxoDrums
        SOURCES_LIST
        source/OxoDrumsCIDs.h
        source/OxoDrumsParamIDs.h
        source/OxoDrumsVst3Engine.h
        source/OxoChromeAudioBridge.h
        source/OxoChromeAudioBridge.cpp
        source/OxoDrumsProcessor.h
        source/OxoDrumsProcessor.mm
        source/OxoDrumsController.h
        source/OxoDrumsController.mm
        source/OxoDrumsEditorView.h
        source/OxoDrumsEditorView.mm
        source/OxoDrumsEntry.cpp
        source/editor/OxoVst3Bridge.h
        # The Windows VSTGUI editor is compiled on the mac too, for syntax
        # sanity (the shipping mac editor is the SwiftUI one above; the
        # controller only instantiates this class under SMTG_OS_WINDOWS).
        ${OXO_WIN_EDITOR_SOURCES}
        ${OXO_CORE_HEADERS}
    )
else()
    smtg_add_vst3plugin(OxoDrumsVST3
        PACKAGE_NAME OxoDrums
        SOURCES_LIST
        source/OxoDrumsCIDs.h
        source/OxoDrumsParamIDs.h
        source/OxoDrumsVst3Engine.h
        source/OxoChromeAudioBridge.h
        source/OxoChromeAudioBridge.cpp
        source/OxoDrumsProcessor.h
        source/OxoDrumsProcessor.mm
        source/OxoDrumsController.h
        source/OxoDrumsController.mm
        source/OxoDrumsEntry.cpp
        source/OxoVst3HeadlessRestoreWin.cpp
        source/editor/OxoVst3Bridge.h
        ${OXO_WIN_EDITOR_SOURCES}
        ${OXO_CORE_HEADERS}
    )
    set_source_files_properties(
        source/OxoDrumsProcessor.mm
        source/OxoDrumsController.mm
        PROPERTIES LANGUAGE CXX
    )
    if(NOT MSVC)
        set_source_files_properties(
            source/OxoDrumsProcessor.mm
            source/OxoDrumsController.mm
            PROPERTIES COMPILE_OPTIONS "-x;c++"
        )
    endif()
    # Bundle fonts where VSTGUI's Win32 custom-font scan finds them
    # (<Bundle>/Contents/Resources/Fonts — see OxoWinUi.h / d2dfont.cpp).
    smtg_target_add_plugin_resources(OxoDrumsVST3
        RESOURCES
            ../Shared/Resources/Michroma-Regular.ttf
            ../Shared/Resources/DSEG7Classic-Regular.ttf
            ../Shared/Resources/DSEG7Classic-Bold.ttf
        OUTPUT_SUBDIRECTORY Fonts
    )
    smtg_target_add_plugin_resources(OxoDrumsVST3
        RESOURCES
            ../Shared/Resources/init_slot.json
            ../Shared/Resources/Tips/start_desktop.png
            ../Shared/Resources/oxo_factory_banner.png
    )
    # The FACTORY LIBRARY is NOT in the bundle: the installer puts
    # Shared/Resources/Factory in %PROGRAMDATA%\Oxo Music\Oxo Drums\Factory
    # (storage::FactoryRoot). The wipe only clears the copy older builds
    # left in an incrementally built bundle; numbered theme JSONs are wiped
    # and re-copied so renamed/deleted factory themes do not linger.
    set(OXO_WIN_VST3_RES
        "${PROJECT_BINARY_DIR}/VST3/$<CONFIG>/OxoDrums.vst3/Contents/Resources")
    if(WIN32)
        add_custom_command(TARGET OxoDrumsVST3 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${OXO_WIN_VST3_RES}/Factory"
            COMMAND powershell -NoProfile -Command "Remove-Item -Path '${OXO_WIN_VST3_RES}/??.*.json' -Force -ErrorAction SilentlyContinue"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OXO_THEME_FILES} "${OXO_WIN_VST3_RES}/"
            COMMENT "Syncing theme presets and removing a stale Factory tree from the bundle")
    else()
        add_custom_command(TARGET OxoDrumsVST3 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${OXO_WIN_VST3_RES}/Factory"
            COMMAND sh -c "rm -f \"${OXO_WIN_VST3_RES}\"/[0-9]*.*.json"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${OXO_THEME_FILES} "${OXO_WIN_VST3_RES}/"
            COMMENT "Syncing theme presets and removing a stale Factory tree from the bundle")
    endif()
endif()

if(SMTG_MAC)
    # SwiftUI editor: the shared iPad UI/store + the library/file IO utilities,
    # compiled for macOS, exposed to C++ via the @_cdecl entry points declared
    # in editor/OxoVst3Bridge.h. Shared/ is globbed (it is a
    # filesystem-synchronized group in Xcode too — new files appear without a
    # build-system edit).
    file(GLOB OXO_SHARED_SWIFT_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/../Shared/*.swift")
    file(GLOB OXO_AU_UTILITY_SWIFT_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/../OxoDrumsAudioUnit/Common/Utility/*.swift")
    # The engine bridge (stores <-> engine wiring + poll) shared with the AU;
    # AU-side like SampleLibrary because the standalone app (no engine) must
    # not compile it.
    file(GLOB OXO_AU_BRIDGE_SWIFT_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/../OxoDrumsAudioUnit/Common/Bridge/*.swift")
    add_library(OxoDrumsEditor STATIC
        ${OXO_SHARED_SWIFT_SOURCES}
        ${OXO_AU_UTILITY_SWIFT_SOURCES}
        ${OXO_AU_BRIDGE_SWIFT_SOURCES}
        "${CMAKE_CURRENT_SOURCE_DIR}/source/editor/OxoVst3EditorBridge.swift"
    )
    set_target_properties(OxoDrumsEditor PROPERTIES
        XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/source/editor/OxoVst3Editor-Bridging-Header.h"
        XCODE_ATTRIBUTE_SWIFT_VERSION "5.0"
        XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC "YES"
        # OXO_VST3 marks VST3-only behavior in Shared/* (parents' convention).
        XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS "$(inherited) OXO_VST3"
    )
    target_include_directories(OxoDrumsEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/source/editor"
    )
endif()

# Repo root on the include path so the AU kernel, DrumsCore/ and EngineCore/
# headers resolve like in the AU target; Parameters/ for the kernel's
# non-relative parameter-addresses include. Applies on every platform.
target_include_directories(OxoDrumsVST3 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/.."
    "${CMAKE_CURRENT_SOURCE_DIR}/../OxoDrumsAudioUnit/Parameters"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/nlohmann_json/include"
    "${vst3sdk_SOURCE_DIR}/vstgui4"
)
# The Windows editor's About dialog has no bundle to read versions from (the
# mac About goes through OxoAppVersion) — stamp the version line in.
# UNQUOTED number tokens, stringified in ShowAboutDialog: a quoted value with
# a space + parens loses its quotes through the MSVC/Ninja command line and
# lands in the source as bare tokens (C2059). WINDOWS ONLY: the Xcode
# generator also feeds target defines to Swift as conditional compilation
# flags, which must be plain identifiers — the mac dev-shortcut editor just
# shows "version ?" instead.
if(NOT SMTG_MAC)
    target_compile_definitions(OxoDrumsVST3 PRIVATE
        OXO_MARKETING_VERSION=${OXO_MARKETING_VERSION}
        OXO_BUILD_NUMBER=${OXO_BUILD_NUMBER})
endif()
# The shared AU kernel uses std::span (C++20).
if(MSVC)
    target_compile_options(OxoDrumsVST3 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/std:c++20> $<$<COMPILE_LANGUAGE:CXX>:/bigobj>)
else()
    target_compile_options(OxoDrumsVST3 PRIVATE $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-std=c++20>)
endif()

if(SMTG_MAC)
    target_link_libraries(OxoDrumsVST3 PRIVATE sdk vstgui OxoDrumsEditor
        "-framework AppKit"
        "-framework SwiftUI"
        "-framework Combine"
        "-framework AVFoundation"
        "-framework AudioToolbox"
        "-framework CoreAudioKit"
        "-framework CoreMIDI"
        "-framework CoreText"
        "-framework UniformTypeIdentifiers"
        "-framework QuartzCore"
    )
    # Swift runtime search paths for linking the Swift static lib into the C++ module.
    # Release -O2: CMake's Xcode generator gives this target (it links Swift)
    # GCC_OPTIMIZATION_LEVEL 1, from Swift's -O.
    set_target_properties(OxoDrumsVST3 PROPERTIES
        "XCODE_ATTRIBUTE_GCC_OPTIMIZATION_LEVEL[variant=Release]" 2
        XCODE_ATTRIBUTE_LIBRARY_SEARCH_PATHS "$(TOOLCHAIN_DIR)/usr/lib/swift/macosx /usr/lib/swift $(inherited)"
        XCODE_ATTRIBUTE_ALWAYS_EMBED_SWIFT_STANDARD_LIBRARIES "NO"
    )
elseif(WIN32)
    # ws2_32: the INPUT CHROME localhost server (OxoChromeAudioBridge.cpp);
    # winhttp: menu > Check for updates (editor/OxoWinUpdateCheck.h).
    target_link_libraries(OxoDrumsVST3 PRIVATE sdk vstgui ws2_32 winhttp)
else()
    find_package(X11 REQUIRED)
    target_sources(OxoDrumsVST3 PRIVATE source/editor/OxoLinuxXdnd.cpp)
    target_link_libraries(OxoDrumsVST3 PRIVATE sdk vstgui X11::X11)
    target_compile_options(OxoDrumsVST3 PRIVATE $<$<CXX_COMPILER_ID:GNU>:-Wno-psabi>)
endif()

if(SMTG_MAC AND XCODE AND SMTG_ENABLE_AUV2_BUILDS)
    # Wraps the VST3 binary itself as an AUv2 instrument component (SDK's
    # public.sdk/source/vst/auwrapper) - no plugin code needed, buses/MIDI
    # come straight from OxoDrumsVst3Engine's own bus config. Requires
    # Apple's AudioUnitSDK cloned to third_party/AudioUnitSDK (auto-detected
    # by SMTG_CoreAudioSupport.cmake as a sibling of third_party/vst3sdk).
    # add_subdirectory(vst3sdk) above only extends CMAKE_MODULE_PATH in its
    # own scope, so re-add it here (same as the SDK's own tutorials do).
    list(APPEND CMAKE_MODULE_PATH "${vst3sdk_SOURCE_DIR}/cmake/modules")
    # XCODE 27: the module's PRE_BUILD `xcodebuild` of Apple's
    # AudioUnitSDK.xcodeproj inherits that project's macOS 11.0 deployment
    # target, which Xcode 27 rejects (12.0 minimum) — the AUv2 build fails in
    # "CMake PreBuild Rules". Include a GENERATED copy of the module whose
    # nested build is pinned to our own deployment target (same no-touch rule
    # as the auwrapper.mm patch below: third_party is a gitignored clone).
    set(OXO_AUV2_MODULE_SRC "${vst3sdk_SOURCE_DIR}/cmake/modules/SMTG_AddVST3AuV2.cmake")
    set(OXO_AUV2_MODULE_PATCHED "${PROJECT_BINARY_DIR}/cmake_patched/SMTG_AddVST3AuV2.cmake")
    set(OXO_AUV2_SDKBUILD_ANCHOR "-target AudioUnitSDK build -configuration Release")
    file(READ "${OXO_AUV2_MODULE_SRC}" OXO_AUV2_MODULE_TEXT)
    string(FIND "${OXO_AUV2_MODULE_TEXT}" "${OXO_AUV2_SDKBUILD_ANCHOR}" OXO_AUV2_SDKBUILD_POS)
    if(OXO_AUV2_SDKBUILD_POS EQUAL -1)
        message(FATAL_ERROR
            "[Oxo] AudioUnitSDK xcodebuild call not found - re-check the "
            "deployment-target patch in OxoDrumsVST3/CMakeLists.txt against "
            "${OXO_AUV2_MODULE_SRC}")
    endif()
    string(REPLACE "${OXO_AUV2_SDKBUILD_ANCHOR}"
        "${OXO_AUV2_SDKBUILD_ANCHOR} MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
        OXO_AUV2_MODULE_TEXT "${OXO_AUV2_MODULE_TEXT}")
    file(WRITE "${OXO_AUV2_MODULE_PATCHED}" "${OXO_AUV2_MODULE_TEXT}")
    message(STATUS "[Oxo] patched SMTG_AddVST3AuV2.cmake: AudioUnitSDK built for macOS ${CMAKE_OSX_DEPLOYMENT_TARGET}")
    include("${OXO_AUV2_MODULE_PATCHED}")
    smtg_target_add_auv2(OxoDrumsAUv2
        BUNDLE_NAME "Oxo Drums"
        BUNDLE_IDENTIFIER com.oxo.music.oxodrums.audiounit
        INFO_PLIST_TEMPLATE ${CMAKE_CURRENT_SOURCE_DIR}/resource/au-info.plist
        VST3_PLUGIN_TARGET OxoDrumsVST3)
    # Apple's AudioUnitSDK headers use C++23 (std::expected, concepts,
    # std::span); the SDK's own auwrapper targets request only cxx_std_17.
    # Bump both the unused static-lib copy
    # (public.sdk/source/vst/auwrapper/CMakeLists.txt, added unconditionally
    # once SMTG_ENABLE_AUV2_BUILDS is on) and our module.
    if(TARGET au_wrapper)
        set_target_properties(au_wrapper PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
    endif()
    set_target_properties(OxoDrumsAUv2 PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)

    # SDK BUG (v3.7.12) — NO CC / PITCH BEND IN AUv2. In
    # AUWrapper::HandleNonNoteEvent the IMidiMapping lookup that turns a MIDI
    # CC / pitch-bend / aftertouch message into the mapped parameter change is
    # guarded by `if (pid != kNoParamId ...)`, but pid is kNoParamId for
    # exactly those messages (only a program change presets one) — so the
    # lookup never runs and every controller message is dropped. Notes take a
    # different path, which is why Logic could play the instrument but no CC or
    # pitch bend ever reached the sampler, while the same messages worked in
    # Live over VST3. Upstream (vst3_public_sdk master) flipped the test to
    # `pid == kNoParamId`; do the same here until the SDK is bumped.
    #
    # third_party/vst3sdk is a gitignored clone, so patching it in place would
    # not survive a re-clone: instead compile a GENERATED copy of the file and
    # drop the SDK's from the target's sources. The copy keeps the SDK's
    # relative includes ("auwrapper.h", "NSDataIBStream.h", "aucocoaview.h")
    # working via the extra include dir below.
    set(OXO_AUWRAPPER_DIR "${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/auwrapper")
    set(OXO_AUWRAPPER_SRC "${OXO_AUWRAPPER_DIR}/auwrapper.mm")
    set(OXO_AUWRAPPER_PATCHED "${PROJECT_BINARY_DIR}/auwrapper_patched/auwrapper.mm")
    set(OXO_AUWRAPPER_BUG "if (pid != kNoParamId && channel < midiMappingCache.busList[0].size ())")
    set(OXO_AUWRAPPER_FIX "if (pid == kNoParamId && channel < midiMappingCache.busList[0].size ())")
    # Second patch, same file: the wrapper ignores VST3 parameter FLAGS when it
    # builds the AU parameter list, so our 2080 hidden MIDI proxy parameters
    # (kIsHidden, see OxoDrumsController) showed up in Logic's automation list
    # as "MIDI ch1 #0"... next to the 115 real ones. Skip hidden parameters.
    # NOTE: plain semicolons, NOT `\;` — inside a quoted CMake string the escape
    # keeps its backslash in the stored value, and the patch would never match.
    # The `AudioUnitParameterInfo auInfo` line is what makes this the parameter
    # LIST loop (cacheParameterValues) and not `syncParameterValues`, which uses
    # the same two lines to copy values into the AU's scope — the proxies still
    # need those, they are how a CC reaches the processor.
    set(OXO_AUWRAPPER_HIDE_ANCHOR "			AudioUnitParameterInfo auInfo;
			ParameterInfo pi;
			editController->getParameterInfo (i, pi);
")
    set(OXO_AUWRAPPER_HIDE_PATCH "${OXO_AUWRAPPER_HIDE_ANCHOR}
			// OXO DRUMS: hidden parameters stay out of the AU list.
			if ((pi.flags & ParameterInfo::kIsHidden) != 0)
				continue;
")
    file(READ "${OXO_AUWRAPPER_SRC}" OXO_AUWRAPPER_TEXT)
    string(FIND "${OXO_AUWRAPPER_TEXT}" "${OXO_AUWRAPPER_BUG}" OXO_AUWRAPPER_BUG_POS)
    if(OXO_AUWRAPPER_BUG_POS EQUAL -1)
        # Already fixed (SDK bumped): nothing to patch, but shout if neither
        # form is there — the guard moved and this needs a fresh look.
        string(FIND "${OXO_AUWRAPPER_TEXT}" "${OXO_AUWRAPPER_FIX}" OXO_AUWRAPPER_FIX_POS)
        if(OXO_AUWRAPPER_FIX_POS EQUAL -1)
            message(FATAL_ERROR
                "[Oxo] auwrapper.mm MIDI-mapping guard not found - re-check the "
                "AUv2 CC/pitch-bend patch in OxoDrumsVST3/CMakeLists.txt "
                "against ${OXO_AUWRAPPER_SRC}")
        endif()
        message(STATUS "[Oxo] auwrapper.mm already carries the MIDI CC fix - copying as is")
    else()
        string(REPLACE "${OXO_AUWRAPPER_BUG}" "${OXO_AUWRAPPER_FIX}"
            OXO_AUWRAPPER_TEXT "${OXO_AUWRAPPER_TEXT}")
        message(STATUS "[Oxo] patched auwrapper.mm: AUv2 MIDI CC / pitch-bend mapping")
    endif()
    string(FIND "${OXO_AUWRAPPER_TEXT}" "${OXO_AUWRAPPER_HIDE_ANCHOR}" OXO_AUWRAPPER_HIDE_POS)
    if(OXO_AUWRAPPER_HIDE_POS EQUAL -1)
        message(FATAL_ERROR
            "[Oxo] auwrapper.mm parameter-cache loop not found - re-check the "
            "kIsHidden patch in OxoDrumsVST3/CMakeLists.txt against "
            "${OXO_AUWRAPPER_SRC}")
    endif()
    string(REPLACE "${OXO_AUWRAPPER_HIDE_ANCHOR}" "${OXO_AUWRAPPER_HIDE_PATCH}"
        OXO_AUWRAPPER_TEXT "${OXO_AUWRAPPER_TEXT}")
    message(STATUS "[Oxo] patched auwrapper.mm: hidden parameters skipped in the AU list")
    file(WRITE "${OXO_AUWRAPPER_PATCHED}" "${OXO_AUWRAPPER_TEXT}")

    get_target_property(OXO_AUV2_SOURCES OxoDrumsAUv2 SOURCES)
    if(NOT "${OXO_AUWRAPPER_SRC}" IN_LIST OXO_AUV2_SOURCES)
        message(FATAL_ERROR
            "[Oxo] ${OXO_AUWRAPPER_SRC} is not in OxoDrumsAUv2's sources - "
            "smtg_target_add_auv2 changed, re-check the AUv2 MIDI CC patch")
    endif()
    list(REMOVE_ITEM OXO_AUV2_SOURCES "${OXO_AUWRAPPER_SRC}")
    list(APPEND OXO_AUV2_SOURCES "${OXO_AUWRAPPER_PATCHED}")
    set_target_properties(OxoDrumsAUv2 PROPERTIES SOURCES "${OXO_AUV2_SOURCES}")
    target_include_directories(OxoDrumsAUv2 PRIVATE "${OXO_AUWRAPPER_DIR}")
endif()

if(SMTG_MAC)
    smtg_target_set_bundle(OxoDrumsVST3
        BUNDLE_IDENTIFIER com.oxo.music.oxodrums.vst3
        COMPANY_NAME "Oxo")
    # smtg_target_set_bundle stamps PROJECT_VERSION into all three version
    # keys; CFBundleVersion must be the BUILD number so About (which reads
    # this bundle via OxoAppVersion) shows "1.22 (14)" like the iPad app.
    set_target_properties(OxoDrumsVST3 PROPERTIES
        MACOSX_BUNDLE_BUNDLE_VERSION "${OXO_BUILD_NUMBER}")

    # Fonts + themes + the Initialize slot template + the tips picture travel INSIDE the bundle
    # (Contents/Resources). The FACTORY LIBRARY does not: the AUv2 embeds
    # its own copy of this .vst3, so the content would ship twice. The
    # installer puts Shared/Resources/Factory in `/Library/Application
    # Support/Oxo Music/Oxo Drums/Factory` (`DrumsLibrary.factoryRootURL`;
    # a dev machine symlinks that path to the repo folder). The wipe only
    # clears the copy older builds left in the bundle.
    # The SDK's own post-build steps (copy to VST3/, ad-hoc sign) were
    # registered first and run before this one, so the copy targets the FINAL
    # .vst3 and re-signs it — writing into TARGET_FILE_DIR only reaches the
    # intermediate .bundle.
    set(OXO_RES_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../Shared/Resources")
    set(OXO_VST3_RES "${PROJECT_BINARY_DIR}/VST3/$<CONFIG>/OxoDrums.vst3/Contents/Resources")
    add_custom_command(TARGET OxoDrumsVST3 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${OXO_VST3_RES}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OXO_RES_SRC}/Michroma-Regular.ttf"
            "${OXO_RES_SRC}/DSEG7Classic-Regular.ttf"
            "${OXO_RES_SRC}/DSEG7Classic-Bold.ttf"
            "${OXO_RES_SRC}/init_slot.json"
            "${OXO_RES_SRC}/Tips/start_desktop.png"
            "${OXO_RES_SRC}/oxo_factory_banner.png"
            ${OXO_THEME_FILES}
            "${OXO_VST3_RES}/"
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${OXO_VST3_RES}/Factory"
        # Finder xattrs on source files make codesign reject the bundle.
        COMMAND xattr -cr "${PROJECT_BINARY_DIR}/VST3/$<CONFIG>/OxoDrums.vst3"
        COMMAND codesign --force --sign -
            "${PROJECT_BINARY_DIR}/VST3/$<CONFIG>/OxoDrums.vst3"
        COMMENT "Copying fonts + themes into the VST3 bundle and re-signing")
endif()
