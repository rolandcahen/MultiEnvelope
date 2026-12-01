cmake_minimum_required(VERSION 3.22)

project(MultiEnvelope VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "" FORCE)

add_subdirectory(JUCE)

juce_add_plugin(MultiEnvelope
    COMPANY_NAME                "RolandCahen"
    COMPANY_CODE                "RCah"
    PLUGIN_MANUFACTURER_CODE    "RCah"
    PLUGIN_CODE                 "MEnv"
    BUNDLE_ID                   "fr.rolandcahen.multienvelope"
    PRODUCT_NAME                "Multi Envelope"
    DESCRIPTION                 "Enveloppe de volume relative (BPF) globale et par canal pour fichiers multicanaux"
    FORMATS                     VST3 AU
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            FALSE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES             Fx Tools Surround
    AU_MAIN_TYPE                kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD     TRUE)

target_sources(MultiEnvelope PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(MultiEnvelope PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(MultiEnvelope
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Tests : cmake --build build --target EnvelopeTest && ./build/EnvelopeTest_artefacts/Release/EnvelopeTest
juce_add_console_app(EnvelopeTest PRODUCT_NAME "EnvelopeTest")
target_sources(EnvelopeTest PRIVATE Tests/EnvelopeTest.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_compile_definitions(EnvelopeTest PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JucePlugin_Name="Multi Envelope")
set_target_properties(EnvelopeTest PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_link_libraries(EnvelopeTest PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
