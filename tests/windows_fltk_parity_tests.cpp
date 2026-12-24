// The main window's stored place and the system line in About. HKEY_CURRENT_USER
// points at a private volatile key while a case runs.
#include "platform/product_text.hpp"
#include "platform/win32/window_placement.hpp"
#include "test_support.hpp"
#include "layerc/platform/settings_store.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <windows.h>

namespace {
namespace editor = layerc::editor;
namespace platform = layerc::platform;
using layerc::test::expect;

class PrivateRegistry final {
public:
  PrivateRegistry() {
    if (!settings_.applied() || !create(HKEY_CURRENT_USER, name_.c_str(), key_)) return;
    // A volatile key takes only volatile children, and the settings store asks
    // for a lasting one, so its key has to exist already.
    HKEY software{}, settings{};
    const bool created = create(key_, L"Software", software) &&
                         create(software, L"LayerC", settings);
    if (settings) RegCloseKey(settings);
    if (software) RegCloseKey(software);
    redirected_ = created && RegOverridePredefKey(HKEY_CURRENT_USER, key_) == ERROR_SUCCESS;
  }
  ~PrivateRegistry() {
    if (redirected_)
      expect(RegOverridePredefKey(HKEY_CURRENT_USER, nullptr) == ERROR_SUCCESS,
             "HKEY_CURRENT_USER is the user's again");
    if (!key_) return;
    RegCloseKey(key_);
    expect(RegDeleteTreeW(HKEY_CURRENT_USER, name_.c_str()) == ERROR_SUCCESS,
           "the private registry key is deleted");
  }
  PrivateRegistry(const PrivateRegistry &) = delete;
  PrivateRegistry &operator=(const PrivateRegistry &) = delete;

  // No case may store anything unless this holds.
  [[nodiscard]] bool ready() const {
    return expect(redirected_, "the registry is redirected to a private key");
  }

private:
  static bool create(const HKEY parent, const wchar_t *name, HKEY &key) {
    return RegCreateKeyExW(parent, name, 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr,
                           &key, nullptr) == ERROR_SUCCESS;
  }
  const std::wstring name_ = L"Software\\LayerCTests-" + std::to_wstring(GetCurrentProcessId());
  const layerc::test::ScopedEnvironment settings_{"LAYERC_SETTINGS_KEY", std::nullopt};
  HKEY key_{};
  bool redirected_{};
};

class TestWindow final {
public:
  TestWindow(const int x, const int y, const int width, const int height) {
    static const ATOM window_class = [] {
      WNDCLASSW value{};
      value.hInstance = GetModuleHandleW(nullptr);
      value.lpfnWndProc = DefWindowProcW;
      value.lpszClassName = L"LayerC.ParityTests";
      return RegisterClassW(&value);
    }();
    if (window_class != 0)
      window_ = CreateWindowExW(0, L"LayerC.ParityTests", L"Placement fixture", WS_OVERLAPPEDWINDOW,
                                x, y, width, height, nullptr, nullptr, GetModuleHandleW(nullptr),
                                nullptr);
    expect(window_ != nullptr, "create a plain test window");
  }
  ~TestWindow() {
    if (window_) DestroyWindow(window_);
  }
  TestWindow(const TestWindow &) = delete;
  TestWindow &operator=(const TestWindow &) = delete;

