# OpenAM-R2: the plugin (VST3, AU on the Mac) and the standalone app, with JUCE 8.
#   cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --config Release
# JUCE comes from GitHub (or -DOPENAMR2_JUCE_DIR=/path/to/JUCE).
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
    endif()
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# the version: the release's own number (VERSION), also the one the DAW shows in the plugin's info
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PLUGIN_VERSION LIMIT_COUNT 1)
string(STRIP "${PLUGIN_VERSION}" PLUGIN_VERSION)
project(OpenAMR2 VERSION ${PLUGIN_VERSION} LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options($<$<AND:$<CXX_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:CXX>>:/Zc:lambda>)

set(OPENAMR2_JUCE_DIR "" CACHE PATH "a JUCE checkout (empty: from GitHub)")
if(OPENAMR2_JUCE_DIR)
    add_subdirectory(${OPENAMR2_JUCE_DIR} juce)
else()
    include(FetchContent)
    FetchContent_Declare(juce
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.9
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(juce)
endif()

set(OPENAMR2_FORMATS VST3 Standalone)
if(OPENAMR2_LOCAL_TEST)
    set(OPENAMR2_FORMATS VST3)
endif()
if(APPLE)
    list(APPEND OPENAMR2_FORMATS AU)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND OPENAMR2_FORMATS LV2)
endif()

juce_add_plugin(OpenAMR2
    PRODUCT_NAME "OpenAM-R2"
    COMPANY_NAME "Alan Marcero"
    BUNDLE_ID "com.alanmarcero.openamr2"
    LV2URI "https://github.com/alanmarcero/OpenAM-R2"
    PLUGIN_MANUFACTURER_CODE Amrc
    PLUGIN_CODE Oar2
    FORMATS ${OPENAMR2_FORMATS}
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Synth
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
    MICROPHONE_PERMISSION_ENABLED FALSE)

juce_add_binary_data(OpenAMR2Data SOURCES
    fonts/Saira-Bold.ttf
    fonts/Saira-SemiCondensedBold.ttf
    fonts/Saira-SemiCondensedMedium.ttf
    fonts/Saira-ExpandedExtraBold.ttf
    fonts/OFL-Saira.txt
    presets/Alan-M_Prophet_08_Patches_rev4.syx)

target_sources(OpenAMR2 PRIVATE
    src/PluginProcessor.cpp
    src/PluginEditor.cpp
    src/ui/Look.cpp
    src/ui/Render.cpp
    dsp/Engine.cpp
    dsp/Params.cpp
    dsp/P08Program.cpp
    dsp/P08Syx.cpp
    dsp/Rev2Midi.cpp
    dsp/Rev2Syx.cpp)

target_include_directories(OpenAMR2 PRIVATE dsp src)

target_compile_definitions(OpenAMR2 PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

set(_openam_lto_flags juce::juce_recommended_lto_flags)
add_library(openamr2_opt_flags INTERFACE)
if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(_openam_lto_flags "")
    target_compile_options(openamr2_opt_flags INTERFACE
        $<$<NOT:$<CONFIG:Debug>>:/O2>
        $<$<NOT:$<CONFIG:Debug>>:/clang:-O3>)
endif()

target_link_libraries(OpenAMR2 PRIVATE
    OpenAMR2Data
    juce::juce_audio_utils
    $<$<PLATFORM_ID:Linux>:atomic>
    PUBLIC
    juce::juce_recommended_config_flags
    ${_openam_lto_flags}
    juce::juce_recommended_warning_flags
    openamr2_opt_flags)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/OpenAMSuite.cmake")
openam_configure_audio_drivers(OpenAMR2)
openam_attach_low_latency_standalone(OpenAMR2 "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
openam_add_clap_target(OpenAMR2 "com.alanmarcero.openamr2" instrument synthesizer analog stereo)
openam_sign_macos_bundles(OpenAMR2)

# a picture of the editor, without a window (tools/snapshot.cpp): -DOPENAMR2_SNAPSHOT=ON
option(OPENAMR2_SNAPSHOT "build OpenAMR2Shot, the editor's picture" OFF)
if(OPENAMR2_SNAPSHOT)
    juce_add_console_app(OpenAMR2Shot PRODUCT_NAME "OpenAMR2Shot")
    target_sources(OpenAMR2Shot PRIVATE tools/snapshot.cpp src/PluginProcessor.cpp src/PluginEditor.cpp src/ui/Look.cpp src/ui/Render.cpp
        dsp/Engine.cpp dsp/Params.cpp dsp/P08Program.cpp dsp/P08Syx.cpp dsp/Rev2Midi.cpp dsp/Rev2Syx.cpp)
    target_include_directories(OpenAMR2Shot PRIVATE dsp src)
    target_compile_definitions(OpenAMR2Shot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1
        JucePlugin_Build_Standalone=0 JUCE_MODAL_LOOPS_PERMITTED=1
        JucePlugin_VersionString="${PLUGIN_VERSION}")
    target_link_libraries(OpenAMR2Shot PRIVATE OpenAMR2Data juce::juce_audio_utils $<$<PLATFORM_ID:Linux>:atomic> juce::juce_recommended_config_flags openamr2_opt_flags)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(openamr2_engine_tests tests/engine_tests.cpp dsp/Engine.cpp dsp/Params.cpp dsp/Rev2Syx.cpp dsp/P08Program.cpp dsp/P08Syx.cpp)
    target_include_directories(openamr2_engine_tests PRIVATE dsp)
    target_compile_definitions(openamr2_engine_tests PRIVATE _USE_MATH_DEFINES
        OPENAMR2_BANK="${CMAKE_CURRENT_SOURCE_DIR}/presets/Alan-M_Prophet_08_Patches_rev4.syx")
    target_link_libraries(openamr2_engine_tests PRIVATE openamr2_opt_flags)
    add_test(NAME openamr2_engine_tests COMMAND openamr2_engine_tests)

    add_executable(openamr2_midi_tests tests/midi_tests.cpp dsp/Rev2Midi.cpp dsp/Rev2Syx.cpp dsp/Params.cpp)
    target_include_directories(openamr2_midi_tests PRIVATE dsp)
    target_link_libraries(openamr2_midi_tests PRIVATE openamr2_opt_flags)
    add_test(NAME openamr2_midi_tests COMMAND openamr2_midi_tests)

    add_executable(openamr2_sysex_tests tests/sysex_tests.cpp dsp/P08Program.cpp dsp/P08Syx.cpp dsp/Rev2Syx.cpp dsp/Params.cpp)
    target_include_directories(openamr2_sysex_tests PRIVATE dsp)
    target_link_libraries(openamr2_sysex_tests PRIVATE openamr2_opt_flags)
    add_test(NAME openamr2_sysex_tests COMMAND openamr2_sysex_tests "${CMAKE_CURRENT_SOURCE_DIR}/presets/Alan-M_Prophet_08_Patches_rev4.syx")

    if(OPENAMR2_SNAPSHOT)
        add_test(NAME openamr2_host_shot COMMAND OpenAMR2Shot "${CMAKE_BINARY_DIR}/openamr2_ctest_shot.png" 0.75)
    endif()
endif()
