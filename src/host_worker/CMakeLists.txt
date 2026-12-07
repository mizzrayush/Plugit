juce_add_console_app(PlugitHostWorker
    PRODUCT_NAME "PlugitHostWorker"
)

target_sources(PlugitHostWorker
    PRIVATE
        main.cpp
        WorkerScanMode.cpp
        WorkerAudioLoop.cpp
        WorkerControlServer.cpp
)

target_include_directories(PlugitHostWorker
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/src/core/include
)

target_compile_definitions(PlugitHostWorker
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_PLUGINHOST_VST3=1
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
)

target_link_libraries(PlugitHostWorker
    PRIVATE
        plugit_core
        juce::juce_audio_processors
        juce::juce_audio_basics
        juce::juce_gui_basics
        juce::juce_gui_extra
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
