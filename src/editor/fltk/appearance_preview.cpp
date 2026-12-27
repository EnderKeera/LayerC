#include "appearance_preview.hpp"

#include "accessible_widgets.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/layout.hpp"
#include "kit/list_browser.hpp"
#include "kit/menus.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"
#include "kit/status.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>

namespace layerc::editor {
namespace {

using kit::Metric;
using kit::metric;

constexpr std::array menu_titles{"File", "Edit", "Tools", "Help"};
constexpr std::array profile_rows{"Arena", "Raid"};
constexpr std::array button_labels{"Save", "Browse...", "Remove"};
constexpr const char *field_label = "Profile name";
constexpr const char *field_value = "Arena";
constexpr const char *check_label = "Show text";
constexpr const char *status_text = "Profile saved.";

struct Layout {
  EditorBounds whole, menu, sidebar, label, field, check, status;
  std::array<EditorBounds, profile_rows.size()> rows;
  std::array<EditorBounds, button_labels.size()> buttons;
};

int content_height() noexcept {
  return 3 * metric(Metric::control_height) + 2 * metric(Metric::gap_dialog);
}

Layout layout_of(int x, int y, int width, int height) {
  const int gap = metric(Metric::gap_dialog);
  const int control = metric(Metric::control_height);
  const int outline = metric(Metric::outline);
  Layout layout{};
  layout.whole = {x, y, width, height};
  // The preview is framed like the mock: its strips sit inside the outline.
  x += outline;
  y += outline;
  width = std::max(0, width - 2 * outline);
  height = std::max(0, height - 2 * outline);
  layout.menu = {x, y, width, metric(Metric::menu_item)};
  const int strip = metric(Metric::status_strip);
  layout.status = {x, y + height - strip, width, strip};
  const int top = layout.menu.y + layout.menu.height + gap;
  const int bottom = std::max(top, layout.status.y - gap);

  layout.sidebar = {x + gap, top, std::max(0, width / 3 - gap), bottom - top};
  const int row = metric(Metric::profile_row);
  for (std::size_t index = 0; index < layout.rows.size(); ++index)
    layout.rows[index] = {layout.sidebar.x + outline,
                          layout.sidebar.y + outline + static_cast<int>(index) * row,
                          std::max(0, layout.sidebar.width - 2 * outline), row};

  const int left = layout.sidebar.x + layout.sidebar.width + gap;
  const int right = x + width - gap;
  const int label_width = kit::text_width(field_label);
  layout.label = {left, top, label_width, control};
  const int field_left = left + label_width + gap;
  layout.field = {field_left, top, std::max(0, right - field_left), control};
  int button_left = left;
  const int button_top = top + control + gap;
  for (std::size_t index = 0; index < layout.buttons.size(); ++index) {
    // A narrow preview clips the row rather than painting past its edge.
    const int button_width =
        std::max(0, std::min(kit::button_width(button_labels[index]), right - button_left));
    layout.buttons[index] = {button_left, button_top, button_width, control};
    button_left += button_width + gap;
  }
  layout.check = {left, button_top + control + gap, std::max(0, right - left), control};
  return layout;
}

void draw_text(const EditorBounds &box, const char *text, const std::uint32_t color,
               const Fl_Align align) {
  if (box.width <= 0 || box.height <= 0) return;
  fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
  fl_color(kit::fl_of(color));
  fl_draw(text, box.x, box.y, box.width, box.height, align | FL_ALIGN_CLIP, nullptr, 0);
}

EditorBounds inset(const EditorBounds &box, const int left) {
  return {box.x + left, box.y, std::max(0, box.width - left), box.height};
}

// The sidebar list's row ink, resolved as kit::ListBrowser resolves its own.
kit::ListRowInk sidebar_row_ink() {
  constexpr auto role = EditorRole::sidebar;
  const auto ink = kit::control_ink(role);
  const auto &appearance = current_editor_style_appearance();
  const auto &contrast = editor_style_contrast_palette();
  const auto &overrides = appearance.overrides[static_cast<std::size_t>(role)];
  std::uint32_t selection{};
  if (contrast)
    selection = contrast->roles[static_cast<std::size_t>(role)].selection;
  else if (const auto colors = theme_role_colors(appearance, role))
    selection = colors->selection;
  else
    selection = overrides.selection.value_or(kit::rgb_of(FL_SELECTION_COLOR));
  const auto selected_text =
      contrast ? ink.on_accent
      : appearance.theme == EditorTheme::system && !overrides.text && !overrides.selection
          ? kit::rgb_of(fl_contrast(kit::fl_of(ink.text), kit::fl_of(selection)))
          : ink.text;
  return {.fill = ink.fill,
          .text = ink.text,
          .hover_fill = kit::painted_neutral_hover_fill(ink),
          .selection = selection,
          .selected_text = selected_text,
          .disabled = ink.disabled,
          .accent = ink.accent,
          .selected_focus = selection == ink.accent ? ink.on_accent : ink.accent,
          .outline_hover = ink.state_outline};
}

} // namespace

AppearancePreview::AppearancePreview(const int x, const int y, const int width, const int height)
    : Fl_Widget(x, y, width, height, nullptr) {
  clear_visible_focus();
  accessibility::set_accessible_name(*this, "Preview");
  accessibility::set_accessible_description(*this, "Click a part to pick its role.");
  accessibility::set_accessible_role(*this, a11y::Role::image);
}

int AppearancePreview::preferred_height() {
  const int gap = metric(Metric::gap_dialog);
  const int rows = static_cast<int>(profile_rows.size()) * metric(Metric::profile_row) +
                   2 * metric(Metric::outline);
  return metric(Metric::menu_item) + 2 * gap + std::max(content_height(), rows) +
         metric(Metric::status_strip) + 2 * metric(Metric::outline);
}

std::vector<AppearancePreview::Part> AppearancePreview::parts() const {
  const auto layout = layout_of(x(), y(), w(), h());
  std::vector<Part> result{{layout.whole, EditorRole::window},
                           {layout.menu, EditorRole::toolbar},
                           {layout.sidebar, EditorRole::sidebar},
                           {layout.label, EditorRole::label},
                           {layout.field, EditorRole::edit}};
  for (const auto &button : layout.buttons) result.push_back({button, EditorRole::button});
  result.push_back({layout.check, EditorRole::checkbox});
  result.push_back({layout.status, EditorRole::status});
  return result;
}

std::optional<EditorRole> AppearancePreview::role_at(const int x, const int y) const {
  const auto all = parts();
  const auto hit = std::find_if(all.rbegin(), all.rend(),
                                [&](const Part &part) { return part.bounds.contains(x, y); });
  if (hit == all.rend()) return std::nullopt;
  return hit->role;
}

int AppearancePreview::handle(const int event) {
  switch (event) {
  case FL_PUSH:
    if (!active_r()) return 0;
    if (const auto role = role_at(Fl::event_x(), Fl::event_y())) {
      if (pick_) pick_(*role);
      return 1;
    }
    return 0;
  case FL_RELEASE:
    return 1;
  default:
    return Fl_Widget::handle(event);
  }
}

void AppearancePreview::draw() {
  const auto layout = layout_of(x(), y(), w(), h());
  const int gap = metric(Metric::gap_dialog);
  fl_push_clip(x(), y(), w(), h());

  const auto window_ink = kit::control_ink(EditorRole::window);
  kit::paint_control_box(layout.whole, window_ink.fill, window_ink.border);

  const auto menu = kit::menu_ink(EditorRole::toolbar);
  kit::paint_menu_strip(layout.menu, menu);
  int title_left = layout.menu.x;
  for (const char *title : menu_titles) {
    const kit::MenuLabel label{title, FL_HELVETICA, FL_NORMAL_SIZE, window()};
    const int title_width = kit::menu_title_width(label);
    kit::paint_menu_title({title_left, layout.menu.y, title_width, layout.menu.height}, menu, label,
                          true, kit::MenuHighlight::none);
    title_left += title_width;
  }

  const auto sidebar = kit::control_ink(EditorRole::sidebar);
  kit::paint_control_box(layout.sidebar, sidebar.fill, sidebar.border);
  const auto rows = sidebar_row_ink();
  for (std::size_t index = 0; index < layout.rows.size(); ++index)
    kit::paint_list_row(
        layout.rows[index], rows,
        {.enabled = true,
         .hot = false,
         .selected = index == 0,
         .focused_row = false,
         .list_focused = false},
        {.text = profile_rows[index], .face = FL_HELVETICA, .size = FL_NORMAL_SIZE});

  draw_text(layout.label, field_label, kit::control_ink(EditorRole::label).text, FL_ALIGN_LEFT);

  const auto edit = kit::control_ink(EditorRole::edit);
  kit::paint_field(layout.field, {}, edit);
  draw_text(inset(layout.field, metric(Metric::list_text_inset)), field_value, edit.text,
            FL_ALIGN_LEFT);

  const auto button = kit::control_ink(EditorRole::button);
  const std::array<kit::ControlState, button_labels.size()> states{
      kit::ControlState{.primary = true}, kit::ControlState{}, kit::ControlState{.enabled = false}};
  const std::array<std::uint32_t, button_labels.size()> button_text{button.on_accent, button.text,
                                                                    button.disabled};
  for (std::size_t index = 0; index < layout.buttons.size(); ++index) {
    kit::paint_button(layout.buttons[index], states[index], button);
    draw_text(layout.buttons[index], button_labels[index], button_text[index], FL_ALIGN_CENTER);
  }

  const auto check = kit::control_ink(EditorRole::checkbox);
  kit::paint_check_box(layout.check, {.checked = true}, check);
  draw_text(inset(layout.check, kit::check_label_offset()), check_label, check.text, FL_ALIGN_LEFT);

  const auto status = kit::control_ink(EditorRole::status);
  fl_rectf(layout.status.x, layout.status.y, layout.status.width, layout.status.height,
           kit::fl_of(status.fill));
  kit::paint_rule({layout.status.x, layout.status.y, layout.status.width, metric(Metric::outline)},
                  status.divider);
  const int glyph = metric(Metric::status_glyph);
  kit::paint_status_glyph(StatusKind::success, layout.status.x + gap,
                          layout.status.y + (layout.status.height - glyph) / 2);
  draw_text(inset(layout.status, 2 * gap + glyph), status_text, status.text, FL_ALIGN_LEFT);

  fl_pop_clip();
}

} // namespace layerc::editor
