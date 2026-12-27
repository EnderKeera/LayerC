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
void recreated_profiles_start_over();
} // namespace layerc::test::daemon_owner
