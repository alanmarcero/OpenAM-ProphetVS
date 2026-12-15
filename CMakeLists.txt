# OpenAM-ProphetVS — Hardware-Level Sequential Circuits Prophet VS Emulator (VST3 / Standalone)
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8)
endif()

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PVS_VERSION LIMIT_COUNT 1)
string(STRIP "${PVS_VERSION}" PVS_VERSION)

project(OpenAMProphetVS VERSION ${PVS_VERSION} LANGUAGES C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OpenAMSuite)
include(CTest)

# Pure C++17 hardware emulator + hybrid DSP core (zero JUCE dependency)
add_library(pvs_core STATIC
    emu/Cpu68k.cpp
    emu/ProphetVsBoard.cpp
    dsp/ProphetVsEngine.cpp)
if(MSVC)
    target_include_directories(pvs_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(pvs_core PRIVATE /O2 /W3)
else()
    # Use -iquote so root VERSION file never shadows libc++ <version> on case-insensitive APFS.
    target_compile_options(pvs_core PUBLIC -iquote "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(pvs_core PRIVATE -O3 -Wall -Wextra)
endif()

option(PVS_BUILD_TESTS "Build MC68000 CPU and Prophet VS hardware verification tests" ON)
if(PVS_BUILD_TESTS)
    add_executable(test_68k tests/test_68k.cpp)
    target_link_libraries(test_68k PRIVATE pvs_core)
    add_test(NAME test_68k COMMAND test_68k)

    add_executable(test_vs_hw tests/test_vs_hw.cpp)
    target_link_libraries(test_vs_hw PRIVATE pvs_core)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/roms/vs_v12.bin" OR EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/roms/prophet_vs_v12.bin")
        add_test(NAME test_vs_hw COMMAND test_vs_hw WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()

    add_executable(test_vs_circuits tests/test_vs_circuits.cpp)
    target_link_libraries(test_vs_circuits PRIVATE pvs_core)
    add_test(NAME test_vs_circuits COMMAND test_vs_circuits)
endif()

option(PVS_BUILD_PLUGIN "Build JUCE 8 VST3 / Standalone plugin" ON)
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
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Instrument Synth
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        LV2URI "https://github.com/alanmarcero/OpenAM-ProphetVS"
        MICROPHONE_PERMISSION_ENABLED FALSE)

    juce_add_binary_data(PvsFontData
        HEADER_NAME "PvsFontData.h"
        NAMESPACE pvsfonts
        SOURCES
            fonts/Michroma-Regular.ttf
            fonts/ArchivoCondensed-Bold.ttf
            fonts/ArchivoSemiCondensed-Bold.ttf
            fonts/Jost-Medium.ttf
            fonts/Jost-SemiBold.ttf
            fonts/JetBrainsMono-Medium.ttf)

    set(PVS_PLUGIN_SOURCES
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/ProphetVsPanel.cpp)

    target_sources(OpenAMProphetVS PRIVATE ${PVS_PLUGIN_SOURCES})
    target_include_directories(OpenAMProphetVS PRIVATE src)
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
            juce::juce_audio_utils
            juce::juce_gui_extra
        PUBLIC
            juce::juce_recommended_config_flags)

    openam_configure_audio_drivers(OpenAMProphetVS)
    openam_attach_low_latency_standalone(OpenAMProphetVS "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
    openam_add_clap_target(OpenAMProphetVS "com.alanmarcero.openamprophetvs" instrument synthesizer polyphonic stereo)
    openam_sign_macos_bundles(OpenAMProphetVS)

    option(PVS_SNAPSHOT "Build headless UI screenshot renderer" ON)
    if(PVS_SNAPSHOT)
        juce_add_console_app(OpenAmPvsShot PRODUCT_NAME "OpenAmPvsShot")
        target_sources(OpenAmPvsShot PRIVATE tools/snapshot.cpp ${PVS_PLUGIN_SOURCES})
        target_include_directories(OpenAmPvsShot PRIVATE src)
        target_compile_definitions(OpenAmPvsShot PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            JUCE_STANDALONE_APPLICATION=1
            JucePlugin_Build_Standalone=0
            JUCE_MODAL_LOOPS_PERMITTED=1)
        target_link_libraries(OpenAmPvsShot PRIVATE
            pvs_core
            PvsFontData
            juce::juce_audio_utils
            juce::juce_gui_extra
            juce::juce_recommended_config_flags)
        add_test(NAME pvs_ui_suite_checks COMMAND OpenAmPvsShot --verify-ui)
    endif()
endif()
