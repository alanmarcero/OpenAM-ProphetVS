# OpenAM-ProphetVS — Hardware-Level 1986 Prophet VS Emulator
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
    endif()
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8)
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PVS_VERSION LIMIT_COUNT 1)
string(STRIP "${PVS_VERSION}" PVS_VERSION)

project(OpenAMProphetVS VERSION ${PVS_VERSION} LANGUAGES C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options($<$<AND:$<CXX_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:CXX>>:/Zc:lambda>)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OpenAMSuite)
include(CTest)

# Pure C++17 hardware emulator + hybrid DSP + SysEx core (zero JUCE dependency)
add_library(pvs_core STATIC
    emu/Cpu68k.cpp
    emu/ProphetVsBoard.cpp
    dsp/ProphetVsEngine.cpp
    sysex/ProphetVsSysex.cpp)
set_target_properties(pvs_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_include_directories(pvs_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(pvs_core PRIVATE /O2 /W3)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(pvs_core PRIVATE /clang:-O3)
    endif()
else()
    # Use -iquote so root VERSION file never shadows libc++ <version> on case-insensitive APFS.
    target_compile_options(pvs_core PUBLIC -iquote "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(pvs_core PRIVATE -O3 -Wall -Wextra)
    set_source_files_properties(sysex/ProphetVsSysex.cpp
        PROPERTIES COMPILE_OPTIONS "-O3;-Wall;-Wextra;-Wshadow;-Wunreachable-code")
endif()

option(PVS_BUILD_TESTS "Build MC68000 CPU, circuit, SysEx, and parameter unit tests" ON)
if(PVS_BUILD_TESTS)
    add_executable(test_68k tests/test_68k.cpp)
    target_link_libraries(test_68k PRIVATE pvs_core)
    add_test(NAME test_68k COMMAND test_68k)

    add_executable(test_vs_hw tests/test_vs_hw.cpp)
    target_link_libraries(test_vs_hw PRIVATE pvs_core)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/roms/vs_v12.bin"
       OR EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/roms/prophet_vs_v12.bin"
       OR (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/roms/PROPHET VS 12 [Most Significant Bit].BIN"
           AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/roms/PROPHET VS 12 [Least Significant Bit].BIN"))
        add_test(NAME test_vs_hw COMMAND test_vs_hw WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()

    add_executable(test_vs_circuits tests/test_vs_circuits.cpp)
    target_link_libraries(test_vs_circuits PRIVATE pvs_core)
    add_test(NAME test_vs_circuits COMMAND test_vs_circuits)

    add_executable(test_vs_sysex tests/test_vs_sysex.cpp)
    target_link_libraries(test_vs_sysex PRIVATE pvs_core)
    if(NOT MSVC)
        target_compile_options(test_vs_sysex PRIVATE -O2 -Wall -Wextra -Wshadow -Wunreachable-code)
    endif()
    add_test(NAME test_vs_sysex COMMAND test_vs_sysex "${CMAKE_CURRENT_SOURCE_DIR}/presets")

    add_executable(test_vs_params tests/test_vs_params.cpp)
    target_link_libraries(test_vs_params PRIVATE pvs_core)
    if(NOT MSVC)
        target_compile_options(test_vs_params PRIVATE -O2 -Wall -Wextra -Wshadow -Wunreachable-code)
    endif()
    add_test(NAME test_vs_params COMMAND test_vs_params)
endif()

option(PVS_BUILD_PLUGIN "Build JUCE 8 VST3 / AU / LV2 / CLAP / Standalone plugin" ON)

if(PVS_BUILD_PLUGIN)
    set(PVS_JUCE_DIR "" CACHE PATH "Path to local JUCE 8 checkout (empty: fetch from GitHub)")
    if(PVS_JUCE_DIR)
        add_subdirectory(${PVS_JUCE_DIR} juce)
    else()
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.9
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(juce)
    endif()

    set(PVS_FORMATS "" CACHE STRING "Plugin formats (default: VST3 Standalone; AU on macOS; LV2 on Linux)")
    if(PVS_FORMATS)
        set(FORMATS ${PVS_FORMATS})
    else()
        set(FORMATS VST3 Standalone)
        if(APPLE)
            list(APPEND FORMATS AU)
        elseif(UNIX)
            list(APPEND FORMATS LV2)
        endif()
    endif()

    juce_add_plugin(OpenAMProphetVS
        PRODUCT_NAME "OpenAM-ProphetVS"
        COMPANY_NAME "Alan Marcero"
        BUNDLE_ID "com.alanmarcero.openamprophetvs"
        PLUGIN_MANUFACTURER_CODE Amrc
        PLUGIN_CODE PvS1
        FORMATS ${FORMATS}
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Instrument Synth
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        LV2URI "https://github.com/alanmarcero/OpenAM-ProphetVS"
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
        MICROPHONE_PERMISSION_ENABLED FALSE)

    juce_add_binary_data(PvsFontData
        HEADER_NAME "PvsFontData.h"
        NAMESPACE pvsfonts
        SOURCES
            fonts/Archivo-BoldItalic.ttf
            fonts/Archivo-Italic.ttf
            fonts/Archivo-SemiBoldItalic.ttf
            fonts/ArchivoCondensed-BoldItalic.ttf
            fonts/ArchivoSemiCondensed-Bold.ttf
            fonts/JetBrainsMono-Medium.ttf)

    juce_add_binary_data(PvsPresetData
        HEADER_NAME "PvsPresetData.h"
        NAMESPACE pvspresets
        SOURCES
            presets/Alan_M_ProphetVS_Bank_A.syx
            presets/Alan_M_ProphetVS_Waves_A.syx
            presets/sci_factory_set1_patches.syx
            presets/sci_factory_set1_waves.syx
            presets/sci_factory_rom_cart_patches.syx
            presets/sci_factory_rom_cart_waves.syx
            presets/sci_factory_cart1_patches.syx
            presets/sci_midi_set5_patches.syx
            presets/sci_midi_set3_patches.syx
            presets/sci_midi_set3_5_waves.syx
            presets/cary_collection_patches.syx
            presets/cary_collection_waves.syx
            presets/vs_keyboard_library_patches.syx
            presets/vs_keyboard_library_waves.syx
            presets/christian_internal_patches.syx
            presets/christian_internal_waves.syx
            presets/john_moser_patches.syx
            presets/john_moser_waves.syx
            presets/akwf_cc0_waves.syx)

    set(PVS_PLUGIN_SOURCES
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/ProphetVsPanel.cpp
        src/ui/ProphetVsProgrammer.cpp
        src/ui/ProphetVsEditorDeck.cpp)

    target_sources(OpenAMProphetVS PRIVATE ${PVS_PLUGIN_SOURCES})
    target_include_directories(OpenAMProphetVS PRIVATE src)
    if(NOT MSVC)
        set_source_files_properties(${PVS_PLUGIN_SOURCES}
            PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wshadow;-Wunreachable-code")
    endif()
    target_compile_definitions(OpenAMProphetVS PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_REPORT_APP_USAGE=0)
    target_link_libraries(OpenAMProphetVS
        PRIVATE
            pvs_core
            PvsFontData
            PvsPresetData
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
        PUBLIC
            juce::juce_recommended_config_flags)
    if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(OpenAMProphetVS PUBLIC /O2 /clang:-O3)
        add_library(openampvs_clang_o3 INTERFACE)
        target_compile_options(openampvs_clang_o3 INTERFACE /O2 /clang:-O3)
        target_link_libraries(OpenAMProphetVS PUBLIC openampvs_clang_o3)
    endif()

    openam_configure_audio_drivers(OpenAMProphetVS)
    openam_attach_low_latency_standalone(OpenAMProphetVS "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
    openam_add_clap_target(OpenAMProphetVS "com.alanmarcero.openamprophetvs" instrument synthesizer polyphonic stereo)
    openam_sign_macos_bundles(OpenAMProphetVS)

    option(PVS_SNAPSHOT "Build headless UI screenshot renderer" ON)
    if(PVS_SNAPSHOT)
        juce_add_console_app(OpenAmPvsShot PRODUCT_NAME "OpenAmPvsShot")
        target_sources(OpenAmPvsShot PRIVATE tools/snapshot.cpp ${PVS_PLUGIN_SOURCES})
        target_include_directories(OpenAmPvsShot PRIVATE src)
        if(NOT MSVC)
            set_source_files_properties(tools/snapshot.cpp ${PVS_PLUGIN_SOURCES}
                PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wshadow;-Wunreachable-code")
        endif()
        target_compile_definitions(OpenAmPvsShot PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            JUCE_STANDALONE_APPLICATION=1
            JucePlugin_Build_Standalone=0
            JucePlugin_VersionString="${PVS_VERSION}"
            JUCE_MODAL_LOOPS_PERMITTED=1)
        target_link_libraries(OpenAmPvsShot PRIVATE
            pvs_core
            PvsFontData
            PvsPresetData
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
            juce::juce_recommended_config_flags)
        if(MSVC)
            target_link_options(OpenAmPvsShot PRIVATE /STACK:16777216)
        endif()
        add_test(NAME pvs_ui_suite_checks COMMAND OpenAmPvsShot --demo --norom --test-ui)
    endif()
endif()
