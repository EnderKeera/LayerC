#include "main_layout.hpp"
#include "platform/product_text.hpp"
#include "platform/win32/daemon_startup.hpp"
#include "platform/win32/startup.hpp"
#include "platform/win32/visual_status_listener.hpp"
#include "layerc/platform/editor_instance.hpp"
#include "layerc/platform/settings_store.hpp"
#include "layerc/platform/win32_handle.hpp"
#include "windows_fltk_daemon_link_fixture.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/platform.H>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <future>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
using layerc::test::expect;

void shared_guard_name() {
  HANDLE raw_token{};
  TOKEN_STATISTICS statistics{};
  DWORD required{};
  if (!expect(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw_token) != FALSE,
              "can open the current process token"))
    return;
  const platform::OwnedHandle token(raw_token);
  if (!expect(GetTokenInformation(token.get(), TokenStatistics, &statistics, sizeof(statistics),
                                  &required) != FALSE,
              "can read the current logon ID"))
    return;
  wchar_t native_guard[96]{};
  std::swprintf(native_guard, std::size(native_guard), L"Local\\LayerC.LayerE.%08lX%08lX.v1",
                static_cast<unsigned long>(statistics.AuthenticationId.HighPart),
                static_cast<unsigned long>(statistics.AuthenticationId.LowPart));
  expect(platform::editor_single_instance_name() == native_guard,
         "the shared name matches the logon mutex of earlier releases' editor");
}

// Holds the guard as another process does: a mutex lets its owning thread wait again.
class OtherOwner {
public:
  explicit OtherOwner(std::wstring name)
      : thread_([this, name = std::move(name)] {
          const platform::SingleInstanceGuard owner(name.c_str());
          held_.set_value(owner.state() == platform::SingleInstanceGuard::State::acquired);
          close_.get_future().wait();
        }) {}
  ~OtherOwner() {
    close_.set_value();
    thread_.join();
  }
  OtherOwner(const OtherOwner &) = delete;
  OtherOwner &operator=(const OtherOwner &) = delete;
  [[nodiscard]] bool holds() { return held_.get_future().get(); }

private:
  std::promise<bool> held_;
  std::promise<void> close_;
  std::thread thread_; // last: it uses the promises
};

