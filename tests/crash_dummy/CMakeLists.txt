juce_add_plugin(PlugitCrashDummy
    COMPANY_NAME             "PlugitTests"
    BUNDLE_ID                "com.plugit.tests.crashdummy"
    PLUGIN_NAME              "PlugitCrashDummy"
    PRODUCT_NAME             "PlugitCrashDummy"
    PLUGIN_MANUFACTURER_CODE Plgt
    PLUGIN_CODE              Pcdm
    IS_SYNTH                 FALSE
    NEEDS_MIDI_INPUT         TRUE
    NEEDS_MIDI_OUTPUT        TRUE
    IS_MIDI_EFFECT           FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD  FALSE
    FORMATS                  VST3
)

target_sources(PlugitCrashDummy
    PRIVATE
        CrashDummyProcessor.cpp
)

target_compile_definitions(PlugitCrashDummy
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
)

target_link_libraries(PlugitCrashDummy
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