  [[nodiscard]] HWND get() const { return window_; }
  [[nodiscard]] WINDOWPLACEMENT placement() const {
    WINDOWPLACEMENT value{};
    value.length = sizeof(value);
    expect(GetWindowPlacement(window_, &value) != FALSE, "read the test window's place");
    return value;
  }

private:
  HWND window_{};
};

bool same_place(const WINDOWPLACEMENT &left, const WINDOWPLACEMENT &right) {
  return EqualRect(&left.rcNormalPosition, &right.rcNormalPosition) != FALSE;
}

bool store(const std::span<const std::byte> bytes) {
  return expect(platform::write_layerc_registry_binary(L"EditorWindowPlacement", bytes).error == 0,
                "store the test data in the private key");
}

// Restoring must refuse what is stored and leave a hidden window as it was.
void expect_refused(const std::string_view reason) {
  const TestWindow window(120, 130, 500, 300);
  const auto before = window.placement();
  const bool restored = editor::restore_window_placement(window.get());
  expect(!restored && same_place(window.placement(), before) &&
             IsWindowVisible(window.get()) == FALSE,
         reason);
}

void place_round_trip() {
  const PrivateRegistry registry;
  if (!registry.ready()) return;
  const TestWindow source(60, 70, 640, 400);
  ShowWindow(source.get(), SW_SHOWNOACTIVATE);
  editor::save_window_placement(source.get());
  const TestWindow target(200, 180, 420, 300);
  expect(!same_place(target.placement(), source.placement()), "the windows start apart");
  expect(editor::restore_window_placement(target.get()) &&
             same_place(target.placement(), source.placement()) &&
             IsZoomed(target.get()) == FALSE && IsWindowVisible(target.get()) != FALSE,
         "the next window opens where the last one closed");
}

void maximized_round_trip() {
  const PrivateRegistry registry;
  if (!registry.ready()) return;
  const TestWindow source(60, 70, 640, 400);
  ShowWindow(source.get(), SW_SHOWMAXIMIZED);
  editor::save_window_placement(source.get());
  const TestWindow target(200, 180, 420, 300);
  expect(editor::restore_window_placement(target.get()) && IsZoomed(target.get()) != FALSE &&
             same_place(target.placement(), source.placement()),
         "a maximized window opens maximized and keeps its normal place");
}

void minimized_windows() {
  const PrivateRegistry registry;
  if (!registry.ready()) return;
  const TestWindow source(60, 70, 640, 400);
  ShowWindow(source.get(), SW_SHOWNOACTIVATE);
  editor::save_window_placement(source.get());
  const TestWindow started_minimized(200, 180, 420, 300);
  ShowWindow(started_minimized.get(), SW_SHOWMINNOACTIVE);
  expect(editor::restore_window_placement(started_minimized.get()) &&
             IsIconic(started_minimized.get()) != FALSE &&
             same_place(started_minimized.placement(), source.placement()),
         "a window started minimized stays minimized and takes the stored place");

  ShowWindow(source.get(), SW_SHOWMINNOACTIVE);
  editor::save_window_placement(source.get());
  const TestWindow next(200, 180, 420, 300);
  expect(editor::restore_window_placement(next.get()) && IsIconic(next.get()) == FALSE &&
             same_place(next.placement(), source.placement()),
         "closing a minimized window does not make the next one start minimized");

  ShowWindow(source.get(), SW_SHOWMAXIMIZED);
  editor::save_window_placement(source.get());
  const TestWindow maximized(200, 180, 420, 300);
  ShowWindow(maximized.get(), SW_SHOWMINNOACTIVE);
  const bool restored = editor::restore_window_placement(maximized.get());
  const bool stayed = IsIconic(maximized.get()) != FALSE;
  ShowWindow(maximized.get(), SW_RESTORE);
  expect(restored && stayed && IsZoomed(maximized.get()) != FALSE,
         "a window started minimized restores to the stored maximized state");
}

void nothing_stored() {
  const PrivateRegistry registry;
  if (!registry.ready()) return;
  expect_refused("with nothing stored the window is left alone");
}

void unusable_data() {
  const PrivateRegistry registry;
  if (!registry.ready()) return;
  std::array<std::byte, sizeof(WINDOWPLACEMENT) + 4> bytes{};
  bytes.fill(std::byte{0xAB});
  const std::span<const std::byte> all(bytes);
  if (store(all.first(sizeof(WINDOWPLACEMENT)))) expect_refused("garbage of the right size is refused");

  const TestWindow source(60, 70, 640, 400);
  const auto valid = source.placement();
  const auto valid_bytes = std::as_bytes(std::span(&valid, 1));
  std::ranges::copy(valid_bytes, bytes.begin());
  if (store(all.first(5))) expect_refused("data that is too short is refused");
  if (store(all)) expect_refused("data that is too long is refused");
}

void place_off_every_monitor() {
  const PrivateRegistry registry;
  if (!registry.ready()) return;
  const TestWindow source(60, 70, 640, 400);
  auto placement = source.placement();
  placement.showCmd = SW_SHOWNORMAL;
  placement.rcNormalPosition = {-60000, -60000, -59000, -59500};
  if (store(std::as_bytes(std::span(&placement, 1))))
    expect_refused("a place on no current monitor is refused");
}

void system_details() {
  // Windows 10 and 11 both report 10.0; an unmanifested query would say 6.2.
  constexpr std::string_view prefix = "Windows 10.0 build ";
  const auto details = editor::editor_system_details();
  const auto build = details.starts_with(prefix) ? details.substr(prefix.size()) : std::string{};
  expect(!build.empty() && build.front() != '0' && std::ranges::all_of(build, [](const char digit) {
           return digit >= '0' && digit <= '9';
         }),
         "the system line names the real Windows version and build: " + details);
}
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(place_round_trip),
                 LAYERC_TEST_CASE(maximized_round_trip),
                 LAYERC_TEST_CASE(minimized_windows),
                 LAYERC_TEST_CASE(nothing_stored),
                 LAYERC_TEST_CASE(unusable_data),
                 LAYERC_TEST_CASE(place_off_every_monitor),
                 LAYERC_TEST_CASE(system_details))
