# REEVES' engine tests (engine_tests.cpp): the engine alone, without JUCE.
#   cmake -S tests -B build-tests -DCMAKE_BUILD_TYPE=Release && cmake --build build-tests && build-tests/engine_tests
cmake_minimum_required(VERSION 3.22)
project(ReevesTests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
set(R ${CMAKE_CURRENT_SOURCE_DIR}/..)
add_executable(engine_tests engine_tests.cpp ${R}/dsp/Engine.cpp ${R}/dsp/Params.cpp ${R}/dsp/Rev2Syx.cpp)
target_sources(engine_tests PRIVATE ${R}/dsp/P08Program.cpp ${R}/dsp/P08Syx.cpp)
target_include_directories(engine_tests PRIVATE ${R}/dsp)
target_compile_definitions(engine_tests PRIVATE _USE_MATH_DEFINES
                           OPENAMR2_BANK="${R}/presets/Alan-M_Prophet_08_Patches_rev4.syx")
if(MSVC)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set(_test_opt $<$<NOT:$<CONFIG:Debug>>:/O2> $<$<NOT:$<CONFIG:Debug>>:/clang:-O3> /W3)
    else()
        set(_test_opt $<$<NOT:$<CONFIG:Debug>>:/O2> /W3)
    endif()
else()
    set(_test_opt -O2 -Wall -Wextra)
endif()
target_compile_options(engine_tests PRIVATE ${_test_opt})

# the Rev2's MIDI tables: midi_tests
add_executable(midi_tests midi_tests.cpp ${R}/dsp/Rev2Midi.cpp ${R}/dsp/Rev2Syx.cpp ${R}/dsp/Params.cpp)
target_include_directories(midi_tests PRIVATE ${R}/dsp)
target_compile_options(midi_tests PRIVATE ${_test_opt})

# the SysEx codecs: sysex_tests presets/Alan-M_Prophet_08_Patches_rev4.syx ['08 factory bank] [Rev2 factory bank]
add_executable(sysex_tests sysex_tests.cpp ${R}/dsp/P08Program.cpp ${R}/dsp/P08Syx.cpp ${R}/dsp/Rev2Syx.cpp ${R}/dsp/Params.cpp)
target_include_directories(sysex_tests PRIVATE ${R}/dsp)
target_compile_options(sysex_tests PRIVATE ${_test_opt})
