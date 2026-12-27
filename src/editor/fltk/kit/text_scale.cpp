#include "kit/text_scale.hpp"
#include "platform/editor_options.hpp"

#include <FL/Fl.H>

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

namespace layerc::editor {
namespace {
int applied_text_scale = default_editor_text_scale;
float desktop_text_scale = 1.0F;

// A screen's own scale, and the zoomed scale it was given. Dividing the zoom
// out again would round: 0.99999994 draws lines a pixel away from 1.0.
struct ScreenZoom {
  float own{};
  float zoomed{};
};
std::vector<ScreenZoom> screen_zooms;

void zoom_screens(const float previous_zoom) {
  // Some FLTK drivers update every monitor with one setter call. Learn every
  // screen's own scale first, so two equal monitors never compound the zoom.
  const int count = Fl::screen_count();
  screen_zooms.resize(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    auto &screen = screen_zooms[static_cast<std::size_t>(i)];
    const float current = Fl::screen_scale(i);
    if (current != screen.zoomed) screen.own = current / previous_zoom;
  }
  for (int i = 0; i < count; ++i) {
    const float target = screen_zooms[static_cast<std::size_t>(i)].own * kit::text_zoom();
    if (Fl::screen_scale(i) != target) Fl::screen_scale(i, target);
  }
  for (int i = 0; i < count; ++i)
    screen_zooms[static_cast<std::size_t>(i)].zoomed = Fl::screen_scale(i);
}

const kit::TextScaleShortcuts::Reporter *reporter{};
unsigned shortcut_pauses{};
bool selecting_text_scale{};
std::optional<int> next_text_scale;

int text_scale_shortcut(const int event) {
  if (event != FL_SHORTCUT || !Fl::event_command() || Fl::grab()) return 0;
  // A key can arrive in the middle of a change; it counts from the step before it.
  const auto current =
      std::ranges::find(text_scale_choices, next_text_scale.value_or(applied_text_scale));
  const bool simple_plus =
      Fl::option(Fl::OPTION_SIMPLE_ZOOM_SHORTCUT) &&
      (Fl::event_state() & (FL_META | FL_ALT | FL_CTRL | FL_SHIFT)) == FL_COMMAND &&
      Fl::event_key() == '=';
  auto next = current;
  if (Fl::test_shortcut(FL_COMMAND | '+') || simple_plus) {
    if (std::next(current) != text_scale_choices.end()) ++next;
  } else if (Fl::test_shortcut(FL_COMMAND | '-')) {
    if (current != text_scale_choices.begin()) --next;
  } else if (Fl::test_shortcut(FL_COMMAND | '0')) {
    next = std::ranges::find(text_scale_choices, default_editor_text_scale);
  } else {
    return 0;
  }
  if (shortcut_pauses == 0) select_editor_text_scale(*next);
  return 1;
}
} // namespace

namespace kit {
TextScaleShortcutPause::TextScaleShortcutPause() { ++shortcut_pauses; }
TextScaleShortcutPause::~TextScaleShortcutPause() { --shortcut_pauses; }

float text_zoom() noexcept {
  return desktop_text_scale * (static_cast<float>(applied_text_scale) / 100.0F);
}

void set_desktop_text_scale(const float ratio) {
  const float previous = text_zoom();
  desktop_text_scale = ratio;
  zoom_screens(previous);
}

void zoom_reset_screen(const int screen) {
  const auto index = static_cast<std::size_t>(screen);
  if (index >= screen_zooms.size()) screen_zooms.resize(index + 1);
  const float own = Fl::screen_scale(screen);
  Fl::screen_scale(screen, own * text_zoom());
  screen_zooms[index] = {own, Fl::screen_scale(screen)};
}

void apply_text_scale(const int percent) {
  const int choice = normalize_editor_text_scale(static_cast<std::uint32_t>(percent));
  if (choice == applied_text_scale) return;
  const float previous = text_zoom();
  applied_text_scale = choice;
  zoom_screens(previous);
}

TextScaleShortcuts::TextScaleShortcuts(Reporter report) : report_(std::move(report)) {
  Fl::keyboard_screen_scaling(0); // FLTK 1.4: no competing zoom steps or zoom overlay.
  reporter = &report_;
  Fl::add_handler(text_scale_shortcut);
}

TextScaleShortcuts::~TextScaleShortcuts() {
  Fl::remove_handler(text_scale_shortcut);
  reporter = nullptr;
}

TextScaleShortcuts::TextScaleShortcuts(Reporter report, const std::optional<int> saved)
    : TextScaleShortcuts(std::move(report)) {
  // On Linux the desktop font/size has already been applied. Scale the editor
  // on top of that baseline; do not change XSETTINGS or write during startup.
  apply_text_scale(saved.value_or(default_editor_text_scale));
  if (!saved) report_(StatusKind::warning, "Could not load the text size. Using 100 %.");
}
} // namespace kit

int current_editor_text_scale() noexcept { return applied_text_scale; }

void select_editor_text_scale(const int percent) {
  if (!std::ranges::binary_search(text_scale_choices, percent)) return;
  next_text_scale = percent;
  // FLTK resizes the windows in turn and waits for the paint of each in an
  // event loop, so another choice can arrive in the middle of this one. It
  // follows once every window has this size, and reports last.
  if (selecting_text_scale) return;
  selecting_text_scale = true;
  while (next_text_scale) {
    const int choice = *std::exchange(next_text_scale, std::nullopt);
    if (choice == applied_text_scale) continue;
    const bool saved = save_platform_text_scale(choice);
    kit::apply_text_scale(choice);
    if (!reporter) continue;
    if (saved)
      (*reporter)(StatusKind::success, "Text size " + std::to_string(choice) + " %.");
    else
      (*reporter)(StatusKind::warning, "Could not save the text size.");
  }
  selecting_text_scale = false;
}
} // namespace layerc::editor
