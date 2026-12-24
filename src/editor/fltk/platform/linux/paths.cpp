#include "daemon_link.hpp"
#include "platform/contrast.hpp"
#include "platform/editor_appearance_store.hpp"
#include "platform/editor_options.hpp"
#include "platform/product_text.hpp"
#include "platform/services.hpp"
#include "platform/window_chrome.hpp"
#include "layerc/platform/profile_store_linux.hpp"

#include <cstdlib>
#include <unistd.h>

namespace layerc::editor {

std::uint32_t current_process_id() noexcept {
  return static_cast<std::uint32_t>(::getpid());
}

// Naming a key needs the display server; the editor uses its own names.
std::string keyboard_key_name(std::uint16_t) { return {}; }

std::string file_chooser_start_directory() {
  // FLTK's Linux choosers take the native path bytes.
  const char *home = std::getenv("HOME");
  return home != nullptr ? std::string(home) : std::string{};
}

std::string profile_directory_unavailable_reason() {
  return "No profiles folder: HOME is not an absolute path.";
}

std::filesystem::path editor_appearance_path() {
  const auto roots = platform::profile_store_roots();
  if (roots.config_profiles.empty()) return {};
  return roots.config_profiles.parent_path() / "editor-appearance.json";
}

AppearanceLoad load_platform_appearance() {
  return load_editor_appearance(editor_appearance_path());
}

std::optional<AppearanceSaveFailure>
save_platform_appearance(const EditorAppearance &appearance, bool) {
  if (const auto error = save_editor_appearance(editor_appearance_path(), appearance))
    return AppearanceSaveFailure{*error};
  return std::nullopt;
}

const char *appearance_replacement_prompt() noexcept {
  return "Applying a new choice replaces the file.";
}

std::optional<RoleContrastFailure> shared_appearance_failure(const EditorAppearance &) {
  return std::nullopt;
}

std::vector<RoleContrastFailure> shared_appearance_contrasts(const EditorAppearance &, RoleContrastFocus) {
  return {};
}

std::optional<ContrastPalette> platform_contrast_palette() { return std::nullopt; }

void refresh_editor_window_chrome() {}
bool verify_editor_window_capture(Fl_Window &) { return false; }

bool editor_options_supported() noexcept { return false; }

EditorOptionsLoad load_editor_options(bool) { return {}; }

void notify_editor_options_reload() {}

std::optional<std::string_view> commit_editor_options(const EditorOptions &, void (*)()) {
  return std::nullopt;
}

bool editor_capture_exclusion_requested() noexcept { return false; }
std::string_view editor_capture_exclusion_warning() noexcept { return {}; }

void apply_editor_options_live(const EditorOptions &) {}

std::string_view folder_opener_name() noexcept { return "xdg-open"; }

bool recycle_bin_supported() noexcept { return false; }
bool recycle_files(std::span<const std::filesystem::path>) { return false; }
void set_recycle_files_for_testing(RecycleFiles) {}

std::string_view editor_product_line() noexcept { return "Linux editor"; }
std::string editor_system_details() { return {}; }

const char *editor_options_text() noexcept {
  return "Exclude editor windows from screen capture\n"
         "  Unavailable on Linux X11: the X server offers no per-window capture\n"
         "  exclusion, so any X client with access to the display can read them.\n\n"
         "Isolated visual recognition\n"
         "  Unavailable on Linux: LayerD runs visual recognition in its own process\n"
         "  through the bounded X11 capture; there is no separate worker to isolate.\n"
         "  A profile's Windows isolated-runtime setting is preserved unchanged.\n\n"
         "Advanced settings\n"
         "  Choose View > Show advanced settings or press Ctrl+Shift+A to show\n"
         "  or hide the profile ID, charges, retrigger and recovery.";
}

const char *visual_tab_note() noexcept {
  return "Calibrate a matching target in Visual trigger calibrates X11 recognition; Game Bar companion data are preserved.";
}

const char *placement_drag_note() noexcept {
  // The Wayland scope note follows in the same two-line outcome field.
  if (wayland_environment())
    return "drag bars in the preview; LayerD moves the overlay through the live draft.";
  return "drag bars in the preview; LayerD moves the overlay through the live draft. "
         "Direct Drag is unavailable on X11 because overlays stay click-through.";
}

} // namespace layerc::editor