void second_instance_raises_fltk_window() {
  const auto name = L"Local\\LayerC.LayerE.StartupTest." + std::to_wstring(GetCurrentProcessId());
  using State = platform::SingleInstanceGuard::State;
  OtherOwner first(name);
  const bool held = first.holds();
  platform::SingleInstanceGuard second(name.c_str());
  if (!expect(held && second.state() == State::already_running,
              "a second editor sees the held guard"))
    return;

  WNDCLASSW window_class{};
  window_class.hInstance = GetModuleHandleW(nullptr);
  window_class.lpfnWndProc = DefWindowProcW;
  window_class.lpszClassName = L"LayerC.LayerE.FLTK";
  if (!expect(RegisterClassW(&window_class) != 0, "the FLTK fixture class is registered")) return;
  const HWND window =
      CreateWindowExW(0, window_class.lpszClassName, L"Startup fixture", WS_OVERLAPPEDWINDOW, 0, 0,
                      320, 160, nullptr, nullptr, window_class.hInstance, nullptr);
  if (expect(window != nullptr, "the FLTK top-level fixture is created")) {
    ShowWindow(window, SW_SHOWMINNOACTIVE);
    expect(platform::raise_existing_editor([](DWORD, const wchar_t *) { return false; }) == nullptr,
           "a matching window class alone is insufficient");
    const HWND found =
        platform::raise_existing_editor([](const DWORD process, const wchar_t *image) {
          return process == GetCurrentProcessId() && std::wstring_view(image) == L"layere.exe";
        });
    const auto restore_by = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (IsIconic(window) != FALSE && std::chrono::steady_clock::now() < restore_by) {
      MSG message{};
      while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) DispatchMessageW(&message);
      Sleep(5);
    }
    expect(found == window && IsIconic(window) == FALSE,
           "the shared raiser finds and restores a matching FLTK window");
    expect(
        platform::join_running_editor(
            second,
            [](const DWORD process, const wchar_t *) { return process == GetCurrentProcessId(); },
            std::chrono::milliseconds(0)) == platform::RunningEditor::raised &&
            second.state() == State::already_running,
        "an open editor is raised and keeps its guard");
    DestroyWindow(window);
  }

  // It still shows its window when the second start finds it, and then ends.
  const auto closing_name = name + L".Closing";
  std::promise<HWND> shown;
  std::thread closing([&] {
    const platform::SingleInstanceGuard owner(closing_name.c_str());
    const HWND last =
        CreateWindowExW(0, window_class.lpszClassName, L"Closing fixture", WS_OVERLAPPEDWINDOW, 0,
                        0, 320, 160, nullptr, nullptr, window_class.hInstance, nullptr);
    if (last != nullptr) ShowWindow(last, SW_SHOWNOACTIVATE);
    shown.set_value(last);
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (std::chrono::steady_clock::now() < end) {
      MSG message{};
      while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) DispatchMessageW(&message);
      Sleep(5);
    }
    if (last != nullptr) DestroyWindow(last);
  });
  const bool closing_shown = shown.get_future().get() != nullptr;
  platform::SingleInstanceGuard next(closing_name.c_str());
  expect(
      closing_shown && next.state() == State::already_running &&
          platform::join_running_editor(
              next,
              [](const DWORD process, const wchar_t *) { return process == GetCurrentProcessId(); },
              std::chrono::seconds(3)) == platform::RunningEditor::ended &&
          next.state() == State::acquired,
      "a start that raised an editor in the last moment of its close opens its own");
  closing.join();

  // Its thread never handles a message until it is told to end.
  std::promise<HWND> opened;
  std::promise<void> close;
  std::thread hung([&] {
    const HWND stuck =
        CreateWindowExW(0, window_class.lpszClassName, L"Hung fixture", WS_OVERLAPPEDWINDOW, 0, 0,
                        320, 160, nullptr, nullptr, window_class.hInstance, nullptr);
    if (stuck != nullptr) ShowWindow(stuck, SW_SHOWMINNOACTIVE);
    opened.set_value(stuck);
    close.get_future().wait();
    if (stuck != nullptr) DestroyWindow(stuck);
  });
  const HWND stuck = opened.get_future().get();
  auto raised = std::async(std::launch::async, [] {
    return platform::raise_existing_editor(
        [](const DWORD process, const wchar_t *) { return process == GetCurrentProcessId(); });
  });
  const bool returned = raised.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
  close.set_value();
  hung.join();
  expect(stuck != nullptr && returned && raised.get() == stuck,
         "a minimized editor that hangs does not block the start that raises it");
  UnregisterClassW(window_class.lpszClassName, window_class.hInstance);
}

