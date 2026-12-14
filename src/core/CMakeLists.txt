add_library(plugit_core STATIC
    CoreVersion.cpp
    ExecutionTape.cpp
    GraphCompiler.cpp
    NeuralEngine.cpp
    SfzParser.cpp
    DfdStreamEngine.cpp
    SamplePackArchive.cpp
    datit/DatitLexer.cpp
    datit/DatitType.cpp
    datit/DatitAst.cpp
    datit/DatitParser.cpp
    datit/DatitParserV2.cpp
    datit/DatitAnalyzer.cpp
    datit/DatitAnalyzerV2.cpp
    datit/DatitCompilerFrontend.cpp
    datit/DatitBytecode.cpp
    datit/DatitCodegen.cpp
    datit/DatitCodegenExpr.cpp
    datit/DatitOptimizer.cpp
    datit/DatitOptimizerPasses.cpp
    datit/DatitVm.cpp
    datit/DatitFeedWorker.cpp
    datit/DatitCompiler.cpp
    datit/DatitCppTranspiler.cpp
    datit/DatitCppTranspilerV2.cpp
    scene/MultipassShaderParser.cpp
    scene/SvgPathTessellator.cpp
    scene/SceneScriptEngine.cpp
    scene/SceneScriptWorker.cpp
    scene/SurfaceShaderCompiler.cpp
    scene/MeshGeometry.cpp
    scene/MeshModelLoader.cpp
    scene/MeshSdfAndSubdiv.cpp
    scene/GameWorldEngine.cpp
    scene/HdrEnvironmentLoader.cpp
    scene/GlslShaderTranspiler.cpp
    scene/QuickJsSceneSandbox.cpp
    scene/QuickJsSceneBindings.cpp
    host/OsSharedMemory.cpp
    host/Vst3CatalogTypes.cpp
)

target_include_directories(plugit_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(plugit_core
    PUBLIC
        signalsmith-stretch
        RTNeural
        nlohmann_json::nlohmann_json
    PRIVATE
        qjs
)

target_compile_definitions(plugit_core
    PRIVATE
        PLUGIT_HAS_QUICKJS=1
)

target_compile_features(plugit_core PUBLIC cxx_std_20)
