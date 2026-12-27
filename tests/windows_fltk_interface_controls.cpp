#include "a11y/fltk_semantics.hpp"
#include "editor_app.hpp"
#include "editor_menus.hpp"
#include "editor_popup.hpp"
#include "editor_style.hpp"
#include "linux_editor_test_access.hpp"
#include "platform/editor_options.hpp"
#include "platform/win32/window_settings.hpp"
#include "layerc/platform/settings_store.hpp"
#include "test_support.hpp"

#include <FL/Fl_Input.H>
#include <FL/Fl_Tooltip.H>
#include <FL/platform.H>
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

namespace editor = layerc::editor;
namespace platform = layerc::platform;
using layerc::test::expect;

namespace {

class ControlsFixture {
public:
  ControlsFixture()
      : key_(L"Software\\LayerC.FltkControlsTests." + std::to_wstring(GetCurrentProcessId()) +
             L"." + std::to_wstring(GetTickCount64()) + L"." + std::to_wstring(++sequence_)),
        settings_("LAYERC_SETTINGS_KEY", std::filesystem::path(key_)),
        profiles_("LAYERC_PROFILE_DIR", directory_.path()) {}
  ~ControlsFixture() {
    const auto removed = RegDeleteTreeW(HKEY_CURRENT_USER, key_.c_str());
    expect(removed == ERROR_SUCCESS || removed == ERROR_FILE_NOT_FOUND, "remove fixture key");
  }
  [[nodiscard]] bool ready() const { return settings_.applied() && profiles_.applied(); }

private:
  static inline unsigned sequence_{};
  std::wstring key_;
  layerc::test::TempDirectory directory_{"LayerC-FltkControlsTests"};
  layerc::test::ScopedEnvironment settings_, profiles_;
};

Fl_Widget *find_widget(Fl_Group &root, const std::string_view label) {
  for (int i = 0; i < root.children(); ++i) {
    auto *widget = root.child(i);
    if (widget->label() && label == widget->label()) return widget;
    if (auto *group = widget->as_group())
      if (auto *match = find_widget(*group, label)) return match;
  }
  return nullptr;
}

int handle_event(Fl_Widget &widget, const int event, const int key = 0, const int modifiers = 0,
                 const int dy = 0) {
  const int prior_key = Fl::e_keysym, prior_state = Fl::e_state, prior_dy = Fl::e_dy;
  Fl::e_keysym = key;
  Fl::e_state = modifiers;
  Fl::e_dy = dy;
  const int handled = widget.handle(event);
  Fl::e_keysym = prior_key;
  Fl::e_state = prior_state;
  Fl::e_dy = prior_dy;
  return handled;
}

// Sends a key as Windows does, and says whether Windows answered it with its own
// menu mode or context menu. The mode would wait for input, so a timer ends it.
// `within` is a letter pressed and released while `key` is down, as in Alt+A.
bool native_menu_answers(const HWND window, const bool system_key, const WPARAM key,
                         const bool shift, const WPARAM within = 0) {
  static bool answered;
  answered = false;
  const HHOOK hook = SetWindowsHookExW(
      WH_CALLWNDPROC,
      [](const int code, const WPARAM wparam, const LPARAM lparam) {
        const auto &sent = *reinterpret_cast<const CWPSTRUCT *>(lparam);
        if (code >= 0 && (sent.message == WM_ENTERMENULOOP || sent.message == WM_CONTEXTMENU ||
                          (sent.message == WM_SYSCOMMAND && (sent.wParam & 0xFFF0) == SC_KEYMENU)))
          answered = true;
        return CallNextHookEx(nullptr, code, wparam, lparam);
      },
      nullptr, GetCurrentThreadId());
  if (!expect(hook != nullptr, "watch the messages Windows sends")) return true;
  const UINT_PTR timer = SetTimer(nullptr, 0, 50, [](HWND, UINT, UINT_PTR, DWORD) { EndMenu(); });
  BYTE before[256]{}, keys[256]{};
  (void)GetKeyboardState(before);
  std::ranges::copy(before, keys);
  keys[VK_SHIFT] = shift ? 0x80 : 0;
  (void)SetKeyboardState(keys);
  // Windows and FLTK both read from this bit that Alt is down.
  constexpr LPARAM alt_down = 0x20000000;
  const LPARAM scan =
      static_cast<LPARAM>(MapVirtualKeyW(static_cast<UINT>(key), MAPVK_VK_TO_VSC)) << 16 | 1;
  SendMessageW(window, system_key ? WM_SYSKEYDOWN : WM_KEYDOWN, key,
               key == VK_MENU ? scan | alt_down : scan);
  if (within != 0) {
    const LPARAM inner =
        static_cast<LPARAM>(MapVirtualKeyW(static_cast<UINT>(within), MAPVK_VK_TO_VSC)) << 16 |
        alt_down | 1;
    keys[key] = keys[within] = 0x80;
    (void)SetKeyboardState(keys);
    // TranslateMessage() has queued the character when the key arrives.
    PostMessageW(window, WM_SYSCHAR, within - 'A' + 'a', inner);
    SendMessageW(window, WM_SYSKEYDOWN, within, inner);
    keys[within] = 0;
    (void)SetKeyboardState(keys);
    SendMessageW(window, WM_SYSKEYUP, within, inner | static_cast<LPARAM>(0xC0000000));
    keys[key] = 0;
    (void)SetKeyboardState(keys);
  }
  SendMessageW(window, system_key ? WM_SYSKEYUP : WM_KEYUP, key,
               scan | static_cast<LPARAM>(0xC0000000));
  (void)SetKeyboardState(before);
  KillTimer(nullptr, timer);
  UnhookWindowsHookEx(hook);
  return answered;
}

bool switch_to(editor::EditorApp &app, Fl_Group *const page) {
  if (!expect(page, "editor page")) return false;
  editor::EditorAppTestAccess::show_page(app, page);
  return true;
}

} // namespace

