cmake_minimum_required(VERSION 3.22)

project(Plugit VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(PLUGIT_BUILD_TESTS "Build Catch2 unit tests" ON)
option(PLUGIT_BUILD_STUDIO "Build PlugitStudio plugin & standalone app" ON)
option(PLUGIT_CUSTOM_LICENSING "Enable custom maker licensing hooks in exported plugins" OFF)
option(PLUGIT_ENABLE_WEBVIEW2 "Enable opt-in JUCE 8 WebView2 UI when WebView2 SDK is available" ON)
option(PLUGIT_ENABLE_ARA2 "Fetch Celemony ARA_SDK and enable ARA2 support" ON)
option(PLUGIT_ENABLE_LOCAL_LLM "Enable built-in offline model.gguf LLM runtime in PlugitStudio via llama.cpp" ON)
option(PLUGIT_LLM_GPU_AUTO "Enable Vulkan/CUDA GPU acceleration for local GGUF LLM when SDKs are available" ON)
option(PLUGIT_ENABLE_ONNX "Enable generic ml.onnx_runtime node via prebuilt ONNX Runtime on Windows" ON)
option(PLUGIT_EMBED_REPO_ROOT "Embed source tree root path for dev/tests" ON)
option(PLUGIT_EXPORT_NETWORKING "Enable JUCE_USE_CURL in exported plugin builds" OFF)

include(FetchContent)

# ------------------------------------------------------------------------------
# Dependencies (Pinned for reproducible builds across sessions)
# ------------------------------------------------------------------------------
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.17-security
    GIT_SHALLOW    TRUE
)

FetchContent_Declare(
    clap_juce_extensions
    GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
    GIT_TAG        3837f4a6ed2ab0ba46aba69ae5b7041c7c64ce74
)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.12.0
    GIT_SHALLOW    TRUE
)

# Jolt Physics v5.3.0 (used strictly inside plugit_runtime; runtime-safe MSVC /MD + RTTI)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        v5.3.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  Build
)

