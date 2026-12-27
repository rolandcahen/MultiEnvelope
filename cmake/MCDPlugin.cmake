# Reglages communs a tous les plug-ins de la collection.
#
# mcd_add_plugin(<cible> CODE <4 car.> BUNDLE <suffixe> NAME <nom> DESCRIPTION <texte>
#                VERSION <x.y.z> CATEGORIES <...> SOURCES <...> [KEYBOARD])
#
# CODE, BUNDLE et NAME identifient le plug-in dans les sessions des DAW : ne jamais les changer.
function(mcd_add_plugin target)
    cmake_parse_arguments(P "KEYBOARD" "CODE;BUNDLE;NAME;DESCRIPTION;VERSION" "CATEGORIES;SOURCES" ${ARGN})
    if(P_KEYBOARD)
        set(focus TRUE)
    else()
        set(focus FALSE)
    endif()

    juce_add_plugin(${target}
        VERSION                     ${P_VERSION}
        COMPANY_NAME                "RolandCahen"
        COMPANY_CODE                "RCah"
        PLUGIN_MANUFACTURER_CODE    "RCah"
        PLUGIN_CODE                 "${P_CODE}"
        BUNDLE_ID                   "fr.rolandcahen.${P_BUNDLE}"
        PRODUCT_NAME                "${P_NAME}"
        DESCRIPTION                 "${P_DESCRIPTION}"
        FORMATS                     VST3 AU
        IS_SYNTH                    FALSE
        NEEDS_MIDI_INPUT            FALSE
        NEEDS_MIDI_OUTPUT           FALSE
        IS_MIDI_EFFECT              FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS ${focus}
        VST3_CATEGORIES             ${P_CATEGORIES}
        AU_MAIN_TYPE                kAudioUnitType_Effect
        COPY_PLUGIN_AFTER_BUILD     ${MCD_INSTALL})

    target_sources(${target} PRIVATE ${P_SOURCES})
    target_compile_definitions(${target} PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)
    target_link_libraries(${target}
        PRIVATE mcd_core juce::juce_audio_utils
        PUBLIC  juce::juce_recommended_config_flags
                juce::juce_recommended_lto_flags
                juce::juce_recommended_warning_flags)
endfunction()

# mcd_add_test(<cible> NAME <nom du plug-in> SOURCES <...>)
function(mcd_add_test target)
    cmake_parse_arguments(P "" "NAME" "SOURCES" ${ARGN})
    juce_add_console_app(${target} PRODUCT_NAME "${target}")
    target_sources(${target} PRIVATE ${P_SOURCES})
    target_compile_definitions(${target} PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 "JucePlugin_Name=\"${P_NAME}\"")
    target_link_libraries(${target} PRIVATE mcd_core juce::juce_audio_utils juce::juce_recommended_config_flags)
    add_test(NAME ${target} COMMAND ${target})
endfunction()