// The owners run on their own threads: a mutex lets its owning thread wait again.
void second_instance_takes_over_from_a_closing_editor() {
  using State = platform::SingleInstanceGuard::State;
  const auto name = L"Local\\LayerC.LayerE.ClosingTest." + std::to_wstring(GetCurrentProcessId());
  const platform::EditorImageMatch no_window = [](DWORD, const wchar_t *) { return false; };
  std::promise<void> held, close;
  std::thread closing([&] {
    const platform::SingleInstanceGuard owner(name.c_str());
    held.set_value();
    close.get_future().wait();
  });
  held.get_future().wait();
  platform::SingleInstanceGuard next(name.c_str());
  expect(next.state() == State::already_running, "the closing editor still holds the guard");
  expect(platform::join_running_editor(next, no_window, std::chrono::milliseconds(0)) ==
                 platform::RunningEditor::not_found &&
             next.state() == State::already_running,
         "an editor that stays open without a window here is not taken over");
  close.set_value();
  expect(platform::join_running_editor(next, no_window, std::chrono::seconds(3)) ==
                 platform::RunningEditor::ended &&
             next.state() == State::acquired,
         "the next editor starts once the closing one releases the guard");
  closing.join();
  expect(platform::SingleInstanceGuard(name.c_str()).state() == State::already_running,
         "the guard taken over still refuses another editor");

  const auto ended_name = name + L".Ended";
  HANDLE raw_mutex{};
  std::thread([&] { raw_mutex = CreateMutexW(nullptr, TRUE, ended_name.c_str()); }).join();
  const platform::OwnedHandle abandoned(raw_mutex);
  platform::SingleInstanceGuard after_crash(ended_name.c_str());
  expect(abandoned.valid() && after_crash.state() == State::already_running &&
             platform::join_running_editor(after_crash, no_window, std::chrono::seconds(3)) ==
                 platform::RunningEditor::ended,
         "the next editor starts after one that ended without releasing the guard");
}

void taken_guard_decides_the_start() {
  using platform::RunningEditor;
  const auto name =
      L"Local\\LayerC.LayerE.StartDecisionTest." + std::to_wstring(GetCurrentProcessId());
  unsigned joins = 0;
  std::vector<std::string> alerts;
  auto outcome = RunningEditor::raised;
  const auto start = [&](platform::SingleInstanceGuard &guard, const bool smoke) {
    joins = 0;
    alerts.clear();
    return editor::single_instance_exit(
        guard, smoke,
        [&](platform::SingleInstanceGuard &) {
          ++joins;
          return outcome;
        },
        [&](const char *text) { alerts.emplace_back(text); });
  };
  platform::SingleInstanceGuard first(name.c_str());
  expect(!start(first, false) && !start(first, true) && joins == 0 && alerts.empty(),
         "an editor that holds the guard starts without looking for another");
  platform::SingleInstanceGuard second(name.c_str());
  expect(start(second, false) == 0 && joins == 1 && alerts.empty(),
         "a start that raised the open editor ends quietly");
  outcome = RunningEditor::ended;
  expect(!start(second, false) && joins == 1 && alerts.empty(),
         "a start goes on after the closing editor has ended");
  outcome = RunningEditor::not_found;
  expect(start(second, false) == 1 && joins == 1 && alerts.size() == 1 &&
             alerts.front().find("not from this folder") != std::string::npos,
         "a start that finds no window to raise says why and ends");
  expect(start(second, true) == 1 && joins == 0 && alerts.empty(),
         "a smoke start never waits for or raises another editor");
}

void second_instance_raises_replaced_win32_editor() {
  const HWND window =
      CreateWindowExW(0, L"#32770", L"Sample - LayerC Editor", WS_OVERLAPPEDWINDOW, 0, 0, 320, 160,
                      nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!expect(window != nullptr, "the Win32 editor fixture is created")) return;
  expect(platform::raise_existing_editor([](DWORD, const wchar_t *) { return false; }) == nullptr,
         "a Win32 editor from another folder is not raised");
  expect(platform::raise_existing_editor([](const DWORD process, const wchar_t *image) {
           return process == GetCurrentProcessId() && std::wstring_view(image) == L"layere.exe";
         }) == window,
         "a Win32 editor replaced in place is raised");
  expect(!platform::raise_existing_editor(),
         "the production raiser reports that no editor beside this program was found");
  DestroyWindow(window);
}

void recovery_failure_text() {
  const auto message = editor::recover_startup_profiles({});
  expect(
      message ==
          "LayerE could not recover an interrupted profile import (profile store scope rejected). "
          "Resolve the _transactions directory before editing profiles.",
      "startup presents the exact recovery reason and next step");
}

