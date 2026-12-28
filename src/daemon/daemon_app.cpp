#include "daemon_app.hpp"
#include "maintenance_schedule.hpp"

#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/profile_transaction.hpp"
#include "layerc/platform/platform_events.hpp"
#include "layerc/platform/settings_store.hpp"
#include "layerc/platform/text.hpp"
#include "layerc/platform/win32_error.hpp"
#include "layerc/platform/window_query.hpp"

#include <algorithm>
#include <array>
#include <cwchar>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include <wtsapi32.h>

namespace layerc::daemon {
namespace {
// Version 4 reports activation separately from raw mouse messages.
constexpr bool activates_editor(const UINT event) {
  return event == NIN_SELECT || event == NIN_KEYSELECT;
}
// Each click of a double-click, and Enter twice, reports an activation.
constexpr bool repeats_activation(const std::optional<ULONGLONG> last, const ULONGLONG now,
                                  const UINT double_click) {
  return last && now - *last < double_click;
}
static_assert(!repeats_activation(std::nullopt, 100, 500) && repeats_activation(100, 599, 500) &&
              !repeats_activation(100, 600, 500));
static_assert(activates_editor(NIN_SELECT) && activates_editor(NIN_KEYSELECT));
static_assert(!activates_editor(WM_LBUTTONUP) && !activates_editor(WM_LBUTTONDBLCLK) &&
              !activates_editor(WM_CONTEXTMENU) && !activates_editor(WM_RBUTTONUP));
} // namespace

int DaemonApp::run(const HINSTANCE instance, const int show_command) {
  (void)show_command;
  instance_ = instance;
  const auto recovered =
      layerc::platform::recover_profile_transactions(layerc::platform::profile_directory());
  if (const auto error = recovered.failure; error.has_value()) {
    const auto message =
        L"LayerD could not recover an interrupted profile import (" +
        layerc::platform::utf8_to_wide(layerc::platform::profile_write_error_text(*error)) +
        L"). Profiles were not loaded to avoid publishing a partial "
        L"transaction.";
    MessageBoxW(nullptr, message.c_str(), L"LayerC profile recovery", MB_OK | MB_ICONERROR);
    return 1;
  }
  if (!create_message_window(instance)) {
    return 1;
  }
  const auto control_started = live_edit_host_.reconcile({});
  if (control_started.status == layerc::runtime::ServiceReconcileStatus::failed) {
    const auto reason = layerc::platform::utf8_to_wide(control_started.reason);
    MessageBoxW(window_, reason.c_str(), L"LayerC live edit", MB_OK | MB_ICONERROR);
    return 1;
  }
  session_coordinator_.load_settings();
  reload_event_.reset(
      CreateEventW(nullptr, TRUE, FALSE, layerc::platform::profile_reload_event_name));
  settings_reload_event_.reset(
      CreateEventW(nullptr, TRUE, FALSE, layerc::platform::settings_reload_event_name));
  (void)visual_capture_runtime_.open_activity_event();
  add_tray_icon();
  session_coordinator_.reload_profiles();
  overlay_runtime_.start();
  watch_session();
  scan_timer_.start(window_, layerc::core::MonotonicClock::now());
  live_edit_host_.poll();

  bool running = true;
  int exit_code{};
  MSG message{};
  MaintenanceSchedule maintenance;
  while (running) {
    // Flush here for work done outside window messages (loop-level polls,
    // WinEvent callbacks); handle_message flushes for modal-loop dispatch.
    update_cues();
    overlay_runtime_.flush();
    std::array<HANDLE, 5> live_handles{};
    const auto live_handle_count =
        static_cast<DWORD>(live_edit_host_.wait_handles(std::span<HANDLE>(live_handles).first(3)));
    DWORD wait_handle_count = live_handle_count;
    const DWORD gamebar_wait_index = wait_handle_count;
    const HANDLE gamebar_wait = companion_host_.wait_handle();
    if (gamebar_wait != nullptr) live_handles[wait_handle_count++] = gamebar_wait;
    const DWORD visual_wait_index = wait_handle_count;
    const bool visual_wait = visual_capture_runtime_.snapshot_event() != nullptr;
    if (visual_wait) live_handles[wait_handle_count++] = visual_capture_runtime_.snapshot_event();
    std::optional<layerc::core::Milliseconds> interval;
    if (live_edit_host_.edit_session() != nullptr)
      interval = layerc::core::live_edit_lease_check;
    else if (visual_capture_runtime_.needs_maintenance())
      interval = layerc::core::Milliseconds{500};
    else if (wait_handle_count == 0)
      interval = layerc::core::Milliseconds{1'000};
    const auto before = layerc::core::MonotonicClock::now();
    auto wait = maintenance.wait_for(before, interval);
    if (const auto due = cues_.next_deadline()) {
      const auto remaining = std::max(core::Milliseconds::zero(),
                                      std::chrono::ceil<core::Milliseconds>(*due - before));
      if (!wait || remaining < *wait) wait = remaining;
    }
    for (const auto refused :
         {scan_timer_.fallback_wait(before), input_runtime_.poll_timer().fallback_wait(before)})
      if (refused && (!wait || *refused < *wait)) wait = refused;
    const DWORD timeout = wait ? static_cast<DWORD>(wait->count()) : INFINITE;
    const DWORD result = MsgWaitForMultipleObjectsEx(
        wait_handle_count, wait_handle_count == 0 ? nullptr : live_handles.data(), timeout,
        QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (result == WAIT_FAILED) {
      exit_code = 1;
      break;
    }
    // Watchdog and lease checks run on their deadline after any wake-up, so
    // continuous input, timers, or snapshots cannot starve them.
    if (maintenance.take_due(layerc::core::MonotonicClock::now())) run_maintenance();
    run_refused_timers();
    if (result == WAIT_TIMEOUT) continue;
    if (result >= WAIT_OBJECT_0 && result < WAIT_OBJECT_0 + live_handle_count) {
      live_edit_host_.poll();
      continue;
    }
    if (gamebar_wait != nullptr && result == WAIT_OBJECT_0 + gamebar_wait_index) {
      companion_host_.poll();
      continue;
    }
    if (visual_wait && result == WAIT_OBJECT_0 + visual_wait_index) {
      visual_capture_runtime_.poll();
      continue;
    }
    if (result != WAIT_OBJECT_0 + wait_handle_count) continue;
    // Return to the deadline/handle checks even if producers keep the queue
    // non-empty. Draining without a bound can starve maintenance just as a
    // timeout-only check can.
    for (unsigned dispatched = 0;
         dispatched < 64 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE;
         ++dispatched) {
      if (message.message == WM_QUIT) {
        exit_code = static_cast<int>(message.wParam);
        running = false;
        break;
      }
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
  }

  stop_runtime_services();
  visual_capture_runtime_.publish_activity(false);
  automation_runtime_host_.publish_activity(false);
  reload_event_.reset();
  settings_reload_event_.reset();
  remove_tray_icon();
  return exit_code;
}

void DaemonApp::run_maintenance() {
  // Work done here must not be able to start itself again through a message.
  if (maintaining_ || shutting_down_) return;
  maintaining_ = true;
  visual_capture_runtime_.maintain();
  live_edit_host_.poll();
  maintaining_ = false;
}

void DaemonApp::run_refused_timers() {
  if (shutting_down_) return;
  const auto now = layerc::core::MonotonicClock::now();
  if (scan_timer_.take_fallback(now)) scan_games();
  if (input_runtime_.poll_timer().take_fallback(now)) input_runtime_.poll_input_devices();
}

void DaemonApp::update_cues() {
  if (!cues_.active() || shutting_down_) return;
  const auto now = core::MonotonicClock::now();
  if (!session_locked_) {
    for (auto *session : session_registry_.active_inputs)
      cues_.visit(session->cues, session->automation, session->source_path, now);
  }
  cues_.finish(now);
}

void DaemonApp::scan_games() {
  cues_.reload_settings();
  companion_host_.publish_snapshot(layerc::core::MonotonicClock::now());
  ensure_tray_icon();
  input_runtime_.maintain();
  resolve_session_state();
  // UAC can put a different desktop in front without a session lock. A release
  // there never reaches this window. Covers a refused desktop-switch event.
  if (!session_registry_.active_inputs.empty() && !thread_on_input_desktop())
    input_runtime_.interrupt_input();
  // Covers a refused shown-input timer: no row outlives its time by more than a scan.
  overlay_runtime_.shown_input_elapsed();
  const bool profiles_reloaded = reload_profiles_if_requested();
  const bool settings_reloaded = reload_settings_if_requested();
  if (!profiles_reloaded && !settings_reloaded) session_coordinator_.refresh_game_windows();
}

// A message-only window gets no broadcasts; both notifications are addressed to
// the window itself. Fail closed for the display if lock notifications are unavailable.
void DaemonApp::watch_session() {
  session_state_unknown_ = true;
  session_registry_.shown_input_suspended = true;
  resolve_session_state();
  suspend_notification_ = RegisterSuspendResumeNotification(window_, DEVICE_NOTIFY_WINDOW_HANDLE);
}

// Windows can refuse the registration, for example early after sign-in. The scan
// tries again. A lock before it succeeded was never announced.
void DaemonApp::resolve_session_state() {
  if (!session_state_unknown_) return;
  if (!session_notification_)
    session_notification_ =
        WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION) != FALSE;
  if (!session_notification_ || !thread_on_input_desktop()) return;
  session_state_unknown_ = false;
  session_registry_.shown_input_suspended = false;
}

void DaemonApp::unwatch_session() noexcept {
  if (std::exchange(session_notification_, false)) (void)WTSUnRegisterSessionNotification(window_);
  if (auto *const registration = std::exchange(suspend_notification_, nullptr))
    (void)UnregisterSuspendResumeNotification(registration);
}

bool DaemonApp::create_message_window(const HINSTANCE instance) {
  WNDCLASSW definition{};
  definition.lpfnWndProc = &DaemonApp::window_proc;
  definition.hInstance = instance;
  definition.lpszClassName = L"LayerDMessageWindow";
  if (RegisterClassW(&definition) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
    return false;
  }
  window_ = CreateWindowExW(0, definition.lpszClassName, L"LayerD", 0, 0, 0, 0, 0, HWND_MESSAGE,
                            nullptr, instance, this);
  return window_ != nullptr;
}

void DaemonApp::add_tray_icon() {
  tray_ = {};
  tray_.cbSize = sizeof(tray_);
  tray_.hWnd = window_;
  tray_.uID = 1;
  tray_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  tray_.uCallbackMessage = tray_message;
  // The LayerC icon from layerd.rc; stock icon only if the resource is missing.
  const int icon_size = GetSystemMetrics(SM_CXSMICON);
  tray_.hIcon =
      static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                    icon_size, icon_size, LR_DEFAULTCOLOR | LR_SHARED));
  if (tray_.hIcon == nullptr) tray_.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  wcscpy_s(tray_.szTip, L"LayerC");
  Shell_NotifyIconW(NIM_ADD, &tray_);
  tray_.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &tray_);
}

