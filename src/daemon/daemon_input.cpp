#include "daemon_state.hpp"

#include "layerc/core/hid.hpp"
#include "layerc/platform/text.hpp"
#include "layerc/platform/win32_error.hpp"
#include "layerc/platform/xinput_controls.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace layerc::daemon {

bool thread_on_input_desktop() {
  const auto name = [](const HDESK desktop) {
    std::array<wchar_t, 256> text{};
    DWORD bytes{};
    return desktop != nullptr && GetUserObjectInformationW(desktop, UOI_NAME, text.data(),
                                                           sizeof(text), &bytes) != FALSE
               ? std::wstring(text.data())
               : std::wstring{};
  };
  // UAC's and the lock screen's desktop refuse this process.
  const HDESK input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
  if (input == nullptr) return false;
  const auto current = name(GetThreadDesktop(GetCurrentThreadId()));
  const bool same = !current.empty() && name(input) == current;
  CloseDesktop(input);
  return same;
}

// Keyboard and mouse Raw Input register separately: a mouse sink receives
// WM_INPUT for every movement, so it is registered only while something can
// consume mouse input.
void InputRuntime::set_raw_input(const bool keyboard, const bool mouse) noexcept {
  raw_keyboard_.wanted = keyboard;
  raw_mouse_.wanted = mouse;
  apply(raw_keyboard_);
  apply(raw_mouse_);
}

// A refused change keeps the old ownership, so the next reconcile or scan
// pass asks again without touching the other device.
void InputRuntime::apply(RawInputUsage &usage) noexcept {
  usage.error = ERROR_SUCCESS;
  if (usage.wanted == usage.registered) return;
  const RAWINPUTDEVICE device{.usUsagePage = 0x01,
                              .usUsage = usage.usage,
                              .dwFlags = static_cast<DWORD>(
                                  usage.wanted ? RIDEV_INPUTSINK | RIDEV_DEVNOTIFY : RIDEV_REMOVE),
                              .hwndTarget = usage.wanted ? window_ : nullptr};
  if (platform_.register_raw_input(&device, 1, sizeof(device)) != FALSE) {
    usage.registered = usage.wanted;
    return;
  }
  const DWORD error = GetLastError();
  usage.error = error != ERROR_SUCCESS ? error : ERROR_GEN_FAILURE;
}

void InputRuntime::maintain() noexcept {
  for (auto *usage : {&raw_keyboard_, &raw_mouse_})
    if (usage->registered != usage->wanted) apply(*usage);
}

std::string InputRuntime::fault() const {
  std::string result;
  const auto append = [&](const std::string_view what, const DWORD error) {
    if (error == ERROR_SUCCESS) return;
    if (!result.empty()) result += "; ";
    result += what;
    result += ": ";
    result += layerc::platform::wide_to_utf8(layerc::platform::windows_error_text(error));
  };
  append(raw_keyboard_.wanted ? "keyboard Raw Input could not start"
                              : "keyboard Raw Input could not stop",
         raw_keyboard_.error);
  append(raw_mouse_.wanted ? "mouse Raw Input could not start" : "mouse Raw Input could not stop",
         raw_mouse_.error);
  append("input polling timer could not start", poll_timer_.error());
  return result;
}

