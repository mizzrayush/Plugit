add_library(plugit_runtime STATIC
    PlugitAudioProcessor.cpp
    JuceAudioCodecBridge.cpp
    PlugitExportedProcessor.cpp
    UserPresetStore.cpp
    PlugitPerformEditor.cpp
    RackCanvasRuntime.cpp
    RackCanvasBrowser.cpp
    ScenePerformWidgets.cpp
    ScenePerformMorphAndPresets.cpp
    DevicePresetBrowserOverlay.cpp
    ScenePerformComponent.cpp
    ShaderPresets.cpp
    ShaderPresetsPart2.cpp
    ShaderPresetsPart3.cpp
    ShaderCache.cpp
    SceneGpuRenderer.cpp
    SceneSoftwareRasterizer.cpp
    Scene3DPbrRenderer.cpp
    JoltPhysicsWorld.cpp
    SpatialAudioEngine.cpp
    HardwareSkinRenderer.cpp
    HardwareSkinWidgets.cpp
    PlugitEmbeddedFontsData.cpp
    PlugitFontManager.cpp
    BoutiqueWidgetStyles.cpp
    XInputGamepadPoller.cpp
    LiveSceneZones.cpp
    LiveScene2DRenderer.cpp
    LiveSceneRuntime.cpp
    OpenGl3DPbrShaders.cpp
    OpenGlMultipassFbo.cpp
    OpenGl3DPbrEngine.cpp
    ScriptCanvasRenderer.cpp
    GameRuntimeSession.cpp
    Vst3WorkerSupervisor.cpp
    Vst3PluginScanner.cpp
)

target_include_directories(plugit_runtime
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_definitions(plugit_runtime
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)
if(UNIX AND NOT APPLE)
    target_compile_definitions(plugit_runtime PUBLIC JUCE_USE_CURL=1)
else()
    target_compile_definitions(plugit_runtime PUBLIC JUCE_USE_CURL=0)
endif()

target_link_libraries(plugit_runtime
    PUBLIC
        plugit_model
        Jolt
        clap_juce_extensions
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_opengl
)