void DaemonApp::ensure_tray_icon() {
  if (tray_.hWnd == nullptr) {
    add_tray_icon();
    return;
  }
  auto probe = tray_;
  probe.uFlags = NIF_TIP;
  if (Shell_NotifyIconW(NIM_MODIFY, &probe) == FALSE) {
    add_tray_icon();
  }
}

void DaemonApp::remove_tray_icon() {
  if (tray_.hWnd != nullptr) {
    Shell_NotifyIconW(NIM_DELETE, &tray_);
  }
}

void DaemonApp::show_tray_menu() {
  const HMENU menu = CreatePopupMenu();
  if (menu == nullptr) {
    return;
  }
  AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, visual_capture_runtime_.status().c_str());
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, command_open_editor, L"Open editor");
  AppendMenuW(menu, MF_STRING, command_reload, L"Reload profiles");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, command_exit, L"Exit LayerC");
  POINT cursor{};
  GetCursorPos(&cursor);
  SetForegroundWindow(window_);
  track_menu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, cursor, window_,
             modal_maintenance_timer, menu_open_);
  DestroyMenu(menu);
}

void DaemonApp::launch_editor() {
  const auto editor = platform::sibling_image_path(L"layere.exe");
  if (editor.empty()) {
    return;
  }
  ShellExecuteW(nullptr, L"open", editor.c_str(), nullptr, editor.parent_path().c_str(),
                SW_SHOWNORMAL);
}

