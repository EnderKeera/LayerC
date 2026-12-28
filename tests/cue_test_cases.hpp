#pragma once

namespace layerc::test {

void cue_engine_counts_recoveries_that_a_trigger_hides();
void cue_engine_usable_follows_the_recovery_mode();
void cue_engine_tells_forced_recoveries_from_timed_ones();
void cue_engine_counts_active_windows_and_keeps_history();
void cue_engine_shares_recovery_history_in_a_pool();

void cue_json_round_trips_and_omits_defaults();
void cue_json_leaves_profiles_without_cues_unchanged();
void cue_json_preserves_unknown_sounds_and_anchors();
void cue_json_rejects_malformed_cues();
void cue_validation_bounds_every_field();

void cue_tracker_plays_one_sound_per_event();
void cue_tracker_catches_a_cooldown_used_again_at_once();
void cue_tracker_is_silent_on_load_attach_and_reload();
void cue_tracker_consumes_cues_while_silent();
void cue_tracker_handles_refund_reduce_and_reset();
void cue_tracker_handles_an_offset_longer_than_the_cooldown();
void cue_tracker_follows_a_restarted_deadline();
void cue_tracker_restarts_a_sustained_tone();
void cue_tracker_plays_each_charge_only_when_asked();
void cue_tracker_plays_shared_and_identical_cues_once();
void cue_tracker_drops_late_cues();
void cue_tracker_follows_triggers_and_active_windows();
void cue_tracker_skips_unchanged_state();

void cue_synth_edges_have_no_steps();
void cue_synth_places_starts_and_anchors_by_frame();
void cue_synth_ends_fixed_voices_by_length();
void cue_synth_ramps_pitch_and_gain();
void cue_synth_pulses_without_steps();
void cue_synth_retargets_and_stops_without_a_step();
void cue_synth_makes_room_from_fixed_voices_first();
void cue_synth_keeps_the_mix_in_range();
void cue_synth_plays_decoded_files();
void cue_synth_cuts_files_at_their_anchor();
void cue_synth_plays_tiny_files_without_a_step();
void cue_synth_drops_late_starts();

} // namespace layerc::test
