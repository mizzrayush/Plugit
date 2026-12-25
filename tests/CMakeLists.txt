add_subdirectory(crash_dummy)

set(DATIT_EQUIV_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(DATIT_EQUIV_DSP_HDR "${DATIT_EQUIV_GEN_DIR}/DatitEquivDspNode.h")
set(DATIT_EQUIV_SPEC_HDR "${DATIT_EQUIV_GEN_DIR}/DatitEquivSpectralNode.h")

add_custom_command(
    OUTPUT "${DATIT_EQUIV_DSP_HDR}"
    COMMAND $<TARGET_FILE:plugit-cli> transpile
        --in "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/datit_v2_equiv_dsp.datit"
        --out "${DATIT_EQUIV_DSP_HDR}"
        --class DatitEquivDspNode
        --ns plugit::generated
        --type-id datit.tx.equiv_dsp
    DEPENDS plugit-cli "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/datit_v2_equiv_dsp.datit"
    COMMENT "Build-time transpiling datit_v2_equiv_dsp.datit -> DatitEquivDspNode.h"
    VERBATIM
)

add_custom_command(
    OUTPUT "${DATIT_EQUIV_SPEC_HDR}"
    COMMAND $<TARGET_FILE:plugit-cli> transpile
        --in "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/datit_v2_equiv_spectral.datit"
        --out "${DATIT_EQUIV_SPEC_HDR}"
        --class DatitEquivSpectralNode
        --ns plugit::generated
        --type-id datit.tx.equiv_spectral
    DEPENDS plugit-cli "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/datit_v2_equiv_spectral.datit"
    COMMENT "Build-time transpiling datit_v2_equiv_spectral.datit -> DatitEquivSpectralNode.h"
    VERBATIM
)

add_executable(plugit_tests
    test_smoke.cpp
    test_graph_compiler.cpp
    test_core_nodes.cpp
    test_patch_document.cpp
    test_polyphony.cpp
    test_export_codegen.cpp
    test_datit_frontend.cpp
    test_datit_vm.cpp
    test_datit_v2.cpp
    test_datit_v2_equivalence.cpp
    test_datit_sync_and_transpiler.cpp
    test_datit_optimizer_and_library.cpp
    test_phase4d_dsp.cpp
    test_phase5a_workspace.cpp
    test_phase5b_ui_and_assets.cpp
    test_phase5_parity_ux.cpp
    test_phase5_parity_remediation.cpp
    test_phase5d_scene2d.cpp
    test_phase5d_scene3d_pbr.cpp
    test_phase6a_ipc_and_catalog.cpp
    test_phase6b_containers_and_buses.cpp
    test_phase6b_560_nodes_matrix.cpp
    test_phase6b_dsp_flagships.cpp
    test_phase6b_factory_and_export.cpp
    test_phase6b_edge_cases_and_cli.cpp
    test_phase6b_graph_doctor_and_presets3.cpp
    test_phase6b_dsp_stress_matrix.cpp
    test_phase6b_diff_spectral_presets.cpp
    test_phase6c_lab_engine.cpp
    test_phase6c_style_validator_assist.cpp
    test_phase6c_surgical_and_scene.cpp
    test_phase6c_validator_and_datit.cpp
    test_phase6c_mcp_server.cpp
    test_phase6c_rectification_verify.cpp
    test_phase6d_modules_and_packs.cpp
    test_phase6d_deep_rig_and_help_smoke.cpp
    test_phase6e_stress_and_ci_gates.cpp
    test_commercial_wave1_core_and_nodes.cpp
    test_commercial_wave2_datit_lab_assist_mcp.cpp
    test_phase7_scope.cpp
    test_phase7_factory_presets.cpp
    test_phase7_factory_bank_b2.cpp
    test_phase7_recorder.cpp
    test_phase7_mpe_ump.cpp
    test_ara2_core_and_dsp.cpp
    test_ara2_harmony_midi_history.cpp
    test_onnx_runtime_node.cpp
    test_ai_generation_policy.cpp
    test_commercial_wave5_anchors_poly_atmos_dml.cpp
    test_commercial_wave6_eq_zdf.cpp
    test_lab_endless_expansion.cpp
    test_v100_hardening_core_nodes.cpp
    "${DATIT_EQUIV_DSP_HDR}"
    "${DATIT_EQUIV_SPEC_HDR}"
)

target_include_directories(plugit_tests
    PRIVATE
        "${DATIT_EQUIV_GEN_DIR}"
)

target_compile_definitions(plugit_tests
    PRIVATE
        PLUGIT_TEST_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
        PLUGIT_REPO_ROOT="${CMAKE_SOURCE_DIR}"
)

target_link_libraries(plugit_tests
    PRIVATE
        plugit_core
        plugit_nodes
        plugit_model
        plugit_export
        plugit_mcp_core
        Catch2::Catch2WithMain
)
plugit_copy_onnxruntime(plugit_tests)

include(Catch)
# ADR-013 / 7.8: Phase 7 suites carry the [phase7] Catch2 tag and the matching
# ctest label, so `ctest -L phase7` runs only the Phase 7 gates.
catch_discover_tests(plugit_tests TEST_SPEC "~[phase7]")
catch_discover_tests(plugit_tests TEST_SPEC "[phase7]" PROPERTIES LABELS "phase7")

add_executable(plugit_runtime_tests
    test_exported_processor.cpp
    test_phase5a_runtime_probe.cpp
    test_phase5c_shaders_and_skins.cpp
    test_phase5_layout_runtime.cpp
    test_phase5d_pbr_runtime.cpp
    test_phase5d_jolt_spatial.cpp
    test_phase5d_live_scene.cpp
    test_phase5d_opengl_pbr.cpp
    test_scene3d_modular_controls_and_cables.cpp
    test_phase5d_quickjs_game.cpp
    test_phase5d_studio_editors.cpp
    test_hardening_wave1_audio_theme.cpp
    test_hardening_wave2_widgets_rack.cpp
    test_hardening_wave3_subgraphs_inspector.cpp
    test_hardening_wave4_gpu_pbr.cpp
    test_hardening_wave5_scene_nodes.cpp
    test_hardening_wave6_script_studios.cpp
    test_hardening_wave7_pre6a_closure.cpp
    test_runtime_ui_polish.cpp
    test_phase6a_sandbox_host.cpp
    test_phase6b_ui_rack_tutorials.cpp
    test_phase6b_bus_and_search.cpp
    test_phase6b_serialization_and_undo.cpp
    test_phase6b_runtime_audio_stress.cpp
    test_phase6c_ui_and_layout.cpp
    test_phase6c_ui_modals_and_deep.cpp
    test_phase6c_runtime_verify.cpp
    test_phase6d_ui_hidpi_a11y.cpp
    test_phase6d_commercial_ui_matrix.cpp
    test_pre6e_hardening.cpp
    test_pre6e_5caveats.cpp
    test_phase6e_showcases_and_export.cpp
    test_commercial_wave2_editor.cpp
    test_commercial_wave3_scene_3d_game_rack.cpp
    test_commercial_wave4_ux_showcases_docs.cpp
    test_boutique_ui_look_and_canvas.cpp
    test_scene_widget_style_inspector.cpp
    test_phase7_preferences.cpp
    test_phase7_exported_presets.cpp
    test_phase7_hardening_c2.cpp
    test_phase7_audio_player.cpp
    test_phase7_file_nodes.cpp
    test_phase7_render_cli.cpp
    test_phase7_ops_licensing.cpp
    test_phase7_licensing_stub.cpp
    test_phase7_exported_ux_parity.cpp
    test_phase7_multi_out.cpp
    test_phase7_oversampling_linphase.cpp
    test_phase7_stretch_pitch.cpp
    test_phase7_neural_amp.cpp
    test_phase7_multisampler.cpp
    test_phase7_clap_polymod.cpp
    test_phase7_cpp_node_sdk.cpp
    test_phase7_installer_packaging.cpp
    test_phase7_hardening.cpp
    test_phase7_mnodes_ui.cpp
    test_phase7_webview_ui.cpp
    test_ara2_model_export_and_ui.cpp
    test_cross_platform_export_and_wsl.cpp
    test_local_gguf_assist.cpp
    test_onnx_runtime_ui.cpp
    test_commercial_wave6_runtime_ui.cpp
    test_lab_endless_ui.cpp
    test_tabs_wave1_patch_nodes_inspector.cpp
    test_tabs_wave2_datit_modules_files.cpp
    test_tabs_wave3_scene_perform_assist_export.cpp
    test_ui_zero_overlap_audit.cpp
    test_v100_hardening_runtime_editor_export.cpp
    ${CMAKE_SOURCE_DIR}/sdk/examples/CustomSaturatorNode.cpp
    ${CMAKE_SOURCE_DIR}/sdk/examples/CustomSaturatorUi.cpp
    ${CMAKE_SOURCE_DIR}/sdk/examples/CustomFilterNode.cpp
)

target_include_directories(plugit_runtime_tests
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src/editor/include
)

set_source_files_properties(test_phase7_licensing_stub.cpp
    PROPERTIES COMPILE_DEFINITIONS "PLUGIT_CUSTOM_LICENSING=1"
)

target_compile_definitions(plugit_runtime_tests
    PRIVATE
        JUCE_STANDALONE_APPLICATION=0
        JUCE_USE_CURL=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        PLUGIT_FONTS_DIR="${CMAKE_SOURCE_DIR}/assets/fonts"
        PLUGIT_REPO_ROOT="${CMAKE_SOURCE_DIR}"
)

target_link_libraries(plugit_runtime_tests
    PRIVATE
        plugit_editor
        plugit_runtime
        plugit_export
        plugit_mcp_core
        Catch2::Catch2WithMain
        juce::juce_recommended_config_flags
)
plugit_copy_onnxruntime(plugit_runtime_tests)

if(TARGET plugit-cli)
    target_compile_definitions(plugit_runtime_tests
        PRIVATE
            PLUGIT_CLI_EXE_PATH="$<TARGET_FILE:plugit-cli>"
    )
endif()

if(TARGET PlugitHostWorker AND TARGET PlugitCrashDummy_VST3)
    add_dependencies(plugit_runtime_tests PlugitHostWorker PlugitCrashDummy_VST3)
    target_compile_definitions(plugit_runtime_tests
        PRIVATE
            PLUGIT_HOST_WORKER_EXE_PATH="$<TARGET_FILE:PlugitHostWorker>"
            PLUGIT_CRASH_DUMMY_VST3_PATH="$<TARGET_FILE:PlugitCrashDummy_VST3>"
    )
endif()

catch_discover_tests(plugit_runtime_tests TEST_SPEC "~[phase7]")
catch_discover_tests(plugit_runtime_tests TEST_SPEC "[phase7]" PROPERTIES LABELS "phase7")
