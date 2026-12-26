# Flip beat lock tests, on their own (no webview needed):
#   cmake -S tools/beatgrid -B build/beatgrid -DJUCE_DIR_SRC=<a JUCE 8.0.4 checkout, e.g. build/_deps/juce-src>
#   cmake --build build/beatgrid && build/beatgrid/BeatGridTest_artefacts/BeatGridTest
cmake_minimum_required(VERSION 3.22)
project(BeatGridTest VERSION 1.0)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_subdirectory(${JUCE_DIR_SRC} juce)
juce_add_console_app(BeatGridTest)
set(S ${CMAKE_CURRENT_SOURCE_DIR}/../../Source)
target_sources(BeatGridTest PRIVATE test_beatgrid.cpp ${S}/BeatGrid.cpp ${S}/SlicePlayer.cpp ${S}/FlipEngine.cpp ${S}/ChordDetect.cpp ${S}/RiffHouseEngine.cpp ${S}/ArrangementImport.cpp)
if(APPLE)
    target_sources(BeatGridTest PRIVATE ${S}/CloudFile.mm)
endif()
target_include_directories(BeatGridTest PRIVATE ${S})
target_compile_definitions(BeatGridTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(BeatGridTest PRIVATE juce::juce_audio_formats juce::juce_audio_basics juce::juce_audio_processors juce::juce_data_structures juce::juce_dsp juce::juce_events)