void editor_tooltips_keys_and_menu() {
  const ControlsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  editor::install_editor_style();
  editor::EditorApp app;
  app.build();
  auto &window = *app.main_window();
  const std::array tips{
      std::pair{"+", "New profile (Ctrl+N)"},
      std::pair{"−", "Delete profile"},
      std::pair{"&Application", "No application chosen yet. Type app.exe, Browse, or choose a "
                                "running app."},
      std::pair{"Capture &key", "Press the key or chord that starts this cooldown"},
      std::pair{"&HID...", "Bind a control on a generic HID device"},
      std::pair{"&Position on window", "Place the bars directly on the running game window"},
      std::pair{"Duration (seconds)", "Up / Down or the mouse wheel step 0.1 s (Shift: 1 s)"},
      std::pair{"Bar width", "Up / Down or the mouse wheel step 1 px (Shift: 10 px)"},
      std::pair{"Bar height", "Up / Down or the mouse wheel step 1 px (Shift: 10 px)"},
      std::pair{"Local panel preview",
                "Drag the selected bar. Arrow keys nudge it one target pixel (Shift: ten)."},
  };
  for (const auto &[label, tip] : tips) {
    auto *widget = find_widget(window, label);
    // The capture note under the button joins its tooltip in the description,
    // and a tooltip that only repeats the spoken name is not read twice.
    const auto described =
        std::string_view(label) == "Capture &key"
            ? std::string(tip) + ". Capture reads only events in its focused editor dialog."
        : std::string_view(label) == "−" ? std::string()
                                         : std::string(tip);
    expect(widget && widget->tooltip() && std::string_view(widget->tooltip()) == tip &&
               editor::a11y::description({widget, editor::a11y::TargetKind::widget}) == described,
           label);
  }
  const auto keys = editor::editor_list_shortcuts();
  const auto help = editor::shortcut_help();
  expect(keys.size() == 4 && keys[0].shortcut == FL_Delete && keys[1].shortcut == FL_Delete &&
             keys[2].shortcut == (FL_SHIFT | (FL_F + 10)) && keys[3].shortcut == FL_Menu,
         "registry scopes both Delete commands and both context-menu keys");
  for (const auto &key : keys)
    expect(std::ranges::any_of(help,
                               [&](const auto &row) {
                                 return row.group == editor::ShortcutGroup::list &&
                                        row.keys == key.keys && row.action == key.label;
                               }),
           "keyboard help includes the scoped shortcut and its action");
  auto *bar = dynamic_cast<Fl_Menu_Bar *>(window.child(0));
  if (!expect(bar, "main menu bar")) return;
  expect(!bar->find_item("&View") && bar->find_item("&Tools/&Options...") &&
             !bar->find_item("&Tools/A&ppearance...") && !bar->find_item("&Tools/LayerD &status"),
         "Options replaces the scattered settings and silent status command");
  const editor::WindowsTextScaleShortcuts shortcuts(
      [&](auto kind, auto text) { app.report(kind, std::move(text)); });
  editor::select_editor_text_scale(90);
  expect(editor::current_editor_text_scale() == 90 &&
             platform::read_editor_text_scale().value == 90,
         "the smaller text size persists on Windows");
  editor::select_editor_text_scale(100);
  app.show();
  app.command(editor::EditorCommand::new_profile);
  auto *profiles =
      dynamic_cast<editor::ContextBrowser *>(editor::EditorAppTestAccess::profiles(app));
  auto *name = dynamic_cast<Fl_Input *>(find_widget(window, "Profile name"));
  if (!expect(profiles && name, "profile list and name edit")) return;
  name->take_focus();
  expect(handle_event(*profiles, FL_KEYDOWN, FL_Delete) == 0,
         "Delete does not dispatch from a focused field");
  profiles->take_focus();
  for (const auto &[key, mods] : {std::pair{FL_F + 10, FL_SHIFT}, std::pair{FL_Menu, 0}}) {
    bool opened{};
    const auto close_popup = +[](void *data) {
      *static_cast<bool *>(data) = editor::popup_owner() != nullptr;
      if (auto *popup = Fl::grab()) (void)handle_event(*popup, FL_KEYDOWN, FL_Escape);
    };
    Fl::add_timeout(0.0, close_popup, &opened);
    const int handled = handle_event(*profiles, FL_KEYDOWN, key, mods);
    Fl::remove_timeout(close_popup, &opened);
    expect(handled && opened, "focused list opens its existing context popup from the keyboard");
  }
  name->take_focus();
  Fl::check();
  expect(!native_menu_answers(fl_xid(&window), true, VK_F10, true) && Fl::focus() == name &&
             !Fl::grab(),
         "Shift+F10 in a text field starts no menu mode that would swallow the next keys");
  expect(!native_menu_answers(fl_xid(&window), false, VK_APPS, false) && Fl::focus() == name &&
             !Fl::grab(),
         "neither does the Menu key");
  // Proof that these messages do start the menu mode where nothing takes them.
  if (const HWND plain = CreateWindowExW(0, L"STATIC", L"plain", WS_OVERLAPPEDWINDOW, 0, 0, 200, 80,
                                         nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
      expect(plain != nullptr, "create a window without key handling")) {
    ShowWindow(plain, SW_SHOWNOACTIVATE);
    expect(native_menu_answers(plain, true, VK_MENU, false),
           "Windows answers Alt alone with its menu mode");
    expect(native_menu_answers(plain, true, VK_F10, false),
           "Windows answers F10 with its menu mode");
    DestroyWindow(plain);
  }
  // A guard only: this also held before the editor took the release of Alt.
  expect(!native_menu_answers(fl_xid(&window), true, VK_MENU, false, 'A'),
         "Alt with an access key starts no menu mode when Alt is released");
  expect(Fl::focus() == find_widget(window, "&Application"), "Alt+A moves to Application");
  {
    Fl_Window dialog(240, 80, "Dialog");
    Fl_Input field(10, 10, 200, 30);
    dialog.end();
    dialog.set_modal();
    dialog.show();
    for (int pass = 0; pass < 10; ++pass) Fl::wait(0.01);
    field.take_focus();
    expect(!native_menu_answers(fl_xid(&dialog), true, VK_MENU, false) && Fl::focus() == &field,
           "Alt alone in a dialog starts no menu mode that would swallow the next key");
    dialog.hide();
  }
  window.hide();
}

void stepped_fields_and_preview_nudge() {
  const ControlsFixture fixture;
  if (!expect(fixture.ready(), "isolate registry and profile store")) return;
  editor::EditorApp app;
  app.build();
  app.show();
  app.command(editor::EditorCommand::new_profile);
  auto &window = *app.main_window();
  auto *application = dynamic_cast<Fl_Input *>(find_widget(window, "&Application"));
  if (!expect(application, "draft executable field")) return;
  application->value("fixture.exe");
  application->do_callback();
  auto *field = dynamic_cast<Fl_Input *>(find_widget(window, "Duration (seconds)"));
  auto *width = dynamic_cast<Fl_Input *>(find_widget(window, "Bar width"));
  auto *height = dynamic_cast<Fl_Input *>(find_widget(window, "Bar height"));
  auto *preview = find_widget(window, "Local panel preview");
  if (!expect(field && width && height && preview, "Windows editor has all four controls")) return;
  if (!switch_to(app, editor::EditorAppTestAccess::cooldown_tab(app)) ||
      !expect(field->visible_r(), "valid draft can switch to Cooldowns"))
    return;
  using namespace std::chrono_literals;
  const auto duration = [&] { return app.session.document().profile().cooldowns.front().duration; };
  const auto bar = [&] { return app.session.document().profile().panels.front(); };
  field->take_focus();
  expect(duration() == 5s && handle_event(*field, FL_KEYDOWN, FL_Up) && duration() == 5100ms,
         "Duration Up steps 0.1 seconds through the profile edit");
  expect(handle_event(*field, FL_KEYDOWN, FL_Down, FL_SHIFT) && duration() == 4100ms,
         "Duration Shift+Down steps one second");
  expect(handle_event(*field, FL_MOUSEWHEEL, 0, 0, -1) && duration() == 4200ms,
         "wheel steps the focused Duration");
  app.command(editor::EditorCommand::undo);
  expect(duration() == 4100ms, "each numeric step creates one undo entry");
  field->value("0.1");
  field->do_callback();
  expect(handle_event(*field, FL_KEYDOWN, FL_Down) && duration() == 100ms,
         "Duration clamps at the lower bound");
  if (!switch_to(app, editor::EditorAppTestAccess::panel_tab(app)) ||
      !expect(width->visible_r(), "valid draft can switch to Panels"))
    return;
  const auto prior = bar();
  width->take_focus();
  (void)handle_event(*width, FL_KEYDOWN, FL_Right);
  expect(bar().bar.width == prior.bar.width,
         "horizontal arrows remain text keys in the number field");
  expect(handle_event(*width, FL_KEYDOWN, FL_Up) && bar().bar.width == prior.bar.width + 1,
         "bar width steps one pixel");
  height->take_focus();
  expect(handle_event(*height, FL_MOUSEWHEEL, 0, 0, 1) && bar().bar.height == prior.bar.height - 1,
         "bar height steps one pixel with the wheel");
  height->value(std::to_string(layerc::core::max_bar_height).c_str());
  height->do_callback();
  expect(handle_event(*height, FL_KEYDOWN, FL_Up) &&
             bar().bar.height == layerc::core::max_bar_height,
         "bar height clamps at the upper bound");
  // The preview corner shows only from `win-preview-from` wide; a narrower
  // window hides it (zero width), so widen the window before nudging. The
  // editor keeps itself inside the work area, so on a small runner display
  // (1024 x 768) lower the screen scale until 1400 x 900 logical pixels fit.
  struct ScaleRestore {
    int screen;
    float scale;
    ~ScaleRestore() { Fl::screen_scale(screen, scale); }
  } restore{window.screen_num(), Fl::screen_scale(window.screen_num())};
  int work_x{}, work_y{}, work_w{}, work_h{};
  Fl::screen_work_area(work_x, work_y, work_w, work_h, restore.screen);
  const float fit =
      std::min(static_cast<float>(work_w) / 1500.0F, static_cast<float>(work_h) / 1000.0F);
  if (fit < 1.0F) {
    Fl::screen_scale(restore.screen, restore.scale * fit);
    Fl::check();
  }
  window.resize(window.x(), window.y(), std::max(window.w(), 1400), std::max(window.h(), 900));
  Fl::check();
  if (!expect(preview->visible_r() && preview->w() > 0 && preview->h() > 0,
              "a wide window shows the preview corner"))
    return;
  expect(preview->take_focus(), "preview can take keyboard focus on Windows");
  const auto before = bar();
  expect(handle_event(*preview, FL_KEYDOWN, FL_Right) &&
             std::abs(bar().anchor_x - before.anchor_x - 1.0 / 1920) < 1e-9,
         "preview Right nudges one target pixel");
  expect(handle_event(*preview, FL_KEYDOWN, FL_Up, FL_SHIFT) &&
             std::abs(bar().anchor_y - before.anchor_y + 10.0 / 1080) < 1e-9,
         "preview Shift+Up nudges ten target pixels");
  app.command(editor::EditorCommand::undo);
  expect(std::abs(bar().anchor_x - before.anchor_x - 1.0 / 1920) < 1e-9 &&
             bar().anchor_y == before.anchor_y,
         "only the last nudge is undone");
  auto *anchor = dynamic_cast<Fl_Input *>(find_widget(window, "X (0–1)"));
  if (!expect(anchor, "panel X anchor field")) return;
  anchor->value("1");
  anchor->do_callback();
  expect(handle_event(*preview, FL_KEYDOWN, FL_Right, FL_SHIFT) && bar().anchor_x == 1.0,
         "preview nudge clamps at the target edge");
  window.hide();
}

void show_evidence_tooltip(void *) {
  if (auto *window = Fl::first_window())
    if (auto *widget = find_widget(*window, "+"))
      Fl_Tooltip::enter_area(widget, 0, 0, widget->w(), widget->h(), widget->tooltip());
}
