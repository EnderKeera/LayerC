#pragma once

#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "editor_color.hpp"
#include "editor_style.hpp"
#include "linux_editor_test_access.hpp"
#include "options_window.hpp"
#include "platform/contrast.hpp"
#include "platform/win32/daemon_hub.hpp"
#include "platform/win32/desktop_listener.hpp"
#include "platform/win32/settings_store.hpp"
#include "platform/win32/startup.hpp"
#include "platform/win32/window_chrome.hpp"
#include "platform/win32/window_settings.hpp"
#include "layerc/platform/native_theme.hpp"
#include "layerc/platform/window_query.hpp"
#include "test_support.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Tooltip.H>
#include <FL/platform.H>
#include <dwmapi.h>

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

void editor_tooltips_keys_and_menu();
void stepped_fields_and_preview_nudge();
void show_evidence_tooltip(void *);
void file_prompt_and_capture_lifetime_contracts();

namespace {
namespace editor = layerc::editor;
namespace platform = layerc::platform;
using layerc::test::expect;

class SettingsFixture {
public:
  SettingsFixture()
      : key_(L"Software\\LayerC.FltkSettingsTests." + std::to_wstring(GetCurrentProcessId()) +
             L"." + std::to_wstring(GetTickCount64()) + L"." + std::to_wstring(++sequence_)),
        settings_("LAYERC_SETTINGS_KEY", std::filesystem::path(key_)),
        profiles_("LAYERC_PROFILE_DIR", directory_.path()) {}
  ~SettingsFixture() {
    const auto removed = RegDeleteTreeW(HKEY_CURRENT_USER, key_.c_str());
    expect(removed == ERROR_SUCCESS || removed == ERROR_FILE_NOT_FOUND, "remove fixture key");
  }
  [[nodiscard]] bool ready() const { return settings_.applied() && profiles_.applied(); }

private:
  static inline unsigned sequence_{};
  std::wstring key_;
  layerc::test::TempDirectory directory_{"LayerC-FltkSettingsTests"};
  layerc::test::ScopedEnvironment settings_, profiles_;
};

constexpr auto expected_capture_hint =
    "Hides the editor's own windows, but not the Windows file dialog, calibration, File Explorer "
    "or input-method candidate windows.";

constexpr std::array invalid_appearance{std::byte{0}};
constexpr auto unreadable_appearance_text =
    "Appearance not saved: the saved appearance settings could not be read.";

inline Fl_Widget *child(Fl_Group &group, const std::string_view label) {
  for (int i = 0; i < group.children(); ++i) {
    auto *widget = group.child(i);
    if (const auto *side = editor::accessibility::accessible_label(*widget);
        side && side->label() && label == side->label())
      return widget;
    if (widget->label() && label == widget->label() &&
        !dynamic_cast<editor::kit::RowLabel *>(widget))
      return widget;
    if (auto *nested = widget->as_group())
      if (auto *found = child(*nested, label)) return found;
  }
  return nullptr;
}

inline bool invalidate_appearance() {
  return static_cast<bool>(
      platform::write_layerc_registry_binary(L"EditorAppearance", invalid_appearance));
}
template <class Predicate>
bool wait_for(Predicate ready) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  do {
    Fl::check();
    if (ready()) return true;
    Sleep(1);
  } while (std::chrono::steady_clock::now() < deadline);
  return false;
}
} // namespace

namespace layerc::test::settings_fixture {
inline unsigned reloads{};
inline void count_reload() { ++reloads; }
} // namespace layerc::test::settings_fixture

void capture_exclusion_on_existing_and_new_windows();
void capture_exclusion_failure_and_recovery();
void contrast_mapping_and_desktop_listener();
void appearance_contrast_theme_sets_floors_aside();
void appearance_contrast_theme_sets_fixed_ink_aside();
void appearance_command_retries_after_failed_merge_read();
void appearance_shared_record_floors();
void fltk_uses_native_monospace_face();
void fltk_uses_native_desktop_font();
void appearance_primary_button_and_system_floors();
void caption_decoration_and_pruning();
void dpi_changes_keep_text_scale();
