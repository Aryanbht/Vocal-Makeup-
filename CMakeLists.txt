cmake_minimum_required(VERSION 3.22)

project(VocalMakeup VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# Fetch JUCE 8 (pin a stable release tag).
# If you already have JUCE 8 locally, pass -DFETCHCONTENT_SOURCE_DIR_JUCE="C:/path/to/JUCE"
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.6
    GIT_SHALLOW    TRUE
)

FetchContent_MakeAvailable(JUCE)

juce_add_plugin(VocalMakeup
    COMPANY_NAME                "VocalMakeup"
    BUNDLE_ID                   "com.vocalmakeup.plugin"
    PLUGIN_MANUFACTURER_CODE    Vmku
    PLUGIN_CODE                 Vm01
    FORMATS                     VST3
    PRODUCT_NAME                "Vocal Makeup"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            FALSE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    VST3_CATEGORIES             "Fx" "Dynamics" "EQ"
)

target_sources(VocalMakeup
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginProcessor.h
        Source/PluginEditor.cpp
        Source/PluginEditor.h
        Source/DSP/GainAndHighPass.cpp
        Source/DSP/GainAndHighPass.h
        Source/DSP/MatchEq.cpp
        Source/DSP/MatchEq.h
        Source/DSP/VocalCompressor.cpp
        Source/DSP/VocalCompressor.h
        Source/DSP/DynamicEq.cpp
        Source/DSP/DynamicEq.h
        Source/DSP/ResonanceSuppressor.cpp
        Source/DSP/ResonanceSuppressor.h
        Source/DSP/DeEsserAndTone.cpp
        Source/DSP/DeEsserAndTone.h
        Source/Analysis/LockFreeAudioFifo.h
        Source/Analysis/VocalAnalyzer.cpp
        Source/Analysis/VocalAnalyzer.h
        Source/UI/SpectrumAnalyzerComponent.cpp
        Source/UI/SpectrumAnalyzerComponent.h
        Source/UI/CompGraphComponent.cpp
        Source/UI/CompGraphComponent.h
        Source/UI/NeonLookAndFeel.h
)

target_compile_definitions(VocalMakeup
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(VocalMakeup
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# Automated Learn verification test (boomy vs bright signals)
add_executable(LearnAnalyzerTest
    Tests/LearnAnalyzerTest.cpp
    Source/Analysis/VocalAnalyzer.cpp
    Source/DSP/GainAndHighPass.cpp
    Source/DSP/MatchEq.cpp
    Source/DSP/DynamicEq.cpp
    Source/DSP/VocalCompressor.cpp
)
target_include_directories(LearnAnalyzerTest PRIVATE Source)
target_link_libraries(LearnAnalyzerTest PRIVATE juce::juce_dsp juce::juce_core juce::juce_audio_basics)
target_compile_definitions(LearnAnalyzerTest PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
