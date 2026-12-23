#include "platform/product_text.hpp"
#include "platform/win32/startup.hpp"
#include "platform/win32/visual_status_listener.hpp"
#include "layerc/platform/editor_instance.hpp"
#include "layerc/platform/win32_handle.hpp"
#include "windows_fltk_daemon_link_fixture.hpp"

#include <FL/Fl.H>

#include <cwchar>
#include <iterator>
#include <string_view>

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
  if (!expect(GetTokenInformation(token.get(), TokenStatistics, &statistics,
                                  sizeof(statistics), &required) != FALSE,
              "can read the current logon ID"))
    return;
  wchar_t native_guard[96]{};
  std::swprintf(native_guard, std::size(native_guard),
                L"Local\\LayerC.LayerE.%08lX%08lX.v1",
                static_cast<unsigned long>(statistics.AuthenticationId.HighPart),
                static_cast<unsigned long>(statistics.AuthenticationId.LowPart));
  expect(platform::editor_single_instance_name() == native_guard,
         "the shared name matches the existing Win32 editor's logon mutex");
}

void second_instance_raises_fltk_window() {
  const auto name = L"Local\\LayerC.LayerE.StartupTest." +
                    std::to_wstring(GetCurrentProcessId());
  using State = platform::SingleInstanceGuard::State;
  const platform::SingleInstanceGuard first(name.c_str()), second(name.c_str());
  if (!expect(first.state() == State::acquired &&
              second.state() == State::already_running,
              "a second editor sees the held guard"))
    return;

  WNDCLASSW window_class{};
  window_class.hInstance = GetModuleHandleW(nullptr);
  window_class.lpfnWndProc = DefWindowProcW;
  window_class.lpszClassName = L"LayerC.LayerE.FLTK";
  if (!expect(RegisterClassW(&window_class) != 0, "the FLTK fixture class is registered"))
    return;
  const HWND window = CreateWindowExW(
      0, window_class.lpszClassName, L"Startup fixture", WS_OVERLAPPEDWINDOW,
      0, 0, 320, 160, nullptr, nullptr, window_class.hInstance, nullptr);
  if (expect(window != nullptr, "the FLTK top-level fixture is created")) {
    ShowWindow(window, SW_SHOWMINNOACTIVE);
    expect(platform::raise_existing_editor(
               [](DWORD, const wchar_t *) { return false; }) == nullptr,
           "a matching window class alone is insufficient");
    const HWND found = platform::raise_existing_editor(
        [](const DWORD process, const wchar_t *image) {
          return process == GetCurrentProcessId() && std::wstring_view(image) == L"layere.exe";
        });
    expect(found == window && IsIconic(window) == FALSE,
           "the shared raiser finds and restores a matching FLTK window");
    DestroyWindow(window);
  }
  UnregisterClassW(window_class.lpszClassName, window_class.hInstance);
}

void second_instance_raises_replaced_win32_editor() {
  const HWND window = CreateWindowExW(0, L"#32770", L"Sample - LayerC Editor", WS_OVERLAPPEDWINDOW,
                                      0, 0, 320, 160, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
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
  expect(message ==
             "LayerE could not recover an interrupted profile import (profile store scope rejected). "
             "Resolve the _transactions directory before editing profiles.",
         "startup presents the exact recovery reason and next step");
}

void product_text() {
  expect(editor::editor_product_line() == "Windows editor", "Windows product line");
  expect(editor::editor_window_title() == "LayerE — Windows editor", "empty editor title");
  expect(editor::editor_window_title("Sample", false) ==
             "LayerE — Windows editor — Sample", "loaded profile title");
  expect(editor::editor_window_title("Sample", true) ==
             "LayerE — Windows editor — Sample *", "dirty profile title");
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
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(shared_guard_name),
                 LAYERC_TEST_CASE(visual_status_reaches_the_ui_loop),
                 LAYERC_TEST_CASE(second_instance_raises_fltk_window),
                 LAYERC_TEST_CASE(second_instance_raises_replaced_win32_editor),
                 LAYERC_TEST_CASE(recovery_failure_text),
                 LAYERC_TEST_CASE(product_text))
