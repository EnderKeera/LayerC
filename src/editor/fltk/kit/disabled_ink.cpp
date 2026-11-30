#include "kit/disabled_ink.hpp"

#include "editor_appearance.hpp"
#include "editor_style.hpp"

#include <FL/Fl.H>
#include <FL/fl_draw.H>

#include <cstddef>
#include <initializer_list>

namespace layerc::editor::kit {
namespace {

bool is_painted_inactive_ink(const Fl_Color label, const EditorAppearance &appearance,
                             const std::optional<ContrastPalette> &contrast,
                             const EditorTokens &tokens) {
  const auto matches = [label](const std::uint32_t ink) { return label == fl_inactive(fl_of(ink)); };
  if (label == fl_inactive(FL_FOREGROUND_COLOR)) return true;
  for (const auto ink : {tokens.text, tokens.secondary, tokens.subtext, tokens.verbose, tokens.on_accent})
    if (matches(ink)) return true;

  for (std::size_t index = 0; index < editor_role_count; ++index) {
    if (contrast) {
      if (matches(contrast->roles[index].text)) return true;
    } else if (const auto colors = theme_role_colors(appearance, static_cast<EditorRole>(index))) {
      if (matches(colors->text)) return true;
    } else if (const auto text = appearance.overrides[index].text; text && matches(*text)) {
      return true;
    }
  }
  return false;
}

void draw_normal_label(const Fl_Label *label, int x, int y, int w, int h, Fl_Align align) {
  const auto color = static_cast<Fl_Color>(label->color);
  fl_font(label->font, label->size);
  fl_color(disabled_label_ink(color).value_or(color));
  fl_draw(label->value, x, y, w, h, align, label->image, 1, label->spacing);
}

} // namespace

std::optional<Fl_Color> disabled_label_ink(const Fl_Color label) {
  const auto &appearance = current_editor_style_appearance();
  const auto &contrast = editor_style_contrast_palette();
  if (!contrast && appearance.theme == EditorTheme::system) return std::nullopt;
  const auto tokens = current_editor_tokens();
  // FLTK supplies the colour, not the activity flag. An active label drawn
  // in exactly fl_inactive(ink) would also match.
  if (is_painted_inactive_ink(label, appearance, contrast, tokens)) return fl_of(tokens.disabled);
  return std::nullopt;
}

void install_disabled_label_ink() {
  static bool installed = false;
  if (installed) return;
  Fl::set_labeltype(FL_NORMAL_LABEL, draw_normal_label, nullptr);
  installed = true;
}

} // namespace layerc::editor::kit
