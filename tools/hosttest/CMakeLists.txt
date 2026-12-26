# Loads the built VST3 in a tiny host: plays a slice by MIDI, saves, reopens. Linux: run under xvfb.
#   cmake -S tools/hosttest -B build/hosttest -DJUCE_DIR_SRC=<JUCE 8.0.4>; HostTest "<path to>/GHS FX Companion.vst3" [an audio file to load]
cmake_minimum_required(VERSION 3.22)
project(HostTest VERSION 1.0)
set(CMAKE_CXX_STANDARD 17)
add_subdirectory(${JUCE_DIR_SRC} juce)
juce_add_console_app(HostTest)
target_sources(HostTest PRIVATE main.cpp)
target_compile_definitions(HostTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_PLUGINHOST_VST3=1)
target_link_libraries(HostTest PRIVATE juce::juce_audio_processors juce::juce_audio_formats juce::juce_data_structures)
