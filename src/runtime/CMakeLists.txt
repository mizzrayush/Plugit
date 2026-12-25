add_library(plugit_runtime STATIC
    PlugitAudioProcessor.cpp
    PlugitAraSession.cpp
    PlugitAraSessionEdits.cpp
    PlugitAraSessionExport.cpp
    AraTimelinePainter.cpp
    AraInspectorOverlay.cpp
    AraTimelineInteraction.cpp
    DynamicEqWidget.cpp
    LicenseOverlayComponent.cpp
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
    ScenePerformUtilityBar.cpp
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
    MNodesWidgetPainters.cpp
    MNodesWidgetMetersAndInsets.cpp
    XInputGamepadPoller.cpp
    LiveSceneZones.cpp
    LiveScene2DRenderer.cpp
    LiveSceneRuntime.cpp
    OpenGl3DPbrShaders.cpp
    OpenGlMultipassFbo.cpp
    OpenGl3DPbrEngine.cpp
    ScriptCanvasRenderer.cpp
    WebViewSceneHost.cpp
    GameRuntimeSession.cpp
    Vst3WorkerSupervisor.cpp
    Vst3PluginScanner.cpp
)

target_include_directories(plugit_runtime
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(PLUGIT_HAS_WEBVIEW2)
    target_compile_definitions(plugit_runtime
        PUBLIC
            JUCE_WEB_BROWSER=1
            JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
            JUCE_USE_WIN_WEBVIEW2=1
            PLUGIT_HAS_WEBVIEW2=1
            JUCE_VST3_CAN_REPLACE_VST2=0
    )
    target_link_libraries(plugit_runtime PUBLIC juce::juce_webview2)
else()
    target_compile_definitions(plugit_runtime
        PUBLIC
            JUCE_WEB_BROWSER=0
            PLUGIT_HAS_WEBVIEW2=0
            JUCE_VST3_CAN_REPLACE_VST2=0
    )
endif()
if((PLUGIT_BUILD_STUDIO AND UNIX AND NOT APPLE) OR PLUGIT_EXPORT_NETWORKING)
    target_compile_definitions(plugit_runtime PUBLIC JUCE_USE_CURL=1)
else()
    target_compile_definitions(plugit_runtime PUBLIC JUCE_USE_CURL=0)
endif()

if(PLUGIT_HAS_ARA2 AND TARGET juce_ara_sdk)
    target_compile_definitions(plugit_runtime PUBLIC PLUGIT_HAS_ARA2=1)
    target_link_libraries(plugit_runtime PUBLIC juce_ara_sdk)
else()
    target_compile_definitions(plugit_runtime PUBLIC PLUGIT_HAS_ARA2=0)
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
