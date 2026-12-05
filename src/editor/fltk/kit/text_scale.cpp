#include "kit/text_scale.hpp"
#include "platform/editor_options.hpp"

#include <FL/Fl.H>

#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>

namespace layerc::editor {
namespace {
int applied_text_scale = text_scale_choices.front();
const kit::TextScaleShortcuts::Reporter *reporter{};
unsigned shortcut_pauses{};

int text_scale_shortcut(const int event) {
  if (event != FL_SHORTCUT || !Fl::event_command() || Fl::grab()) return 0;
  const auto current = std::ranges::find(text_scale_choices, applied_text_scale);
  const bool simple_plus = Fl::option(Fl::OPTION_SIMPLE_ZOOM_SHORTCUT) &&
      (Fl::event_state() & (FL_META | FL_ALT | FL_CTRL | FL_SHIFT)) == FL_COMMAND &&
      Fl::event_key() == '=';
  auto next = current;
  if (Fl::test_shortcut(FL_COMMAND | '+') || simple_plus) {
    if (std::next(current) != text_scale_choices.end()) ++next;
  } else if (Fl::test_shortcut(FL_COMMAND | '-')) {
    if (current != text_scale_choices.begin()) --next;
  } else if (Fl::test_shortcut(FL_COMMAND | '0')) {
    next = text_scale_choices.begin();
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

void multiply_screen_scales(const float ratio) {
  // Some FLTK drivers update every monitor with one setter call. Compute the
  // targets first, so two equal-DPI monitors never compound the multiplier.
  const int count = Fl::screen_count();
  std::vector<float> targets;
  targets.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) targets.push_back(Fl::screen_scale(i) * ratio);
  for (int i = 0; i < count; ++i) {
    const float target = targets[static_cast<std::size_t>(i)];
    if (Fl::screen_scale(i) != target) Fl::screen_scale(i, target);
  }
}

void apply_text_scale(const int percent) {
  const int choice = normalize_editor_text_scale(static_cast<std::uint32_t>(percent));
  if (choice == applied_text_scale) return;
  const float ratio = static_cast<float>(choice) / static_cast<float>(applied_text_scale);
  applied_text_scale = choice;
  multiply_screen_scales(ratio);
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
  apply_text_scale(saved.value_or(text_scale_choices.front()));
  if (!saved) report_(StatusKind::warning, "Could not load the text size. Using 100 %.");
}
} // namespace kit

int current_editor_text_scale() noexcept { return applied_text_scale; }

void select_editor_text_scale(const int percent) {
  if (percent == applied_text_scale || !std::ranges::binary_search(text_scale_choices, percent)) return;
  const bool saved = save_platform_text_scale(percent);
  kit::apply_text_scale(percent);
  if (reporter) {
    if (saved) (*reporter)(StatusKind::success, "Text size " + std::to_string(percent) + " %.");
    else (*reporter)(StatusKind::warning, "Could not save the text size.");
  }
}
} // namespace layerc::editor