void product_text() {
  expect(editor::editor_product_line() == "Windows editor", "Windows product line");
  expect(editor::editor_window_title() == "LayerE — Windows editor", "empty editor title");
  // The name comes first: a narrow taskbar button cuts the end off.
  const auto loaded = editor::editor_window_title("Sample", false);
  const auto dirty = editor::editor_window_title("Sample", true);
  const auto draft = editor::editor_window_title("Sample", false, true);
  expect(loaded.starts_with("Sample") && loaded.find("LayerE") != std::string::npos &&
             loaded.find('*') == std::string::npos,
         "loaded profile title: " + loaded);
  expect(dirty.find("Sample") <= 2 && dirty.find('*') != std::string::npos,
         "dirty profile title: " + dirty);
  expect(draft.starts_with("Sample (unsaved)"), "new profile title: " + draft);
}

// A clock and scheduler that move only when stepped.
struct SteppedTimer {
  using Clock = editor::SteadyTimeout::Clock;
  static Clock::time_point now() { return now_; }
  static void pass(const Clock::duration time) { now_ += time; }
  static bool add(double, const Fl_Timeout_Handler handler, void *data) {
    handler_ = handler;
    data_ = data;
    return true;
  }
  static void remove(Fl_Timeout_Handler, void *) { handler_ = nullptr; }
  static bool step(const Clock::duration time) {
    pass(time);
    const auto due = std::exchange(handler_, nullptr);
    if (due != nullptr) due(data_);
    return due != nullptr;
  }

private:
  static inline Clock::time_point now_{};
  static inline Fl_Timeout_Handler handler_{};
  static inline void *data_{};
};

// Stands in for LayerD: counts what the editor asks of it at startup.
struct StartedDaemon {
  bool can_start{true};
  SteppedTimer::Clock::duration question_cost{}; // on the stepped clock
  unsigned answers_at{}; // the question that gets the first answer; 0 for none
  unsigned starts{}, questions{};

  editor::DaemonStartup
  startup(const editor::SteadyTimeout::Now now = &editor::SteadyTimeout::Clock::now,
          const editor::SteadyTimeout::Scheduler scheduler = {editor::steady_wake_add,
                                                              editor::steady_wake_remove}) {
    return editor::DaemonStartup(
        [this] {
          ++starts;
          return can_start;
        },
        [this] {
          ++questions;
          SteppedTimer::pass(question_cost);
          return answers_at != 0 && questions >= answers_at;
        },
        now, scheduler);
  }
};

bool watch_ends(const editor::DaemonStartup &startup, const std::chrono::seconds limit) {
  const auto deadline = std::chrono::steady_clock::now() + limit;
  while (startup.waiting() && std::chrono::steady_clock::now() < deadline) (void)Fl::wait(0.02);
  return !startup.waiting();
}

void opening_the_editor_starts_layerd() {
  {
    StartedDaemon daemon{.answers_at = 1};
    auto startup = daemon.startup();
    startup.begin();
    expect(daemon.starts == 0 && daemon.questions == 1 && !startup.waiting(),
           "a LayerD that already answers is not started again");
  }
  {
    StartedDaemon daemon{.can_start = false};
    auto startup = daemon.startup();
    startup.begin();
    expect(daemon.starts == 1 && daemon.questions == 1 && !startup.waiting(),
           "a refused start is not watched");
  }
  {
    StartedDaemon daemon{.answers_at = 3};
    auto startup = daemon.startup();
    startup.begin();
    expect(daemon.starts == 1 && daemon.questions == 1 && startup.waiting(),
           "a started LayerD is watched for its first answer");
    expect(watch_ends(startup, 5s) && daemon.starts == 1 && daemon.questions == 3,
           "the first answer ends the watch, and LayerD was started once");
  }
}

