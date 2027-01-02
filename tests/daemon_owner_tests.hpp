#pragma once

namespace layerc::test::daemon_owner {
void input_owner_dispatches_without_a_daemon_app();
void dormant_owners_do_not_recreate_resources();
void automation_owner_controls_runtime_and_trace();
void live_owner_owns_control_resources_and_faults();
void live_owner_confirms_direct_drag_off();
void companion_owner_timer_lifecycle();
void refused_raw_input_keeps_its_owner_and_retries();
void refused_timers_fall_back_to_the_daemon_loop();
void open_menu_keeps_maintenance_running();
void retired_profiles_take_their_state_along();
void several_profiles_retire_in_one_reload();
void recreated_profiles_start_over();
void wheel_input_counts_whole_notches();
void attach_overrides_matching_and_the_store();
void attachment_lifetime_follows_its_window();
void attachment_ends_with_its_profile();
void unreadable_store_keeps_the_attachment();
void attach_refusals_name_their_reason();
void live_owner_answers_attach_requests();
void input_display_lights_only_for_presses_it_saw();
void input_display_clears_when_input_was_interrupted();
void desktop_switch_forgets_a_missed_release();
void input_display_waits_for_a_connecting_controller();
void global_sessions_have_no_input_display();
void input_display_reaches_no_other_surface();
} // namespace layerc::test::daemon_owner