# QuickJS-ng v0.9.0 (sandboxed ES2023 JS engine inside plugit_core)
set(QJS_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(QJS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(QJS_ENABLE_ASAN OFF CACHE BOOL "" FORCE)
set(QJS_ENABLE_MSAN OFF CACHE BOOL "" FORCE)
set(QJS_ENABLE_UBSAN OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    quickjs
    GIT_REPOSITORY https://github.com/quickjs-ng/quickjs.git
    GIT_TAG        v0.9.0
    GIT_SHALLOW    TRUE
)

# Signalsmith Stretch v1.4.0 + Linear v0.6.4 (MIT, header-only C++20 for fx.stretch_pitch)
FetchContent_Declare(
    signalsmith_linear
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
    GIT_TAG        0.6.4
    GIT_SHALLOW    TRUE
)

FetchContent_Declare(
    signalsmith_stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG        1.4.0
    GIT_SHALLOW    TRUE
)

# RTNeural (BSD-3-Clause, AVX2/SSE2 via xsimd for fx.neural_amp)
set(RTNEURAL_XSIMD ON CACHE BOOL "" FORCE)
set(RTNEURAL_EIGEN OFF CACHE BOOL "" FORCE)
set(RTNEURAL_STL OFF CACHE BOOL "" FORCE)
if(NOT DEFINED RTNEURAL_USE_AVX)
    if(APPLE AND (CMAKE_OSX_ARCHITECTURES MATCHES "arm64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64"))
        set(RTNEURAL_USE_AVX OFF CACHE BOOL "" FORCE)
    elseif(UNIX AND NOT APPLE AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
        set(RTNEURAL_USE_AVX OFF CACHE BOOL "" FORCE)
    else()
        set(RTNEURAL_USE_AVX ON CACHE BOOL "" FORCE)
    endif()
endif()
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_BENCH OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    RTNeural
    GIT_REPOSITORY https://github.com/jatinchowdhury18/RTNeural.git
    GIT_TAG        c74c295cf3701df121fe940e6d5071248fe2bb92
    GIT_SUBMODULES "modules/xsimd"
)

if(PLUGIT_ENABLE_ARA2)
    FetchContent_Declare(
        ARA_SDK
        GIT_REPOSITORY https://github.com/Celemony/ARA_SDK.git
        GIT_TAG        releases/2.3.0
        GIT_SHALLOW    TRUE
    )
endif()

FetchContent_MakeAvailable(JUCE nlohmann_json JoltPhysics quickjs signalsmith_linear)
FetchContent_MakeAvailable(clap_juce_extensions signalsmith_stretch RTNeural)

set(PLUGIT_HAS_ARA2 0)
if(PLUGIT_ENABLE_ARA2)
    FetchContent_MakeAvailable(ARA_SDK)
    if(EXISTS "${ara_sdk_SOURCE_DIR}/ARA_API/ARAInterface.h")
        if(NOT TARGET juce_ara_sdk)
            juce_set_ara_sdk_path("${ara_sdk_SOURCE_DIR}")
        endif()
        set(PLUGIT_HAS_ARA2 1)
        message(STATUS "Plugit: Celemony ARA_SDK detected (${ara_sdk_SOURCE_DIR}); ARA2 support enabled")
    else()
        message(WARNING "Plugit: PLUGIT_ENABLE_ARA2=ON but ARAInterface.h not found in ${ara_sdk_SOURCE_DIR}")
    endif()
endif()

set(PLUGIT_HAS_WEBVIEW2 0)
if(WIN32 AND PLUGIT_ENABLE_WEBVIEW2)
    if(EXISTS "${juce_SOURCE_DIR}/extras/Build/CMake/FindWebView2.cmake")
        list(APPEND CMAKE_MODULE_PATH "${juce_SOURCE_DIR}/extras/Build/CMake")
        find_package(WebView2 QUIET)
        if(WebView2_FOUND AND TARGET juce::juce_webview2)
            set(PLUGIT_HAS_WEBVIEW2 1)
            message(STATUS "Plugit: WebView2 SDK detected (${WebView2_INCLUDE_DIRS}); opt-in WebView2 UI enabled")
        endif()
    endif()
endif()

set(PLUGIT_HAS_LOCAL_LLM 0)
set(PLUGIT_LLM_GPU_BACKEND "CPU")
if(PLUGIT_ENABLE_LOCAL_LLM AND (PLUGIT_BUILD_STUDIO OR PLUGIT_BUILD_TESTS))
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_COMMON OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_SERVER OFF CACHE BOOL "" FORCE)
    set(LLAMA_CURL OFF CACHE BOOL "" FORCE)
    set(GGML_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GGML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
    set(GGML_NATIVE OFF CACHE BOOL "" FORCE)

    if(PLUGIT_LLM_GPU_AUTO)
        find_package(Vulkan QUIET)
        find_program(PLUGIT_GLSLC_EXE glslc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
        if(Vulkan_FOUND AND PLUGIT_GLSLC_EXE)
            set(GGML_VULKAN ON CACHE BOOL "" FORCE)
            set(PLUGIT_LLM_GPU_BACKEND "Vulkan")
            message(STATUS "Plugit Local LLM: Vulkan SDK + glslc detected; enabling universal NVIDIA/AMD/Intel GPU acceleration")
        else()
            find_package(CUDAToolkit QUIET)
            if(CUDAToolkit_FOUND)
                set(GGML_CUDA ON CACHE BOOL "" FORCE)
                set(PLUGIT_LLM_GPU_BACKEND "CUDA")
                message(STATUS "Plugit Local LLM: CUDA Toolkit detected; enabling NVIDIA GPU acceleration")
            else()
                message(STATUS "Plugit Local LLM: CPU-optimized mode (install Vulkan SDK or CUDA Toolkit to enable GPU offload)")
            endif()
        endif()
    endif()

    FetchContent_Declare(
        llama
        GIT_REPOSITORY https://github.com/ggml-org/llama.cpp.git
        GIT_TAG        v1.1.1
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(llama)
    if(TARGET llama)
        # llama.cpp v1.1.1 uses C++17 u8"..." -> const char* string literals (deleted in C++20 MSVC)
        set_target_properties(llama PROPERTIES CXX_STANDARD 17)
        if(TARGET ggml)
            set_target_properties(ggml PROPERTIES CXX_STANDARD 17)
        endif()
        set(PLUGIT_HAS_LOCAL_LLM 1)
        message(STATUS "Plugit: Offline GGUF runtime enabled (llama.cpp v1.1.1, backend=${PLUGIT_LLM_GPU_BACKEND})")
    endif()
endif()

set(PLUGIT_HAS_ONNX 0 CACHE INTERNAL "Whether ONNX Runtime is enabled and found")
set(PLUGIT_ONNX_DLL_PATH "" CACHE INTERNAL "Path to onnxruntime.dll")
if(WIN32 AND PLUGIT_ENABLE_ONNX)
    FetchContent_Declare(
        onnxruntime
        URL https://github.com/microsoft/onnxruntime/releases/download/v1.20.1/onnxruntime-win-x64-1.20.1.zip
        URL_HASH SHA256=78D447051E48BD2E1E778BBA378BEC4ECE11191C9E538CF7B2C4A4565E8F5581
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(onnxruntime)
    if(EXISTS "${onnxruntime_SOURCE_DIR}/lib/onnxruntime.lib"
       AND EXISTS "${onnxruntime_SOURCE_DIR}/lib/onnxruntime.dll"
       AND EXISTS "${onnxruntime_SOURCE_DIR}/include/onnxruntime_cxx_api.h")
        if(NOT TARGET plugit_onnxruntime)
            add_library(plugit_onnxruntime SHARED IMPORTED GLOBAL)
            set_target_properties(plugit_onnxruntime PROPERTIES
                IMPORTED_IMPLIB "${onnxruntime_SOURCE_DIR}/lib/onnxruntime.lib"
                IMPORTED_LOCATION "${onnxruntime_SOURCE_DIR}/lib/onnxruntime.dll"
                INTERFACE_INCLUDE_DIRECTORIES "${onnxruntime_SOURCE_DIR}/include"
                INTERFACE_LINK_OPTIONS "/DELAYLOAD:onnxruntime.dll"
                INTERFACE_LINK_LIBRARIES "delayimp"
            )
        endif()
        set(PLUGIT_HAS_ONNX 1 CACHE INTERNAL "Whether ONNX Runtime is enabled and found")
        set(PLUGIT_ONNX_DLL_PATH "${onnxruntime_SOURCE_DIR}/lib/onnxruntime.dll" CACHE INTERNAL "Path to onnxruntime.dll")
        message(STATUS "Plugit: ONNX Runtime v1.20.1 enabled (${onnxruntime_SOURCE_DIR}, delay-loaded)")
    else()
        message(WARNING "Plugit: PLUGIT_ENABLE_ONNX=ON but expected files not found in ${onnxruntime_SOURCE_DIR}")
    endif()
endif()

set(PLUGIT_DIRECTML_DLL_PATH "" CACHE INTERNAL "Optional path to DirectML.dll")
function(plugit_copy_onnxruntime tgt)
    if(PLUGIT_HAS_ONNX AND TARGET ${tgt} AND NOT "${PLUGIT_ONNX_DLL_PATH}" STREQUAL "")
        add_custom_command(TARGET ${tgt} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${PLUGIT_ONNX_DLL_PATH}"
                "$<TARGET_FILE_DIR:${tgt}>/onnxruntime.dll"
            COMMENT "Copying onnxruntime.dll beside ${tgt}"
        )
        if(NOT "${PLUGIT_DIRECTML_DLL_PATH}" STREQUAL "" AND EXISTS "${PLUGIT_DIRECTML_DLL_PATH}")
            add_custom_command(TARGET ${tgt} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${PLUGIT_DIRECTML_DLL_PATH}"
                    "$<TARGET_FILE_DIR:${tgt}>/DirectML.dll"
                COMMENT "Copying DirectML.dll beside ${tgt}"
            )
        endif()
    endif()
endfunction()

# ------------------------------------------------------------------------------
# 6-Layer Strict DAG Libraries (Lower layers NEVER depend on higher layers)
# ------------------------------------------------------------------------------
add_subdirectory(src/core)
add_subdirectory(src/nodes)
add_subdirectory(src/model)
add_subdirectory(src/runtime)
if(PLUGIT_BUILD_STUDIO OR PLUGIT_BUILD_TESTS)
    add_subdirectory(src/export)
    add_subdirectory(src/editor)
endif()

# ------------------------------------------------------------------------------
# PlugitStudio Target (Standalone Desktop App Only — ADR-005)
# User creations export to Standalone / VST3 / CLAP / AU via plugit_export.
# ------------------------------------------------------------------------------
if(PLUGIT_BUILD_STUDIO)
    set(PLUGIT_FORMATS Standalone)

    juce_add_plugin(PlugitStudio
        COMPANY_NAME               "Plugit"
        BUNDLE_ID                  "com.plugit.studio"
        PLUGIN_NAME                "Plugit"
        PRODUCT_NAME               "PlugitStudio"
        PLUGIN_MANUFACTURER_CODE   Plgt
        PLUGIN_CODE                PlgS
        IS_SYNTH                   TRUE
        NEEDS_MIDI_INPUT           TRUE
        NEEDS_MIDI_OUTPUT          TRUE
        IS_MIDI_EFFECT             FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD    FALSE
        ICON_BIG                   "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/plugit_app_icon_256.png"
        ICON_SMALL                 "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/plugit_app_icon_64.png"
        FORMATS                    ${PLUGIT_FORMATS}
    )

    target_sources(PlugitStudio
        PRIVATE
            src/app/PluginEntry.cpp
    )

    if(TARGET PlugitStudio_Standalone)
        target_sources(PlugitStudio_Standalone
            PRIVATE
                src/app/StandaloneBridge.cpp
        )
        target_compile_definitions(PlugitStudio_Standalone
            PRIVATE
                JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1
        )
    endif()

    add_subdirectory(src/host_worker)

    if(TARGET PlugitStudio_Standalone AND TARGET PlugitHostWorker)
        add_dependencies(PlugitStudio_Standalone PlugitHostWorker)
        add_custom_command(TARGET PlugitStudio_Standalone POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:PlugitHostWorker>
                $<TARGET_FILE_DIR:PlugitStudio_Standalone>/PlugitHostWorker${CMAKE_EXECUTABLE_SUFFIX}
            COMMENT "Copying PlugitHostWorker beside PlugitStudio executable"
        )
    endif()
    plugit_copy_onnxruntime(PlugitStudio_Standalone)

    target_compile_definitions(PlugitStudio
        PRIVATE
            JUCE_USE_CURL=0
            JUCE_VST3_CAN_REPLACE_VST2=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
    )

    target_link_libraries(PlugitStudio
        PRIVATE
            plugit_editor
            plugit_export
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags
    )

    add_subdirectory(src/cli)
    add_subdirectory(tools/plugit_mcp)
endif()

# ------------------------------------------------------------------------------
# Headless Catch2 Unit Tests
# ------------------------------------------------------------------------------
if(PLUGIT_BUILD_TESTS)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        v3.16.1
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(Catch2)

    enable_testing()
    add_subdirectory(tests)
endif()