void startup_watch_is_bounded() {
  using Startup = editor::DaemonStartup;
  constexpr auto most = static_cast<unsigned>(Startup::limit / Startup::interval);
  static_assert(most == 40, "ten seconds in steps of 250 ms");
  const auto steps_until_quiet = [](StartedDaemon &daemon) {
    auto startup = daemon.startup(&SteppedTimer::now, {SteppedTimer::add, SteppedTimer::remove});
    startup.begin();
    unsigned steps{};
    while (steps <= most && SteppedTimer::step(Startup::interval)) ++steps;
    expect(!startup.waiting() && daemon.starts == 1, "the watch ends, and LayerD was started once");
    return steps;
  };
  {
    StartedDaemon daemon;
    const auto steps = steps_until_quiet(daemon);
    expect(steps == most && daemon.questions == most + 1,
           "a LayerD that never answers is asked for ten seconds: " +
               std::to_string(daemon.questions));
  }
  {
    // Accepts the connection and never replies: each question runs into its own
    // timeout. 5 x 2.25 s is the first check past the limit.
    StartedDaemon daemon{.question_cost = 2s};
    const auto steps = steps_until_quiet(daemon);
    expect(steps == 5 && daemon.questions == 6,
           "time spent in a question counts against the limit: " +
               std::to_string(daemon.questions));
  }
}

void visual_status_reaches_the_ui_loop() {
  FakeLayerD server(ReplyMode::acknowledge);
  if (!expect(server.start(), "the private fake LayerD pipe is ready")) return;
  std::atomic<unsigned> starts{};
  std::atomic<unsigned> signals{};
  editor::DaemonHub hub(make_environment(server.pipe_name(), starts, signals));
  const auto ui_thread = GetCurrentThreadId();
  std::vector<std::string> received;
  bool on_ui_thread = true;
  const auto becomes = [&](const std::string_view text) {
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (received.empty() || received.back() != text) {
      if (std::chrono::steady_clock::now() >= deadline) return false;
      (void)Fl::wait(0.02);
    }
    return true;
  };
  {
    const editor::WindowsVisualStatusListener listener(hub, [&](std::string text) {
      on_ui_thread = on_ui_thread && GetCurrentThreadId() == ui_thread;
      received.push_back(std::move(text));
    });
    expect(listener.usable() && becomes(""), "the listener reports the unknown state at the start");
    expect(hub.status().running && becomes(FakeLayerD::greeting_visual_status),
           "LayerD's greeting state reaches the UI loop");
    constexpr auto lost = "Visual recognition: capture unavailable";
    expect(server.push_visual_status(lost) && becomes(lost),
           "a change LayerD pushes reaches the UI loop without a request");
    expect(on_ui_thread, "the listener runs only on the UI thread");
  }
  const auto count = received.size();
  constexpr auto active = "Visual recognition: WGC active";
  expect(server.push_visual_status(active), "LayerD pushes after the listener is gone");
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (hub.visual_status() != active && std::chrono::steady_clock::now() < deadline)
    (void)Fl::wait(0.02);
  (void)Fl::wait(0.02);
  expect(hub.visual_status() == active && received.size() == count,
         "a removed listener hears nothing");
  hub.shutdown();
}

