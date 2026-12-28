#include "audio_test_cases.hpp"
#include "test_support.hpp"

using namespace layerc::test;

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(audio_mailbox_keeps_stops_when_full),
                 LAYERC_TEST_CASE(audio_mailbox_merges_commands_for_one_voice),
                 LAYERC_TEST_CASE(audio_mailbox_mute_releases_everything),
                 LAYERC_TEST_CASE(audio_mailbox_drops_late_starts_while_closed),
                 LAYERC_TEST_CASE(audio_pump_opens_only_on_demand),
                 LAYERC_TEST_CASE(audio_pump_plays_and_closes_after_the_last_voice),
                 LAYERC_TEST_CASE(audio_pump_opens_ahead_of_an_expected_cue),
                 LAYERC_TEST_CASE(audio_pump_backs_off_after_faults),
                 LAYERC_TEST_CASE(audio_pump_forgives_a_healthy_stream),
                 LAYERC_TEST_CASE(audio_pump_gives_up_on_a_permanent_fault),
                 LAYERC_TEST_CASE(audio_pump_gives_up_on_a_device_that_never_streams),
                 LAYERC_TEST_CASE(audio_pump_notices_a_device_that_stops_asking),
                 LAYERC_TEST_CASE(audio_pump_closes_when_the_system_resumes),
                 LAYERC_TEST_CASE(audio_pump_stays_closed_while_muted),
                 LAYERC_TEST_CASE(audio_pump_fades_out_before_stopping),
                 LAYERC_TEST_CASE(audio_pump_stops_without_a_running_stream),
                 LAYERC_TEST_CASE(audio_pump_keeps_a_clip_while_it_sounds),
                 LAYERC_TEST_CASE(audio_pump_waits_are_always_bounded),
                 LAYERC_TEST_CASE(audio_sleep_watch_sees_only_real_sleep),
                 LAYERC_TEST_CASE(audio_player_touches_the_device_on_its_own_thread),
                 LAYERC_TEST_CASE(audio_player_starts_no_thread_without_a_cue),
                 LAYERC_TEST_CASE(audio_player_reports_a_missing_output),
                 LAYERC_TEST_CASE(audio_player_reports_status_changes),
                 LAYERC_TEST_CASE(audio_player_shuts_down_in_bounds),
                 LAYERC_TEST_CASE(audio_player_reports_a_missed_shutdown),
                 LAYERC_TEST_CASE(audio_player_leaves_a_stuck_thread_behind),
                 LAYERC_TEST_CASE(audio_player_looks_up_only_file_sounds))