layerc::runtime::ServiceReconcileResult
InputRuntime::reconcile(const layerc::runtime::CapabilityDemand &) {
  const bool needs_system_hid =
      std::ranges::any_of(sessions_.active_inputs, [](const Session *session) {
        return session != nullptr &&
               std::ranges::any_of(
                   session->automation.profile().hid_bindings, [](const auto &binding) {
                     return binding.allow_system_class &&
                            layerc::core::is_system_keyboard_or_mouse(binding.device);
                   });
      });
  // Keyboard and mouse registration are independent demands. System-class HID
  // bindings sample both Raw Input streams directly.
  const bool needs_raw_keyboard =
      needs_system_hid || std::ranges::any_of(sessions_.active_inputs, [](const Session *session) {
        return session != nullptr && session->uses_raw_keyboard;
      });
  const bool needs_raw_mouse =
      needs_system_hid || std::ranges::any_of(sessions_.active_inputs, [](const Session *session) {
        return session != nullptr && session->uses_raw_mouse;
      });
  set_raw_input(needs_raw_keyboard, needs_raw_mouse);

  const bool needs_polling =
      std::ranges::any_of(sessions_.active_inputs, [](const Session *session) {
        return session != nullptr && session->requires_input_polling();
      });
  if (needs_polling) {
    poll_timer_.start(window_, layerc::core::MonotonicClock::now());
  } else if (poll_timer_.wanted()) {
    poll_timer_.stop();
    reset_controllers();
    for (auto &session : sessions_.sessions) session->clear_input_state();
  }
  // Degraded, not failed: a failure would take the working devices down too.
  if (auto reason = fault(); !reason.empty())
    return layerc::runtime::ServiceReconcileResult::degraded(std::move(reason));
  return {};
}

void InputRuntime::quiesce() noexcept {
  poll_timer_.stop();
  set_raw_input(false, false);
  reset_controllers();
  sessions_.input_foreground = nullptr;
  for (auto &session : sessions_.sessions) session->clear_input_state();
}

layerc::runtime::RuntimeResourceStats InputRuntime::resources() const noexcept {
  return {.timers = poll_timer_.running() ? 1U : 0U};
}

