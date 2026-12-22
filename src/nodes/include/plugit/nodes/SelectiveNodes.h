#pragma once
#include "plugit/nodes/NodeRegistry.h"
#include <string>
#include <string_view>

namespace plugit::nodes {

// Selective per-node registration symbols (used by UsedNodesRegister.cpp in Direct Export).
// Naming rule: typeId with '.' replaced by '_'.

// IoNodes (5)
void register_core_audio_in(NodeRegistry&);
void register_core_audio_out(NodeRegistry&);
void register_core_surround_in(NodeRegistry&);
void register_core_surround_out(NodeRegistry&);
void register_core_midi_in(NodeRegistry&);
void register_core_midi_out(NodeRegistry&);
void register_core_transport(NodeRegistry&);

// SubgraphIoNodes (8)
void register_sub_in_audio(NodeRegistry&);
void register_sub_out_audio(NodeRegistry&);
void register_sub_in_cv(NodeRegistry&);
void register_sub_out_cv(NodeRegistry&);
void register_sub_in_midi(NodeRegistry&);
void register_sub_out_midi(NodeRegistry&);
void register_sub_in_data(NodeRegistry&);
void register_sub_out_data(NodeRegistry&);

// OscillatorNodes (5)
void register_osc_basic(NodeRegistry&);
void register_osc_wavetable(NodeRegistry&);
void register_osc_noise(NodeRegistry&);
void register_osc_sub(NodeRegistry&);
void register_gen_impulse(NodeRegistry&);

// OscillatorNodes2 (6)
void register_osc_fm2(NodeRegistry&);
void register_osc_supersaw(NodeRegistry&);
void register_osc_chord(NodeRegistry&);
void register_osc_pwm_dual(NodeRegistry&);
void register_osc_karplus(NodeRegistry&);
void register_osc_phase_dist(NodeRegistry&);

// FilterNodes (4)
void register_flt_svf(NodeRegistry&);
void register_flt_ladder(NodeRegistry&);
void register_flt_biquad(NodeRegistry&);
void register_flt_comb(NodeRegistry&);

// FilterNodes2 (6)
void register_flt_tilt(NodeRegistry&);
void register_flt_dc_block(NodeRegistry&);
void register_flt_vowel(NodeRegistry&);
void register_flt_one_pole(NodeRegistry&);
void register_flt_notch_bank(NodeRegistry&);
void register_flt_stereo_width(NodeRegistry&);

// ModulationNodes (5)
void register_mod_adsr(NodeRegistry&);
void register_mod_ar(NodeRegistry&);
void register_mod_lfo(NodeRegistry&);
void register_mod_slew(NodeRegistry&);
void register_mod_env_follower(NodeRegistry&);

// ModulationNodes2 (7)
void register_mod_dahdsr(NodeRegistry&);
void register_mod_mse(NodeRegistry&);
void register_mod_step_seq(NodeRegistry&);
void register_mod_sample_hold(NodeRegistry&);
void register_mod_chaos(NodeRegistry&);
void register_mod_random_walk(NodeRegistry&);
void register_mod_velocity_curve(NodeRegistry&);

// UtilityMathNodes (8)
void register_util_gain(NodeRegistry&);
void register_util_mixer4(NodeRegistry&);
void register_util_xfade(NodeRegistry&);
void register_math_arith(NodeRegistry&);
void register_math_scale_offset(NodeRegistry&);
void register_math_quantize_pitch(NodeRegistry&);
void register_util_unit_delay(NodeRegistry&);
void register_util_scope_tap(NodeRegistry&);

// UtilityMathNodes2 (10)
void register_math_trig(NodeRegistry&);
void register_math_compare(NodeRegistry&);
void register_math_clamp_wrap(NodeRegistry&);
void register_math_rectify(NodeRegistry&);
void register_math_attenuverter(NodeRegistry&);
void register_util_pan(NodeRegistry&);
void register_util_stereo_balance(NodeRegistry&);
void register_util_switch2(NodeRegistry&);
void register_util_mute_solo(NodeRegistry&);
void register_util_meter_rms(NodeRegistry&);

// EffectNodes (5)
void register_fx_delay(NodeRegistry&);
void register_fx_reverb(NodeRegistry&);
void register_fx_chorus(NodeRegistry&);
void register_fx_saturator(NodeRegistry&);
void register_fx_compressor(NodeRegistry&);

// EffectNodes2 (8)
void register_fx_bitcrusher(NodeRegistry&);
void register_fx_phaser(NodeRegistry&);
void register_fx_flanger(NodeRegistry&);
void register_fx_tremolo(NodeRegistry&);
void register_fx_ring_mod(NodeRegistry&);
void register_fx_limiter(NodeRegistry&);
void register_fx_gate(NodeRegistry&);
void register_fx_stereo_enhancer(NodeRegistry&);

// MidiDataNodes (4)
void register_midi_note_to_cv(NodeRegistry&);
void register_midi_transpose(NodeRegistry&);
void register_midi_arp(NodeRegistry&);
void register_data_metro(NodeRegistry&);

// MidiDataNodes2 (8)
void register_midi_chord(NodeRegistry&);
void register_midi_scale_filter(NodeRegistry&);
void register_midi_velocity_scale(NodeRegistry&);
void register_midi_note_filter(NodeRegistry&);
void register_midi_cc_to_cv(NodeRegistry&);
void register_data_euclidean(NodeRegistry&);
void register_data_divider(NodeRegistry&);
void register_data_counter(NodeRegistry&);

// PolyNodes (15)
void register_core_poly_container(NodeRegistry&);
void register_core_macro_group(NodeRegistry&);
void register_poly_midi_in(NodeRegistry&);
void register_poly_audio_in(NodeRegistry&);
void register_poly_cv_in(NodeRegistry&);
void register_poly_audio_out(NodeRegistry&);
void register_poly_voice_info(NodeRegistry&);
void register_midi_mpe_split(NodeRegistry&);
void register_midi_pitch_bend(NodeRegistry&);
void register_midi_aftertouch(NodeRegistry&);
void register_midi_note_counter(NodeRegistry&);
void register_fx_ping_pong_delay(NodeRegistry&);
void register_fx_comb_chorus(NodeRegistry&);
void register_mod_poly_lfo(NodeRegistry&);
void register_util_stereo_split_merge(NodeRegistry&);

// DatitNodes (1)
void register_datit_vm(NodeRegistry&);

// Phase 4D Advanced DSP Nodes (14)
void register_fx_spectral_freeze(NodeRegistry&);
void register_fx_spectral_filter(NodeRegistry&);
void register_fx_spectral_morph(NodeRegistry&);
void register_fx_vocoder(NodeRegistry&);
void register_fx_ott_multiband(NodeRegistry&);
void register_fx_granular_clouds(NodeRegistry&);
void register_osc_granular(NodeRegistry&);
void register_osc_wavetable_user(NodeRegistry&);
void register_gen_sampler(NodeRegistry&);
void register_math_scala_quantize(NodeRegistry&);
void register_midi_scala_tune(NodeRegistry&);
void register_fx_beat_repeat(NodeRegistry&);
void register_fx_pitch_shifter(NodeRegistry&);
void register_fx_shimmer_reverb(NodeRegistry&);

// Phase 4D Primitive Math / CV / Logic / Data Nodes (38)
void register_math_add(NodeRegistry&);
void register_math_sub(NodeRegistry&);
void register_math_mul(NodeRegistry&);
void register_math_div(NodeRegistry&);
void register_math_min(NodeRegistry&);
void register_math_max(NodeRegistry&);
void register_math_abs(NodeRegistry&);
void register_math_neg(NodeRegistry&);
void register_math_sin(NodeRegistry&);
void register_math_cos(NodeRegistry&);
void register_math_tanh(NodeRegistry&);
void register_math_pow(NodeRegistry&);
void register_math_sqrt(NodeRegistry&);
void register_math_log2(NodeRegistry&);
void register_math_mtof(NodeRegistry&);
void register_math_ftom(NodeRegistry&);
void register_math_dbtoa(NodeRegistry&);
void register_cv_clamp(NodeRegistry&);
void register_cv_wrap(NodeRegistry&);
void register_cv_fold(NodeRegistry&);
void register_cv_deadzone(NodeRegistry&);
void register_cv_bipolar_to_unipolar(NodeRegistry&);
void register_cv_unipolar_to_bipolar(NodeRegistry&);
void register_cv_to_audio(NodeRegistry&);
void register_audio_to_cv(NodeRegistry&);
void register_cv_smooth(NodeRegistry&);
void register_logic_and(NodeRegistry&);
void register_logic_or(NodeRegistry&);
void register_logic_xor(NodeRegistry&);
void register_logic_nand(NodeRegistry&);
void register_logic_not(NodeRegistry&);
void register_data_gate(NodeRegistry&);
void register_data_latch(NodeRegistry&);
void register_data_trigger_on_change(NodeRegistry&);
void register_data_select4(NodeRegistry&);
void register_data_smooth(NodeRegistry&);
void register_data_random_range(NodeRegistry&);
void register_data_bang_delay(NodeRegistry&);

// Phase 4D Built-in Datit Library Modules (80)
void register_datit_diode_ladder(NodeRegistry&);
void register_datit_sallen_key_lpf(NodeRegistry&);
void register_datit_korg35_hpf(NodeRegistry&);
void register_datit_allpass_disp(NodeRegistry&);
void register_datit_dc_blocker(NodeRegistry&);
void register_datit_tilt_eq(NodeRegistry&);
void register_datit_resonant_notch(NodeRegistry&);
void register_datit_vowel_formant(NodeRegistry&);
void register_datit_comb_fb(NodeRegistry&);
void register_datit_comb_ff(NodeRegistry&);
void register_datit_sub_bass_shelf(NodeRegistry&);
void register_datit_air_exciter(NodeRegistry&);
void register_datit_karplus_pluck(NodeRegistry&);
void register_datit_pm_bell(NodeRegistry&);
void register_datit_phase_mod_bass(NodeRegistry&);
void register_datit_wavefolder_osc(NodeRegistry&);
void register_datit_supersaw_core(NodeRegistry&);
void register_datit_hard_sync_lead(NodeRegistry&);
void register_datit_ring_drone(NodeRegistry&);
void register_datit_sub_harmonics(NodeRegistry&);
void register_datit_chaotic_attractor(NodeRegistry&);
void register_datit_logistic_noise(NodeRegistry&);
void register_datit_crackle_gen(NodeRegistry&);
void register_datit_kick_resonator(NodeRegistry&);
void register_datit_snare_fizz(NodeRegistry&);
void register_datit_metallic_fm(NodeRegistry&);
void register_datit_tube_triode(NodeRegistry&);
void register_datit_tape_saturation(NodeRegistry&);
void register_datit_asym_diode(NodeRegistry&);
void register_datit_west_coast_fold(NodeRegistry&);
void register_datit_chebyshev_3(NodeRegistry&);
void register_datit_chebyshev_5(NodeRegistry&);
void register_datit_sine_shaper(NodeRegistry&);
void register_datit_bit_quantize(NodeRegistry&);
void register_datit_slew_limiter_fx(NodeRegistry&);
void register_datit_rectifier_full(NodeRegistry&);
void register_datit_rectifier_half(NodeRegistry&);
void register_datit_fuzz_octave(NodeRegistry&);
void register_datit_hard_clip_aa(NodeRegistry&);
void register_datit_crossover_clip(NodeRegistry&);
void register_datit_ping_pong_echo(NodeRegistry&);
void register_datit_tape_wobble_dly(NodeRegistry&);
void register_datit_diffusion_tank(NodeRegistry&);
void register_datit_binaural_haas(NodeRegistry&);
void register_datit_micro_chorus(NodeRegistry&);
void register_datit_barberpole_phaser(NodeRegistry&);
void register_datit_auto_pan(NodeRegistry&);
void register_datit_tremolo_bias(NodeRegistry&);
void register_datit_vibrato_wow(NodeRegistry&);
void register_datit_comb_flanger(NodeRegistry&);
void register_datit_slapback_dly(NodeRegistry&);
void register_datit_stereo_widener(NodeRegistry&);
void register_datit_mid_side_encode(NodeRegistry&);
void register_datit_mid_side_decode(NodeRegistry&);
void register_datit_soft_compressor(NodeRegistry&);
void register_datit_upward_expander(NodeRegistry&);
void register_datit_brickwall_clip(NodeRegistry&);
void register_datit_transient_boost(NodeRegistry&);
void register_datit_de_esser_hp(NodeRegistry&);
void register_datit_env_follow_fast(NodeRegistry&);
void register_datit_rms_detector(NodeRegistry&);
void register_datit_peak_hold(NodeRegistry&);
void register_datit_auto_gain(NodeRegistry&);
void register_datit_sub_mono_maker(NodeRegistry&);
void register_datit_lofi_vinyl(NodeRegistry&);
void register_datit_amp_cab_sim(NodeRegistry&);
void register_datit_lfo_sine_skew(NodeRegistry&);
void register_datit_lfo_drift(NodeRegistry&);
void register_datit_decay_trig_env(NodeRegistry&);
void register_datit_quad_curve(NodeRegistry&);
void register_datit_step_quantizer(NodeRegistry&);
void register_datit_cv_inertia(NodeRegistry&);
void register_datit_polar_invert(NodeRegistry&);
void register_datit_soft_rectify(NodeRegistry&);
void register_datit_db_attenuator(NodeRegistry&);
void register_datit_z1_diff(NodeRegistry&);
void register_datit_z1_integrator(NodeRegistry&);
void register_datit_sr_divider(NodeRegistry&);
void register_datit_ring_mod_fx(NodeRegistry&);
void register_datit_random_walk_lfo(NodeRegistry&);

// Phase 5B UI Widget, MSE & Appearance Nodes (10)
void register_ui_widget_knob(NodeRegistry&);
void register_ui_widget_slider(NodeRegistry&);
void register_ui_widget_toggle(NodeRegistry&);
void register_ui_widget_button(NodeRegistry&);
void register_ui_widget_text(NodeRegistry&);
void register_ui_widget_mse(NodeRegistry&);
void register_ui_colour(NodeRegistry&);
void register_ui_appearance_changer(NodeRegistry&);
void register_ui_box_shadow(NodeRegistry&);
void register_ui_shape(NodeRegistry&);

// Phase 5 Parity Hardening Nodes (14)
void register_core_sidechain_in(NodeRegistry&);
void register_ui_jack_in(NodeRegistry&);
void register_ui_jack_out(NodeRegistry&);
void register_ui_widget_range_slider(NodeRegistry&);
void register_ui_widget_xy_pad(NodeRegistry&);
void register_ui_widget_radio_group(NodeRegistry&);
void register_ui_widget_combobox(NodeRegistry&);
void register_ui_widget_text_input(NodeRegistry&);
void register_ui_widget_states(NodeRegistry&);
void register_ui_widget_state_morpher(NodeRegistry&);
void register_ui_widget_loop_ring(NodeRegistry&);
void register_ui_widget_preset_manager(NodeRegistry&);
void register_ui_widget_midi_drag_export(NodeRegistry&);
void register_midi_learn(NodeRegistry&);
void register_conv_cv_to_data(NodeRegistry&);
void register_conv_cv_to_event(NodeRegistry&);
void register_conv_data_to_cv(NodeRegistry&);

// Phase 5D Wave 1: Node-Based Scene 2D, Zones, Script, Headless Controls & Typed Buses (26)
void register_scene_root(NodeRegistry&);
void register_scene_shader_code(NodeRegistry&);
void register_scene_zone(NodeRegistry&);
void register_scene_script(NodeRegistry&);
void register_scene_group(NodeRegistry&);
void register_scene_rect(NodeRegistry&);
void register_scene_circle(NodeRegistry&);
void register_scene_line(NodeRegistry&);
void register_scene_arc(NodeRegistry&);
void register_scene_polygon(NodeRegistry&);
void register_scene_object(NodeRegistry&);
void register_scene_path(NodeRegistry&);
void register_scene_text(NodeRegistry&);
void register_scene_wave(NodeRegistry&);
void register_scene_image(NodeRegistry&);
void register_scene_knob(NodeRegistry&);
void register_scene_slider(NodeRegistry&);
void register_scene_button(NodeRegistry&);
void register_scene_toggle(NodeRegistry&);
void register_scene_menu(NodeRegistry&);
void register_scene_game_menu(NodeRegistry&);
void register_scene_xy_pad(NodeRegistry&);
void register_scene_send(NodeRegistry&);
void register_scene_receive(NodeRegistry&);
void register_scene_sub_send(NodeRegistry&);
void register_scene_sub_receive(NodeRegistry&);

// Phase 5D Wave 2: Scene 3D PBR & Composable Surface Nodes (24)
void register_scene3d_view(NodeRegistry&);
void register_scene3d_camera(NodeRegistry&);
void register_scene3d_shape(NodeRegistry&);
void register_scene3d_model(NodeRegistry&);
void register_scene3d_material(NodeRegistry&);
void register_scene3d_material_mix(NodeRegistry&);
void register_scene3d_light(NodeRegistry&);
void register_scene3d_sky(NodeRegistry&);
void register_scene3d_fog(NodeRegistry&);
void register_scene3d_env_map(NodeRegistry&);
void register_scene3d_group(NodeRegistry&);
void register_scene3d_clones(NodeRegistry&);
void register_scene3d_join(NodeRegistry&);
void register_scene3d_subdivide(NodeRegistry&);
void register_scene3d_displace(NodeRegistry&);
void register_scene3d_particles(NodeRegistry&);
void register_scene3d_control(NodeRegistry&);
void register_scene3d_jack(NodeRegistry&);
void register_scene3d_cable(NodeRegistry&);
void register_surface_value(NodeRegistry&);
void register_surface_coords(NodeRegistry&);
void register_surface_mapping(NodeRegistry&);
void register_surface_texture(NodeRegistry&);
void register_surface_fresnel(NodeRegistry&);
void register_surface_noise(NodeRegistry&);
void register_surface_math(NodeRegistry&);
void register_surface_mix(NodeRegistry&);

// Phase 5D Wave 3: Jolt Physics, Spatial 3D Audio, Input & 2D/3D Game Worlds (19)
void register_scene3d_physics(NodeRegistry&);
void register_scene3d_body(NodeRegistry&);
void register_scene3d_joint(NodeRegistry&);
void register_scene3d_sound(NodeRegistry&);
void register_scene3d_listener(NodeRegistry&);
void register_scene3d_reverb_zone(NodeRegistry&);
void register_util_gamepad(NodeRegistry&);
void register_util_keyboard(NodeRegistry&);
void register_scene2d_world(NodeRegistry&);
void register_scene2d_background(NodeRegistry&);
void register_scene2d_sprite(NodeRegistry&);
void register_scene2d_character(NodeRegistry&);
void register_scene2d_enemy(NodeRegistry&);
void register_scene2d_item(NodeRegistry&);
void register_scene2d_camera(NodeRegistry&);
void register_scene3d_world(NodeRegistry&);
void register_scene3d_character(NodeRegistry&);
void register_scene3d_enemy(NodeRegistry&);
void register_scene3d_item(NodeRegistry&);

// Phase 6A: Out-of-Process Third-Party Host (Studio Only)
void register_host_vst3(NodeRegistry&);

// Phase 6B: Containers, Wireless Buses & 241 Commercial DSP/MIDI/Logic/UI Nodes (567+ total)
void register_mod_module(NodeRegistry&);
void register_mod_subgraph(NodeRegistry&);
void register_mod_zdf_subgraph(NodeRegistry&);
void register_mod_poly_module(NodeRegistry&);
void register_mod_parallel_module(NodeRegistry&);
void register_poly_voices(NodeRegistry&);
void register_poly_voice_stack(NodeRegistry&);
void register_mod_rack_canvas(NodeRegistry&);

void register_bus_send_audio(NodeRegistry&);
void register_bus_recv_audio(NodeRegistry&);
void register_bus_send_cv(NodeRegistry&);
void register_bus_recv_cv(NodeRegistry&);
void register_bus_send_midi(NodeRegistry&);
void register_bus_recv_midi(NodeRegistry&);
void register_bus_send_data(NodeRegistry&);
void register_bus_recv_data(NodeRegistry&);
void register_bus_send_scene_object(NodeRegistry&);
void register_bus_recv_scene_object(NodeRegistry&);
void register_bus_send_scene_material(NodeRegistry&);
void register_bus_recv_scene_material(NodeRegistry&);
void register_bus_send_scene_surface(NodeRegistry&);
void register_bus_recv_scene_surface(NodeRegistry&);
void register_sub_send_audio(NodeRegistry&);
void register_sub_recv_audio(NodeRegistry&);
void register_sub_send_cv(NodeRegistry&);
void register_sub_recv_cv(NodeRegistry&);
void register_sub_send_midi(NodeRegistry&);
void register_sub_recv_midi(NodeRegistry&);
void register_sub_send_data(NodeRegistry&);
void register_sub_recv_data(NodeRegistry&);
void register_sub_send_scene_object(NodeRegistry&);
void register_sub_recv_scene_object(NodeRegistry&);
void register_sub_send_scene_material(NodeRegistry&);
void register_sub_recv_scene_material(NodeRegistry&);
void register_sub_send_scene_surface(NodeRegistry&);
void register_sub_recv_scene_surface(NodeRegistry&);

void register_ana_lufs_meter(NodeRegistry&);
void register_ana_true_peak(NodeRegistry&);
void register_ana_spectrum_fft(NodeRegistry&);
void register_ana_correlation(NodeRegistry&);
void register_ana_pitch_detect(NodeRegistry&);
void register_ana_onset_detect(NodeRegistry&);
void register_ana_transient_track(NodeRegistry&);
void register_ana_centroid(NodeRegistry&);
void register_ana_zero_cross(NodeRegistry&);
void register_ana_phase_scope(NodeRegistry&);

void register_fx_waveshaper_curve(NodeRegistry&);
void register_fx_tube_amp(NodeRegistry&);
void register_fx_tape_sat(NodeRegistry&);
void register_fx_bitcrusher_pro(NodeRegistry&);
void register_fx_wavefolder_pro(NodeRegistry&);
void register_fx_multiband_comp(NodeRegistry&);
void register_fx_transient_shaper(NodeRegistry&);
void register_fx_deesser(NodeRegistry&);
void register_fx_expander(NodeRegistry&);
void register_fx_brickwall_limiter(NodeRegistry&);
void register_fx_upward_comp(NodeRegistry&);
void register_fx_sidechain_ducker(NodeRegistry&);
void register_fx_auto_gain(NodeRegistry&);
void register_fx_clipper_soft(NodeRegistry&);

void register_fx_convolver(NodeRegistry&);
void register_fx_ir_loader(NodeRegistry&);
void register_fx_early_reflections(NodeRegistry&);
void register_fx_spring_reverb(NodeRegistry&);
void register_fx_reverse_reverb(NodeRegistry&);
void register_fx_cabinet_sim(NodeRegistry&);
void register_fx_fdn_reverb(NodeRegistry&);
void register_fx_plate_reverb(NodeRegistry&);
void register_fx_shimmer_fdn(NodeRegistry&);
void register_fx_gated_reverb(NodeRegistry&);

void register_fx_spectral_freeze_pro(NodeRegistry&);
void register_fx_spectral_blur(NodeRegistry&);
void register_fx_spectral_gate(NodeRegistry&);
void register_fx_spectral_shift(NodeRegistry&);
void register_fx_pitch_shifter_pro(NodeRegistry&);
void register_fx_vocoder_16(NodeRegistry&);
void register_fx_bbd_delay(NodeRegistry&);
void register_fx_tape_echo(NodeRegistry&);
void register_fx_granular_delay(NodeRegistry&);
void register_fx_multitap_delay(NodeRegistry&);
void register_fx_phaser_allpass(NodeRegistry&);
void register_fx_rotary_speaker(NodeRegistry&);

void register_flt_moog_ladder_nl(NodeRegistry&);
void register_flt_oberheim_sem(NodeRegistry&);
void register_flt_korg35_ms20(NodeRegistry&);
void register_flt_diode_ladder(NodeRegistry&);
void register_flt_sallen_key(NodeRegistry&);
void register_flt_formant_vowel(NodeRegistry&);
void register_flt_tilt_eq(NodeRegistry&);
void register_flt_parametric_eq4(NodeRegistry&);
void register_flt_graphic_eq10(NodeRegistry&);
void register_flt_allpass_bank(NodeRegistry&);

void register_inst_additive(NodeRegistry&);
void register_inst_fm4_dx(NodeRegistry&);
void register_inst_karplus_pro(NodeRegistry&);
void register_inst_modal_perc(NodeRegistry&);
void register_inst_organ_drawbar(NodeRegistry&);
void register_inst_analog_brass(NodeRegistry&);
void register_inst_string_ensemble(NodeRegistry&);
void register_inst_drum_kick(NodeRegistry&);
void register_inst_drum_snare(NodeRegistry&);
void register_inst_drum_hihat(NodeRegistry&);

void register_sampler_multi_zone(NodeRegistry&);
void register_sampler_clip_track(NodeRegistry&);
void register_sampler_partials(NodeRegistry&);
void register_sampler_granular_cloud(NodeRegistry&);
void register_sampler_slicer(NodeRegistry&);
void register_sampler_drum_pad16(NodeRegistry&);
void register_sampler_wavetable_morph(NodeRegistry&);
void register_sampler_loop_stretch(NodeRegistry&);
void register_sampler_oneshot_trig(NodeRegistry&);
void register_sampler_tape_looper(NodeRegistry&);

void register_mod_lfo_wide(NodeRegistry&);
void register_mod_curve_shaper(NodeRegistry&);
void register_mod_mseg_env(NodeRegistry&);
void register_mod_chaos_lorenz(NodeRegistry&);
void register_mod_sample_hold_pro(NodeRegistry&);
void register_mod_slew_limiter_pro(NodeRegistry&);
void register_mod_envelope_follower_pro(NodeRegistry&);
void register_mod_macro_morph8(NodeRegistry&);
void register_mod_step_lfo16(NodeRegistry&);
void register_mod_brownian_walk(NodeRegistry&);
void register_mod_quantizer_edo(NodeRegistry&);
void register_mod_just_intonation(NodeRegistry&);
void register_mod_scala_mapper(NodeRegistry&);
void register_mod_pitch_glide(NodeRegistry&);
void register_mod_vibrato_expr(NodeRegistry&);
void register_ui_scala_keyboard(NodeRegistry&);

void register_midi_channel_router(NodeRegistry&);
void register_midi_keyzone_filter(NodeRegistry&);
void register_midi_velocity_curve(NodeRegistry&);
void register_midi_transpose_pro(NodeRegistry&);
void register_midi_cc_mapper(NodeRegistry&);
void register_midi_pitch_bend_scale(NodeRegistry&);
void register_midi_cc_smoother(NodeRegistry&);
void register_midi_aftertouch_map(NodeRegistry&);
void register_midi_sustain_hold(NodeRegistry&);
void register_midi_mono_legato(NodeRegistry&);
void register_midi_voice_split(NodeRegistry&);
void register_midi_mpe_router(NodeRegistry&);
void register_midi_note_length(NodeRegistry&);
void register_midi_delay_echo(NodeRegistry&);
void register_midi_swing_humanize(NodeRegistry&);
void register_midi_strum_engine(NodeRegistry&);
void register_midi_micro_tune_mpe(NodeRegistry&);
void register_midi_clock_out(NodeRegistry&);
void register_midi_program_bank(NodeRegistry&);
void register_midi_sysex_gate(NodeRegistry&);
void register_midi_monitor_log(NodeRegistry&);
void register_midi_chord_detect(NodeRegistry&);
void register_midi_note_to_data(NodeRegistry&);
void register_midi_data_to_note(NodeRegistry&);

void register_midi_arp_pro(NodeRegistry&);
void register_midi_euclidean_midi(NodeRegistry&);
void register_midi_markov_melody(NodeRegistry&);
void register_midi_turing_machine(NodeRegistry&);
void register_midi_cellular_1d(NodeRegistry&);
void register_midi_l_system_notes(NodeRegistry&);
void register_midi_prob_gate(NodeRegistry&);
void register_midi_ratchet_repeat(NodeRegistry&);
void register_midi_polyrhythm_gen(NodeRegistry&);
void register_midi_brownian_pitch(NodeRegistry&);
void register_midi_scale_walker(NodeRegistry&);
void register_midi_density_thin(NodeRegistry&);

void register_comp_chord_prog(NodeRegistry&);
void register_comp_voice_leader(NodeRegistry&);
void register_comp_counterpoint(NodeRegistry&);
void register_comp_bassline_gen(NodeRegistry&);
void register_comp_cadence_engine(NodeRegistry&);
void register_comp_inversion_voicer(NodeRegistry&);
void register_comp_modal_interchange(NodeRegistry&);
void register_comp_rhythm_clave(NodeRegistry&);
void register_comp_motif_mutate(NodeRegistry&);
void register_comp_harmony_quant(NodeRegistry&);

void register_seq_master_clock(NodeRegistry&);
void register_seq_clock_divider_pro(NodeRegistry&);
void register_seq_clock_multiplier(NodeRegistry&);
void register_seq_burst_gen(NodeRegistry&);
void register_seq_polyrhythm_clock(NodeRegistry&);
void register_seq_swing_clock(NodeRegistry&);
void register_seq_song_arranger(NodeRegistry&);
void register_seq_transport_sync(NodeRegistry&);
void register_seq_step_seq16(NodeRegistry&);
void register_seq_step_seq32(NodeRegistry&);
void register_seq_piano_roll_mini(NodeRegistry&);
void register_seq_drum_grid8(NodeRegistry&);
void register_seq_cv_automation(NodeRegistry&);
void register_seq_trigger_matrix(NodeRegistry&);

void register_route_matrix_4x4(NodeRegistry&);
void register_route_matrix_8x8(NodeRegistry&);
void register_route_crossfader_eq(NodeRegistry&);
void register_route_switch_8to1(NodeRegistry&);
void register_route_demux_1to8(NodeRegistry&);
void register_route_mid_side_enc(NodeRegistry&);
void register_route_mid_side_dec(NodeRegistry&);
void register_route_stereo_pan_law(NodeRegistry&);
void register_route_stereo_width(NodeRegistry&);
void register_route_channel_swap(NodeRegistry&);
void register_route_band_split3(NodeRegistry&);
void register_route_band_merge3(NodeRegistry&);
void register_route_dry_wet_pro(NodeRegistry&);
void register_route_auto_panner(NodeRegistry&);
void register_route_aux_send4(NodeRegistry&);
void register_route_bus_mixer8(NodeRegistry&);

void register_logic_and_gate(NodeRegistry&);
void register_logic_or_gate(NodeRegistry&);
void register_logic_xor_gate(NodeRegistry&);
void register_logic_nand_gate(NodeRegistry&);
void register_logic_nor_gate(NodeRegistry&);
void register_logic_not_gate(NodeRegistry&);
void register_logic_comparator_win(NodeRegistry&);
void register_logic_edge_detect(NodeRegistry&);
void register_logic_latch_hold(NodeRegistry&);
void register_logic_multiplex_cv(NodeRegistry&);
void register_logic_flip_flop_sr(NodeRegistry&);
void register_logic_flip_flop_jk(NodeRegistry&);
void register_logic_shift_reg8(NodeRegistry&);
void register_logic_counter_mod(NodeRegistry&);

void register_data_expr_eval(NodeRegistry&);
void register_data_lut_interp(NodeRegistry&);
void register_data_smooth_ramp(NodeRegistry&);
void register_data_hysteresis(NodeRegistry&);
void register_data_min_max_track(NodeRegistry&);
void register_data_moving_avg(NodeRegistry&);
void register_data_median_filter(NodeRegistry&);
void register_data_change_detect(NodeRegistry&);
void register_data_route_switch(NodeRegistry&);
void register_data_pack_vec4(NodeRegistry&);
void register_data_unpack_vec4(NodeRegistry&);
void register_data_text_hash(NodeRegistry&);
void register_data_json_field(NodeRegistry&);
void register_data_script_macro(NodeRegistry&);

void register_sys_sample_rate_info(NodeRegistry&);
void register_sys_block_size_info(NodeRegistry&);
void register_sys_cpu_meter_node(NodeRegistry&);
void register_sys_dc_blocker_pro(NodeRegistry&);
void register_sys_dither_tpdf(NodeRegistry&);
void register_sys_safety_limiter(NodeRegistry&);
void register_sys_test_tone_gen(NodeRegistry&);
void register_sys_impulse_gen(NodeRegistry&);
void register_sys_latency_report(NodeRegistry&);
void register_sys_comment_sticky(NodeRegistry&);

// Phase 6B Flagship Roadmap Parity (24 -> 591 total)
void register_fx_freq_shifter(NodeRegistry&);
void register_fx_paul_stretch(NodeRegistry&);
void register_fx_tape_damage(NodeRegistry&);
void register_fx_spectral_resonator(NodeRegistry&);
void register_fx_spectral_morph_xy(NodeRegistry&);
void register_fx_delay_line_stereo60(NodeRegistry&);
void register_flt_spatial_pan(NodeRegistry&);
void register_flt_lpg_vactrol(NodeRegistry&);
void register_flt_tuned_comb_res(NodeRegistry&);
void register_flt_dirty_drive(NodeRegistry&);
void register_ana_cv_scope(NodeRegistry&);
void register_ana_print_console(NodeRegistry&);
void register_comp_adaptive_music(NodeRegistry&);
void register_comp_chord_lattice(NodeRegistry&);
void register_comp_chord_palette64(NodeRegistry&);
void register_comp_groove_circle(NodeRegistry&);
void register_route_vector_mix4(NodeRegistry&);
void register_route_matrix_16x16(NodeRegistry&);
void register_route_data_matrix16(NodeRegistry&);
void register_route_radio_link(NodeRegistry&);
void register_route_output_order(NodeRegistry&);
void register_mod_ahd_env(NodeRegistry&);
void register_mod_trig_env(NodeRegistry&);
void register_mod_prob_pairs8(NodeRegistry&);

// Phase 7 Section C: runtime WAV recorder (7.49)
void register_util_recorder(NodeRegistry&);

// Phase 7 Section D: streaming-safe clip player (7.87)
void register_util_audio_player(NodeRegistry&);

// Phase 7 Sections E & F: file/folder discovery & MPE/UMP output (7.103, 7.107, 7.120)
void register_util_folder_list(NodeRegistry&);
void register_util_file_info(NodeRegistry&);
void register_midi_mpe_out(NodeRegistry&);

// Phase 7 Section J: multi-output stereo aux bus node (7.158)
void register_core_audio_out_bus(NodeRegistry&);

// Phase 7 Wave 3 (Sections K, L, M): Linear-Phase EQ, Stretch & Pitch, Neural Amp
void register_flt_linear_phase_eq(NodeRegistry&);
void register_flt_dynamic_eq_24(NodeRegistry&);
void register_fx_stretch_pitch(NodeRegistry&);
void register_fx_neural_amp(NodeRegistry&);
void register_ml_onnx_runtime(NodeRegistry&);

// Phase 7 Wave 4 (Section N): Multisampler (SFZ / DFD)
void register_gen_multisampler(NodeRegistry&);

// ARA2 Timeline, Vocal Pitch, Time Warp & Harmony Nodes (4)
void register_ara_clip_reader(NodeRegistry&);
void register_ara_pitch_editor(NodeRegistry&);
void register_ara_time_align(NodeRegistry&);
void register_ara_harmony_gen(NodeRegistry&);

[[nodiscard]] inline std::string typeIdToRegisterSymbol(std::string_view typeId)
{
    std::string fn = "register_";
    fn.reserve(fn.size() + typeId.size());
    for (char c : typeId)
        fn.push_back(c == '.' ? '_' : c);
    return fn;
}

} // namespace plugit::nodes