void DaemonApp::update_tooltip(const std::wstring &status) {
  if (tray_.hWnd == nullptr) {
    return;
  }
  wcsncpy_s(tray_.szTip, status.c_str(), _TRUNCATE);
  tray_.uFlags = NIF_TIP;
  Shell_NotifyIconW(NIM_MODIFY, &tray_);
}

LRESULT CALLBACK DaemonApp::window_proc(const HWND window, const UINT message, const WPARAM wparam,
                                        const LPARAM lparam) {
  auto *app = reinterpret_cast<DaemonApp *>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    const auto *create = reinterpret_cast<const CREATESTRUCTW *>(lparam);
    app = static_cast<DaemonApp *>(create->lpCreateParams);
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
  }
  return app != nullptr ? app->handle_message(window, message, wparam, lparam)
                        : DefWindowProcW(window, message, wparam, lparam);
}

LRESULT DaemonApp::handle_message(const HWND window, const UINT message, const WPARAM wparam,
                                  const LPARAM lparam) {
  const LRESULT result = dispatch_message(window, message, wparam, lparam);
  update_cues();
  overlay_runtime_.flush();
  return result;
}

LRESULT DaemonApp::dispatch_message(const HWND window, const UINT message, const WPARAM wparam,
                                    const LPARAM lparam) {
  switch (message) {
  case WM_INPUT:
    input_runtime_.handle_raw_input(reinterpret_cast<HRAWINPUT>(lparam));
    return 0;
  case WM_INPUT_DEVICE_CHANGE:
    hid_runtime_.handle_device_change(reinterpret_cast<HANDLE>(lparam), wparam == GIDC_ARRIVAL);
    input_runtime_.clear_shown_input();
    return 0;
  case WM_WTSSESSION_CHANGE:
    if (wparam == WTS_SESSION_LOCK || wparam == WTS_SESSION_UNLOCK) {
      session_state_unknown_ = false;
      session_locked_ = wparam == WTS_SESSION_LOCK;
      session_registry_.shown_input_suspended = session_locked_;
    }
    input_runtime_.interrupt_input();
    return 0;
  case WM_POWERBROADCAST:
    if (wparam == PBT_APMSUSPEND || wparam == PBT_APMRESUMEAUTOMATIC)
      input_runtime_.interrupt_input();
    return TRUE;
  case WM_TIMER:
    if (wparam == game_scan_timer) {
      scan_games();
      // Covers the menu's own timer if Windows refused it.
      if (menu_open_) run_maintenance();
    } else if (wparam == modal_maintenance_timer) {
      run_maintenance();
      run_refused_timers();
    } else if (wparam == input_poll_timer) {
      input_runtime_.poll_input_devices();
    } else if (wparam == shown_input_timer) {
      overlay_runtime_.shown_input_elapsed();
    } else if (wparam == overlay_render_timer) {
      overlay_runtime_.mark_dirty();
    } else if (wparam == automation_timer) {
      automation_runtime_host_.poll_timer();
    } else if (wparam == companion_snapshot_timer) {
      companion_host_.publish_snapshot(layerc::core::MonotonicClock::now());
    }
    return 0;
  case WM_COMMAND:
    switch (LOWORD(wparam)) {
    case command_open_editor:
      launch_editor();
      break;
    case command_reload:
      session_coordinator_.reload_profiles();
      break;
    case command_exit:
      DestroyWindow(window);
      break;
    default:
      break;
    }
    return 0;
  case tray_message:
    if (LOWORD(lparam) == WM_CONTEXTMENU || LOWORD(lparam) == WM_RBUTTONUP) {
      show_tray_menu();
    } else if (const auto now = GetTickCount64();
               activates_editor(LOWORD(lparam)) &&
               !repeats_activation(tray_activated_, now, GetDoubleClickTime())) {
      tray_activated_ = now;
      launch_editor();
    }
    return 0;
  case WM_DESTROY:
    unwatch_session();
    scan_timer_.stop();
    stop_runtime_services();
    PostQuitMessage(0);
    return 0;
  default:
    return DefWindowProcW(window, message, wparam, lparam);
  }
}

void DaemonApp::on_overlay_event(const DWORD event, const HWND window) {
  if (shutting_down_) return;
  if (event == EVENT_SYSTEM_FOREGROUND)
    session_coordinator_.sync_foreground_state();
  else if (event == EVENT_OBJECT_DESTROY)
    session_coordinator_.refresh_game_windows();
  else if (event == EVENT_OBJECT_LOCATIONCHANGE)
    overlay_runtime_.sync_location(window);
  else if (event == EVENT_SYSTEM_DESKTOPSWITCH)
    input_runtime_.interrupt_input();
  update_cues();
  // WinEvents also arrive inside modal loops, bypassing the run-loop flush.
  overlay_runtime_.flush();
}

} // namespace layerc::daemon
