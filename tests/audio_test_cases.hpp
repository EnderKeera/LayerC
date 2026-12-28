#pragma once

namespace layerc::test {

void audio_mailbox_keeps_stops_when_full();
void audio_mailbox_merges_commands_for_one_voice();
void audio_mailbox_mute_releases_everything();
void audio_mailbox_drops_late_starts_while_closed();
void audio_pump_opens_only_on_demand();
void audio_pump_plays_and_closes_after_the_last_voice();
void audio_pump_opens_ahead_of_an_expected_cue();
void audio_pump_backs_off_after_faults();
void audio_pump_forgives_a_healthy_stream();
void audio_pump_gives_up_on_a_permanent_fault();
void audio_pump_gives_up_on_a_device_that_never_streams();
void audio_pump_notices_a_device_that_stops_asking();
void audio_pump_closes_when_the_system_resumes();
void audio_pump_stays_closed_while_muted();
void audio_pump_fades_out_before_stopping();
void audio_pump_stops_without_a_running_stream();
void audio_pump_keeps_a_clip_while_it_sounds();
void audio_pump_waits_are_always_bounded();
void audio_sleep_watch_sees_only_real_sleep();

void audio_player_touches_the_device_on_its_own_thread();
void audio_player_starts_no_thread_without_a_cue();
void audio_player_reports_a_missing_output();
void audio_player_reports_status_changes();
void audio_player_shuts_down_in_bounds();
void audio_player_reports_a_missed_shutdown();
void audio_player_leaves_a_stuck_thread_behind();
void audio_player_looks_up_only_file_sounds();

} // namespace layerc::test
