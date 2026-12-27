#include "kit/key_chip.hpp"

#include "editor_geometry.hpp"
#include "editor_style.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"

#include <FL/fl_draw.H>

#include <cmath>

namespace layerc::editor::kit {
namespace {

template <typename Draw>
int layout_key_chips(const std::span<const KeyChip> keys, Draw draw) {
  fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
  const int chip_padding = metric(Metric::key_chip_padding);
  const int separator_padding = (chip_padding + 1) / 2;
  int x = 0;
  const auto part = [&](const std::string_view label, const int padding, const bool chip) {
    const int length = static_cast<int>(label.size());
    const int width = static_cast<int>(std::ceil(fl_width(label.data(), length))) + 2 * padding;
    draw(x, width, label.data(), length, padding, chip);
    x += width;
  };
  for (const auto &key : keys) {
    if (key.before != KeyChipSeparator::none)
      part(key.before == KeyChipSeparator::plus ? "+" : "/", separator_padding, false);
    part(key.key, chip_padding, true);
  }
  return x;
}

} // namespace

int measure_key_chip(const std::span<const KeyChip> keys) {
  return layout_key_chips(keys, [](int, int, const char *, int, int, bool) {});
}

void paint_key_chip(const int x, const int y, const std::span<const KeyChip> keys) {
  const auto tokens = current_editor_tokens();
  const auto text =
      editor_style_contrast_palette() ? control_ink(EditorRole::button).text : tokens.text;
  const int height = metric(Metric::key_chip);
  layout_key_chips(keys, [&](const int left, const int width, const char *label, const int length,
                             const int padding, const bool chip) {
    if (chip) paint_control_box({x + left, y, width, height}, tokens.panel, tokens.border);
    fl_color(fl_of(chip ? text : tokens.secondary));
    const int baseline = y + (height - fl_height()) / 2 + fl_height() - fl_descent();
    if (length > 0) fl_draw(label, length, x + left + padding, baseline);
  });
}

} // namespace layerc::editor::kit