void InputRuntime::handle_raw_input(const HRAWINPUT handle) {
  UINT size{};
  if (GetRawInputData(handle, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 ||
      size == 0) {
    return;
  }
  std::array<std::byte, sizeof(RAWINPUT)> stack_buffer{};
  std::vector<std::byte> heap_buffer;
  std::byte *buffer = stack_buffer.data();
  if (size > stack_buffer.size()) {
    heap_buffer.resize(size);
    buffer = heap_buffer.data();
  }
  if (GetRawInputData(handle, RID_INPUT, buffer, &size, sizeof(RAWINPUTHEADER)) != size) {
    return;
  }

  const auto &input = *reinterpret_cast<const RAWINPUT *>(buffer);
  hid_.handle_input(input);
  if (input.header.dwType == RIM_TYPEKEYBOARD) {
    const auto &keyboard = input.data.keyboard;
    // Pause sends Left Ctrl's code with the E1 prefix before its own 0x45.
    if ((keyboard.Flags & RI_KEY_E1) != 0) return;
    std::uint16_t code = keyboard.MakeCode;
    if ((keyboard.Flags & RI_KEY_E0) != 0) {
      code = static_cast<std::uint16_t>(code | 0xE000U);
    }
    emit_input({.token = {.device = layerc::core::InputDevice::keyboard, .code = code},
                .pressed = (keyboard.Flags & RI_KEY_BREAK) == 0});
  } else if (input.header.dwType == RIM_TYPEMOUSE) {
    const auto flags = input.data.mouse.usButtonFlags;
    const auto emit_button = [this, flags](const USHORT down, const USHORT up,
                                           const std::uint16_t code) {
      if ((flags & down) != 0) {
        emit_input({{layerc::core::InputDevice::mouse, code, 0}, true});
      }
      if ((flags & up) != 0) {
        emit_input({{layerc::core::InputDevice::mouse, code, 0}, false});
      }
    };
    emit_button(RI_MOUSE_LEFT_BUTTON_DOWN, RI_MOUSE_LEFT_BUTTON_UP, 1);
    emit_button(RI_MOUSE_RIGHT_BUTTON_DOWN, RI_MOUSE_RIGHT_BUTTON_UP, 2);
    emit_button(RI_MOUSE_MIDDLE_BUTTON_DOWN, RI_MOUSE_MIDDLE_BUTTON_UP, 3);
    emit_button(RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_4_UP, 4);
    emit_button(RI_MOUSE_BUTTON_5_DOWN, RI_MOUSE_BUTTON_5_UP, 5);
    if ((flags & RI_MOUSE_WHEEL) != 0) {
      const int notches = wheel_.feed(static_cast<SHORT>(input.data.mouse.usButtonData));
      const std::uint16_t code = notches > 0 ? 6 : 7;
      for (int count = std::abs(notches); count != 0; --count) {
        emit_input({{layerc::core::InputDevice::mouse, code, 0}, true});
        emit_input({{layerc::core::InputDevice::mouse, code, 0}, false});
      }
    }
  }
}

void InputRuntime::poll_input_devices() {
  if (sessions_.active_inputs.empty()) return;
  if (GetAncestor(GetForegroundWindow(), GA_ROOT) != sessions_.input_foreground) {
    notifications_.sync_foreground_state();
    return;
  }
  for (auto *session : sessions_.active_inputs) {
    if (session->is_global()) {
      poll_global_keyboard(*session);
    }
  }
  if (std::ranges::any_of(sessions_.active_inputs,
                          [](const Session *session) { return session->uses_controller; })) {
    poll_controllers();
  }
}

void InputRuntime::poll_global_keyboard(Session &session) {
  for (auto &key : session.global_keyboard) {
    const bool pressed = (GetAsyncKeyState(static_cast<int>(key.virtual_key)) & 0x8000) != 0;
    const bool was_pressed = key.pressed;
    key.pressed = pressed;
    if (pressed != was_pressed) {
      process_input(session, {.token = key.token, .pressed = pressed});
    }
  }
}

void InputRuntime::seed_controller_states() {
  for (DWORD index = 0; index < XUSER_MAX_COUNT; ++index) {
    XINPUT_STATE state{};
    connected_[index] = platform_.controller_state(index, &state) == ERROR_SUCCESS;
    if (!connected_[index]) state = {};
    controllers_[index] = state;
  }
}
void InputRuntime::poll_controllers() {
  for (DWORD index = 0; index < XUSER_MAX_COUNT; ++index) {
    XINPUT_STATE state{};
    const bool connected = platform_.controller_state(index, &state) == ERROR_SUCCESS;
    if (!connected) state = {};
    // Before the edges below: a button held while its controller connects would
    // otherwise look like a press.
    if (std::exchange(connected_[index], connected) != connected) clear_shown_input();
    auto &previous_state = controllers_[index];
    const auto previous = platform::xinput_digital_controls(previous_state.Gamepad);
    const auto current = platform::xinput_digital_controls(state.Gamepad);
    for (unsigned bit = 0; bit < platform::xinput_digital_control_count; ++bit) {
      const auto mask = std::uint32_t{1} << bit;
      if ((previous & mask) != (current & mask)) {
        emit_input({.token = platform::xinput_control_token(bit, index),
                    .pressed = (current & mask) != 0});
      }
    }

    const auto now = layerc::core::MonotonicClock::now();
    const auto stick = [](const SHORT value) {
      return value < 0 ? static_cast<double>(value) / 32768.0
                       : static_cast<double>(value) / 32767.0;
    };
    const auto trigger = [](const BYTE value) { return static_cast<double>(value) / 255.0; };
    struct AnalogAxis {
      const char *name;
      double value;
    };
    const AnalogAxis axes[] = {
        {"leftX", stick(state.Gamepad.sThumbLX)},
        {"leftY", stick(state.Gamepad.sThumbLY)},
        {"rightX", stick(state.Gamepad.sThumbRX)},
        {"rightY", stick(state.Gamepad.sThumbRY)},
        {"leftTrigger", trigger(state.Gamepad.bLeftTrigger)},
        {"rightTrigger", trigger(state.Gamepad.bRightTrigger)},
    };
    for (auto *session : sessions_.active_inputs) {
      if (session == nullptr || !session->automation.runtime()) continue;
      for (const auto &axis : axes)
        automation_.process_input_value(
            *session, layerc::core::controller_axis_source_id(index, axis.name), axis.value, now);
    }
    previous_state = state;
  }
}

void InputRuntime::emit_input(const layerc::core::InputEvent &event) {
  if (GetAncestor(GetForegroundWindow(), GA_ROOT) != sessions_.input_foreground)
    notifications_.sync_foreground_state();
  if (sessions_.active_inputs.empty()) return;
  for (auto *session : sessions_.active_inputs) process_input(*session, event);
}

void InputRuntime::observe_released_input(Session &session) {
  if (!session.held.tracking() || !platform_.on_input_desktop()) return;
  const auto up = [&](const int key) {
    return key != 0 && (platform_.key_state(key) & 0x8000) == 0;
  };
  for (const auto &token : session.held.waiting()) {
    bool released{};
    if (token.device == layerc::core::InputDevice::keyboard) {
      // With Num Lock on, a keypad key reports its digit instead of the
      // navigation key that its scan code maps to.
      struct KeypadKey {
        std::uint16_t code;
        int digit;
      };
      constexpr KeypadKey keypad[] = {{0x47, VK_NUMPAD7}, {0x48, VK_NUMPAD8}, {0x49, VK_NUMPAD9},
                                      {0x4B, VK_NUMPAD4}, {0x4C, VK_NUMPAD5}, {0x4D, VK_NUMPAD6},
                                      {0x4F, VK_NUMPAD1}, {0x50, VK_NUMPAD2}, {0x51, VK_NUMPAD3},
                                      {0x52, VK_NUMPAD0}, {0x53, VK_DECIMAL}};
      const auto digit = std::ranges::find(keypad, token.code, &KeypadKey::code);
      released = up(static_cast<int>(MapVirtualKeyW(token.code, MAPVK_VSC_TO_VK_EX))) &&
                 (digit == std::end(keypad) || up(digit->digit));
      // Pause and Num Lock share this code, and only one of them can be asked.
      if (token.code == 0x45) released = up(VK_NUMLOCK) && up(VK_PAUSE);
    } else if (token.device == layerc::core::InputDevice::mouse) {
      constexpr int buttons[] = {0, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
      released = token.code < std::size(buttons) && up(buttons[token.code]);
    } else if (token.device == layerc::core::InputDevice::controller &&
               token.controller_index < XUSER_MAX_COUNT) {
      XINPUT_STATE state{};
      if (platform_.controller_state(token.controller_index, &state) == ERROR_SUCCESS) {
        const auto down = platform::xinput_digital_controls(state.Gamepad);
        for (unsigned bit = 0; bit < platform::xinput_digital_control_count; ++bit)
          if (platform::xinput_control_token(bit, token.controller_index) == token)
            released = (down & (std::uint32_t{1} << bit)) == 0;
      }
    }
    // Other HID controls show their release only in their own reports.
    if (released) session.held.observed_up(token);
  }
}

void InputRuntime::interrupt_input() {
  // The matcher forgets its keys too, or a release missed meanwhile would leave
  // one stale "down".
  for (auto &session : sessions_.sessions) session->clear_input_state();
  for (auto *session : sessions_.active_inputs) observe_released_input(*session);
  overlays_.mark_shown_input_dirty();
}

void InputRuntime::clear_shown_input() {
  for (auto &session : sessions_.sessions)
    if (session->clear_shown_input()) overlays_.mark_shown_input_dirty();
  for (auto *session : sessions_.active_inputs) observe_released_input(*session);
}

void InputRuntime::process_input(Session &session, const layerc::core::InputEvent &event) {
  const auto now = layerc::core::MonotonicClock::now();
  const auto result = session.automation.feed_input(session.input, event, now);
  if (result.changed) overlays_.mark_dirty();
  // Only a press that an active session sees here can light a row.
  if (session.held.tracking() && !sessions_.shown_input_suspended &&
      std::ranges::find(sessions_.active_inputs, &session) != sessions_.active_inputs.end() &&
      session.held.feed(event, now))
    overlays_.mark_shown_input_dirty();
  if (result.matched && !sessions_.shown_input_suspended)
    session.last_input_match = std::string(layerc::core::input_device_label(event.token.device)) +
                               ":" + std::to_string(event.token.code) +
                               (event.pressed ? ":press" : ":release");
  if (!result.triggered.empty())
    notifications_.update_tooltip(L"LayerD - triggered " +
                                  layerc::platform::utf8_to_wide(result.triggered.back()));
  if (session.automation.runtime()) automation_.after_step(session, now);
}

} // namespace layerc::daemon