// Runs the real startup and message loop on a private store and settings key.
void editor_returns_to_its_stored_place() {
  const layerc::test::TempDirectory directory("layerc-editor-startup");
  struct SettingsKey {
    const std::wstring name =
        L"Software\\LayerC.StartupTest." + std::to_wstring(GetCurrentProcessId());
    ~SettingsKey() { (void)RegDeleteTreeW(HKEY_CURRENT_USER, name.c_str()); }
  } const key;
  const layerc::test::ScopedEnvironment profiles("LAYERC_PROFILE_DIR", directory.path());
  const layerc::test::ScopedEnvironment settings("LAYERC_SETTINGS_KEY",
                                                 std::filesystem::path(key.name));
  if (!expect(profiles.applied() && settings.applied(), "the store and settings are private"))
    return;
  fl_open_display(); // sets the DPI awareness the places below are measured in
  RECT work{};
  if (!expect(SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) != FALSE, "read the work area"))
    return;

  // As large as the screen and partly off it. The borders come on top, so the
  // window is never narrower than the editor's minimum on a small screen. The
  // editor never stores the minimized state here, so reading a normal one back
  // proves that it wrote.
  const int borders = 2 * (GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER));
  WINDOWPLACEMENT stored{};
  stored.length = sizeof(stored);
  stored.showCmd = SW_SHOWMINIMIZED;
  stored.rcNormalPosition = {-40, 30, work.right - work.left + borders - 40,
                             work.bottom - work.top + 30};
  constexpr std::wstring_view value = L"EditorWindowPlacement";
  if (!expect(platform::write_layerc_registry_binary(value, std::as_bytes(std::span(&stored, 1)))
                      .error == 0,
              "store a place for the editor"))
    return;
  expect(editor::run_windows_editor(GetModuleHandleW(nullptr), L"--smoke") == 0,
         "the editor opens and closes");
  const auto after = platform::read_layerc_registry_binary(value, sizeof(WINDOWPLACEMENT));
  WINDOWPLACEMENT closed{};
  if (!expect(after.value && after.value->size() == sizeof(closed), "the editor stores its place"))
    return;
  std::memcpy(&closed, after.value->data(), sizeof(closed));
  const auto &place = closed.rcNormalPosition;
  expect(closed.showCmd == SW_SHOWNORMAL && EqualRect(&place, &stored.rcNormalPosition) != FALSE,
         "the editor opens where it was left, even partly off the screen: " +
             std::to_string(place.left) + "," + std::to_string(place.top) + " " +
             std::to_string(place.right - place.left) + "x" +
             std::to_string(place.bottom - place.top) + ", state " +
             std::to_string(closed.showCmd));
}

// A first launch has the shared opening size, or the work area if smaller.
void first_launch_has_the_opening_size() {
  Fl_Double_Window window(400, 300, "First size fixture");
  window.end();
  window.resizable(window);
  window.show();
  Fl::check();
  const HWND handle = fl_xid(&window);
  if (!expect(handle != nullptr, "map the first size fixture")) return;
  editor::fit_initial_window(window);
  Fl::check();
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  RECT outer{}, client{};
  if (!expect(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor) &&
                  GetWindowRect(handle, &outer) && GetClientRect(handle, &client),
              "read the first size"))
    return;
  const auto opening = editor::main_opening_size();
  const float scale = Fl::screen_scale(window.screen_num());
  const auto check = [&](const char *side, const long shown, const long whole, const long work,
                         const int wanted) {
    const long pixels = std::lround(static_cast<float>(wanted) * scale);
    expect(whole <= work && (shown == pixels || whole == work),
           std::string("the first ") + side + " is the opening size or the work area: " +
               std::to_string(shown) + " of " + std::to_string(pixels));
  };
  check("width", client.right, outer.right - outer.left, monitor.rcWork.right - monitor.rcWork.left,
        opening.w);
  check("height", client.bottom, outer.bottom - outer.top,
        monitor.rcWork.bottom - monitor.rcWork.top, opening.h);
  window.hide();
}
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(shared_guard_name),
                 LAYERC_TEST_CASE(visual_status_reaches_the_ui_loop),
                 LAYERC_TEST_CASE(second_instance_raises_fltk_window),
                 LAYERC_TEST_CASE(second_instance_takes_over_from_a_closing_editor),
                 LAYERC_TEST_CASE(taken_guard_decides_the_start),
                 LAYERC_TEST_CASE(second_instance_raises_replaced_win32_editor),
                 LAYERC_TEST_CASE(recovery_failure_text), LAYERC_TEST_CASE(product_text),
                 LAYERC_TEST_CASE(opening_the_editor_starts_layerd),
                 LAYERC_TEST_CASE(startup_watch_is_bounded),
                 LAYERC_TEST_CASE(editor_returns_to_its_stored_place),
                 LAYERC_TEST_CASE(first_launch_has_the_opening_size))
