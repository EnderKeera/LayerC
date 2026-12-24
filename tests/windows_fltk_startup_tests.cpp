#include "platform/product_text.hpp"
#include "platform/win32/startup.hpp"
#include "platform/win32/visual_status_listener.hpp"
#include "layerc/platform/editor_instance.hpp"
#include "layerc/platform/settings_store.hpp"
#include "layerc/platform/win32_handle.hpp"
#include "windows_fltk_daemon_link_fixture.hpp"

#include <FL/Fl.H>
#include <FL/platform.H>

#include <cstddef>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <span>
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

// Runs the real startup and message loop on a private store and settings key.
void editor_returns_to_its_stored_place() {
  const layerc::test::TempDirectory directory("layerc-editor-startup");
  struct SettingsKey {
    const std::wstring name = L"Software\\LayerC.StartupTest." + std::to_wstring(GetCurrentProcessId());
    ~SettingsKey() { (void)RegDeleteTreeW(HKEY_CURRENT_USER, name.c_str()); }
  } const key;
  const layerc::test::ScopedEnvironment profiles("LAYERC_PROFILE_DIR", directory.path());
  const layerc::test::ScopedEnvironment settings("LAYERC_SETTINGS_KEY", std::filesystem::path(key.name));
  if (!expect(profiles.applied() && settings.applied(), "the store and settings are private")) return;
  fl_open_display(); // sets the DPI awareness the places below are measured in
  RECT work{};
  if (!expect(SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) != FALSE, "read the work area")) return;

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
  if (!expect(platform::write_layerc_registry_binary(value, std::as_bytes(std::span(&stored, 1))).error == 0,
              "store a place for the editor"))
    return;
  expect(editor::run_windows_editor(GetModuleHandleW(nullptr), L"--smoke") == 0,
         "the editor opens and closes");
  const auto after = platform::read_layerc_registry_binary(value, sizeof(WINDOWPLACEMENT));
  WINDOWPLACEMENT closed{};
  if (!expect(after.value && after.value->size() == sizeof(closed), "the editor stores its place")) return;
  std::memcpy(&closed, after.value->data(), sizeof(closed));
  const auto &place = closed.rcNormalPosition;
  expect(closed.showCmd == SW_SHOWNORMAL && EqualRect(&place, &stored.rcNormalPosition) != FALSE,
         "the editor opens where it was left, even partly off the screen: " + std::to_string(place.left) +
             "," + std::to_string(place.top) + " " + std::to_string(place.right - place.left) + "x" +
             std::to_string(place.bottom - place.top) + ", state " + std::to_string(closed.showCmd));
}
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(shared_guard_name),
                 LAYERC_TEST_CASE(visual_status_reaches_the_ui_loop),
                 LAYERC_TEST_CASE(second_instance_raises_fltk_window),
                 LAYERC_TEST_CASE(second_instance_raises_replaced_win32_editor),
                 LAYERC_TEST_CASE(recovery_failure_text),
                 LAYERC_TEST_CASE(product_text),
                 LAYERC_TEST_CASE(editor_returns_to_its_stored_place))
