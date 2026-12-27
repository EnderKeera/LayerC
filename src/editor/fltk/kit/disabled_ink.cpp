#include "kit/disabled_ink.hpp"

#include "editor_appearance.hpp"
#include "editor_style.hpp"
#include "kit/access_keys.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <cstddef>
#include <initializer_list>
#include <utility>

namespace layerc::editor::kit {
namespace {

struct LabelRoleHint {
  const Fl_Window *window;
  EditorBounds bounds;
  EditorRole role;
};
std::optional<LabelRoleHint> label_role_hint;

bool is_painted_inactive_ink(const Fl_Color label, const EditorAppearance &appearance,
                             const std::optional<ContrastPalette> &contrast,
                             const EditorTokens &tokens) {
  const auto matches = [label](const std::uint32_t ink) {
    return label == fl_inactive(fl_of(ink));
  };
  if (label == fl_inactive(FL_FOREGROUND_COLOR)) return true;
  for (const auto ink :
       {tokens.text, tokens.secondary, tokens.subtext, tokens.verbose, tokens.on_accent})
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
  const auto hint = std::exchange(label_role_hint, std::nullopt);
  const auto *window = live_paint_window();
  auto role = EditorRole::label;
  if (window && window->menu_window()) {
    role = EditorRole::toolbar;
  } else if (hint && hint->window == window) {
    const auto &box = hint->bounds;
    if (w >= 0 && h >= 0 && x >= box.x && y >= box.y && x + w <= box.x + box.width &&
        y + h <= box.y + box.height)
      role = hint->role;
  }
  const auto color = static_cast<Fl_Color>(label->color);
  fl_font(label->font, label->size);
  fl_color(disabled_label_ink(color, role).value_or(color));
  const auto cues = fl_draw_shortcut;
  if (cues) fl_draw_shortcut = access_key_cues(window) == AccessKeyCues::shown ? 1 : 2;
  fl_draw(label->value, x, y, w, h, align, label->image, 1, label->spacing);
  fl_draw_shortcut = cues;
}

} // namespace

void clear_disabled_label_hint() noexcept { label_role_hint.reset(); }

void note_disabled_label_role(const Fl_Widget *owner, const EditorRole role) noexcept {
  clear_disabled_label_hint();
  if (!owner || owner->active_r()) return;
  const auto *window = owner->window();
  if (!window || window->menu_window()) return;
  label_role_hint = LabelRoleHint{window, {owner->x(), owner->y(), owner->w(), owner->h()}, role};
}

std::optional<Fl_Color> disabled_label_ink(const Fl_Color label) {
  return disabled_label_ink(label, EditorRole::label);
}

std::optional<Fl_Color> disabled_label_ink(const Fl_Color label, const EditorRole role) {
  const auto &appearance = current_editor_style_appearance();
  const auto &contrast = editor_style_contrast_palette();
  const RoleOverride empty;
  const auto &overrides = contrast || role == EditorRole::count
                              ? empty
                              : appearance.overrides[static_cast<std::size_t>(role)];
  if (!contrast && appearance.theme == EditorTheme::system && !overrides.disabled)
    return std::nullopt;
  const auto tokens = current_editor_tokens();
  // FLTK supplies the colour, not the activity flag. An active label drawn
  // in exactly fl_inactive(ink) would also match.
  if (is_painted_inactive_ink(label, appearance, contrast, tokens))
    return fl_of(role_state_colors(role, tokens, overrides).disabled);
  return std::nullopt;
}

void install_disabled_label_ink() {
  static bool installed = false;
  if (installed) return;
  Fl::set_labeltype(FL_NORMAL_LABEL, draw_normal_label, nullptr);
  installed = true;
}

} // namespace layerc::editor::kit
