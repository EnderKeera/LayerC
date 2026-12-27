#include "a11y/fltk_semantics.hpp"
#include "appearance_window.hpp"
#include "editor_app.hpp"
#include "editor_popup.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "fltk_pixel_capture.hpp"
#include "kit/check_box.hpp"
#include "kit/menus.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"
#include "linux_editor_test_access.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#include "platform/editor_options.hpp"
#include "windows_fltk_uia_text_client.hpp"
#include <FL/platform.H>
#include <atomic>
#include <thread>
#endif

#include <FL/Fl_Image_Surface.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace editor = layerc::editor;
namespace a11y = editor::a11y;
namespace kit = editor::kit;
using editor::EditorBounds;
using editor::EditorRole;
using editor::EditorTheme;
using kit::Metric;
using layerc::test::expect;
using layerc::test::fltk_pixels::Pixels;

bool has_color(const Pixels &pixels, const std::uint32_t color, const EditorBounds &box) {
  return pixels.has(color, box.x, box.x + box.width, box.y, box.y + box.height);
}

// A short string at a small body size can have no fully covered pixels
// under Xft. Compare the entire trailing slot against an independent draw
// in the required ink, not a tolerance around the nearest gray pixel.
bool matches_disabled_reason(const Pixels &actual, const EditorBounds slot, const kit::MenuInk &ink,
                             const Fl_Menu_ &owner, const std::string &reason) {
  if (slot.width <= 0 || slot.height <= 0) return false;
  Fl_Image_Surface surface(slot.width, slot.height);
  Fl_Surface_Device::push_current(&surface);
  fl_rectf(0, 0, slot.width, slot.height, kit::fl_of(ink.fill));
  fl_font(owner.textfont(), owner.textsize());
  fl_color(kit::fl_of(ink.disabled));
  const auto cues = fl_draw_shortcut;
  fl_draw_shortcut = 0;
  fl_draw(reason.c_str(), 0, 0, slot.width, slot.height, FL_ALIGN_RIGHT | FL_ALIGN_CLIP);
  fl_draw_shortcut = cues;
  Fl_Surface_Device::pop_current();
  const Pixels reference(surface);
  bool visible = false;
  for (int y = 0; y < slot.height; ++y) {
    for (int x = 0; x < slot.width; ++x) {
      const auto expected = reference.at(x, y);
      if (expected > 0xFFFFFFU || actual.at(slot.x + x, slot.y + y) != expected) return false;
      visible |= expected != ink.fill;
    }
  }
  return visible;
}

// Only what the keyboard acts on takes the outline in every theme.
void menu_title_contract(const int body, const kit::MenuInk &ink, const std::string &name) {
  using Highlight = kit::MenuHighlight;
  const kit::MenuLabel label{"&Hamburg", FL_HELVETICA, static_cast<Fl_Fontsize>(body)};
  const int width = kit::menu_title_width(label), height = kit::metric(Metric::menu_item);
  Fl_Image_Surface surface(4 * width, height);
  Fl_Surface_Device::push_current(&surface);
  const auto title = [&](const int index, const bool enabled, const Highlight highlight) {
    kit::paint_menu_title({index * width, 0, width, height}, ink, label, enabled, highlight);
  };
  title(0, true, Highlight::none);
  title(1, true, Highlight::hover);
  title(2, true, Highlight::current);
  title(3, false, Highlight::current);
  Fl_Surface_Device::pop_current();
  const Pixels pixels(surface);
  const auto shows = [&](const int index, const std::uint32_t edge, const std::uint32_t fill) {
    const int left = index * width;
    return pixels.at(left + 2, 0) == edge && pixels.at(left, 2) == edge &&
           pixels.at(left + width - 1, 2) == edge && pixels.at(left + 2, height - 1) == edge &&
           pixels.at(left + 2, 2) == fill;
  };
  expect(shows(0, ink.fill, ink.fill) && shows(3, ink.fill, ink.fill),
         name + " resting and disabled titles stay plain");
  expect(shows(1, ink.state_outline ? ink.accent : ink.hover_fill, ink.hover_fill),
         name + " a title under the pointer takes the hover fill");
  expect(shows(2, ink.accent, ink.hover_fill),
         name + " the title the keyboard acts on is outlined in the accent");
}

void menu_painter_contract(const int body, const kit::MenuInk &ink, const std::string &name) {
  const kit::MenuLabel label{"&Hamburg", FL_HELVETICA_BOLD, static_cast<Fl_Fontsize>(body)};
  const kit::MenuRow enabled{.shortcut = "Ctrl+H", .highlighted = true};
  const kit::MenuRow disabled{.shortcut = "Ctrl+H", .enabled = false, .highlighted = true};
  const kit::MenuRow radio{.mark = kit::MenuMark::radio, .mark_slot = true};
  const kit::MenuRow check{.mark = kit::MenuMark::check, .mark_slot = true};
  const kit::MenuRow submenu{.submenu = true};
  int measured{};
  (void)kit::menu_row_width(label, enabled, measured);
  const int width = 230, pitch = kit::menu_item_pitch(measured);
  expect(pitch == (body == 12 ? 24 : 28) && kit::menu_item_pitch(40) == 44,
         name + " measured menu pitch and large-label floor");
  const int edge = kit::metric(Metric::outline), height = 2 * edge + 5 * pitch + edge;
  Fl_Image_Surface surface(width, height);
  Fl_Surface_Device::push_current(&surface);
  const auto row = [&](int y) { return EditorBounds{edge, y, width - 2 * edge, pitch}; };
  const int divided = edge + pitch, second = divided + edge;
  kit::paint_menu_frame({0, 0, width, height}, ink);
  kit::paint_menu_row(row(edge), ink, label, enabled);
  kit::paint_menu_divider({edge, divided, width - 2 * edge, edge}, ink);
  kit::paint_menu_row(row(second), ink, label, disabled);
  kit::paint_menu_row(row(second + pitch), ink, label, radio);
  kit::paint_menu_row(row(second + 2 * pitch), ink, label, check);
  kit::paint_menu_row(row(second + 3 * pitch), ink, label, submenu);
  Fl_Surface_Device::pop_current();
  const Pixels pixels(surface);
  const auto hot_fill = ink.hover_fill;
  expect(pixels.at(0, 0) == ink.border && pixels.at(0, height / 2) == ink.border &&
             pixels.at(width - 1, height - 1) == ink.border && pixels.at(2, height - 2) == ink.fill,
         name + " frame is one role-border pixel");
  expect(pixels.at(2, edge + 2) == hot_fill && pixels.at(2, edge) == ink.accent &&
             pixels.at(2, divided - 1) == ink.accent && pixels.at(edge, edge + 2) == ink.accent &&
             pixels.at(width - edge - 1, edge + 2) == ink.accent,
         name + " current menu row paints the role hover inside an accent outline");
  expect(pixels.at(2, second + 2 * pitch) == ink.fill &&
             pixels.at(2, second + 2 * pitch + 2) == ink.fill,
         name + " a checked row that is not current has neither");
  expect(pixels.at(2, divided) == ink.divider && pixels.at(2, second) == ink.fill &&
             pixels.at(width - 2, second + pitch / 2) == ink.fill,
         name + " divider is one pixel and disabled fill does not highlight");
  // ListRow insets: `margin` before the label, `gap_dialog` after the shortcut.
  const int inset = kit::metric(Metric::gap_dialog);
  const int left = edge + kit::metric(Metric::margin), right = width - edge - inset;
  expect(has_color(pixels, ink.disabled, {left, second, 78, pitch}) &&
             has_color(pixels, ink.disabled, {right - 65, second, 65, pitch}),
         name + " both disabled columns take role disabled ink");
  expect(has_color(pixels, ink.secondary, {right - 65, edge, 65, pitch}) &&
             !has_color(pixels, ink.secondary, {right, 2 * edge, inset, pitch - 2 * edge}),
         name + " enabled secondary shortcut is right-aligned at the text inset");
  const int mark = kit::metric(Metric::checkbox);
  expect(pixels.at(left + mark / 2, second + pitch + pitch / 2) == ink.accent,
         name + " selected radio uses accent");
  // The menu check is the check box's tick: the same stroke in the same square,
  // probed where the check-box test probes it (the solid stroke centre).
  const int square_y = second + 2 * pitch + pitch / 2 - mark / 2;
  const int start_x = mark * 7 / 16, start_y = mark * 12 / 16;
  const int dx = mark * 12 / 16 - start_x, dy = start_y - mark * 5 / 16;
  const int tx = dx / 2, ty = start_y - (tx * dy + dx / 2) / dx;
  const int tick_x = left + start_x + tx, tick_y = square_y + ty;
  expect(pixels.at(tick_x, tick_y) == ink.text, name + " check tick stroke centre uses text ink");
  Fl_Image_Surface reference_surface(mark, mark);
  Fl_Surface_Device::push_current(&reference_surface);
  fl_rectf(0, 0, mark, mark, kit::fl_of(ink.fill));
  kit::paint_tick({0, 0, mark, mark}, ink.text);
  Fl_Surface_Device::pop_current();
  const Pixels reference(reference_surface);
  // Compare the region the stroke can reach. The square's last column borders
  // the label, whose anti-aliased first glyph reaches into it under Xft.
  bool same_tick = reference.at(tick_x - left, tick_y - square_y) == ink.text;
  const int stroke = std::max(2, kit::metric(Metric::focus_width));
  for (int y = std::max(0, mark * 5 / 16 - stroke);
       y <= std::min(mark - 1, mark * 12 / 16 + stroke); ++y)
    for (int x = std::max(0, mark * 4 / 16 - stroke);
         x <= std::min(mark - 2, mark * 12 / 16 + stroke); ++x)
      same_tick &= pixels.at(left + x, square_y + y) == reference.at(x, y);
  expect(same_tick, name + " menu check paints the kit check-box tick");
  expect(has_color(pixels, ink.text, {right - mark, second + 3 * pitch, mark, pitch}),
         name + " submenu arrow uses text ink");
  // F18: a disabled reason shares the shortcut's trailing slot in disabled
  // ink, measured like a shortcut; a shortcut still wins the slot, and an
  // enabled row never paints one (in either ink) or reserves its width.
  {
    fl_font(label.font, label.size);
    const int reason_px = static_cast<int>(std::ceil(fl_width("Open a profile first.")));
    const int shortcut_px = static_cast<int>(std::ceil(fl_width("Ctrl+H")));
    const kit::MenuRow reasoned{.enabled = false, .reason = "Open a profile first."};
    const kit::MenuRow plain_disabled{.enabled = false};
    const kit::MenuRow shortcut_only{.shortcut = "Ctrl+H", .enabled = false};
    const kit::MenuRow enabled_reason{.reason = "Open a profile first."};
    int actual_height{};
    const int reasoned_width = kit::menu_row_width(label, reasoned, actual_height);
    const int plain_width = kit::menu_row_width(label, plain_disabled, actual_height);
    const int shortcut_width_px = kit::menu_row_width(label, shortcut_only, actual_height);
    const int enabled_reason_width = kit::menu_row_width(label, enabled_reason, actual_height);
    expect(reasoned_width - plain_width == reason_px + inset &&
               shortcut_width_px - plain_width == shortcut_px + inset &&
               reasoned_width - shortcut_width_px == reason_px - shortcut_px &&
               enabled_reason_width == kit::menu_row_width(label, kit::MenuRow{}, actual_height),
           name + " trailing reason measures like a shortcut; an enabled row reserves nothing");
    const kit::MenuRow shortcut_first{
        .shortcut = "Ctrl+H", .enabled = false, .reason = "Open a profile first."};
    expect(kit::menu_row_width(label, shortcut_first, actual_height) == shortcut_width_px,
           name + " a shortcut keeps the trailing slot over a reason");
    Fl_Image_Surface reason_surface(width, 4 * pitch);
    Fl_Surface_Device::push_current(&reason_surface);
    kit::paint_menu_row({edge, 0, width - 2 * edge, pitch}, ink, label, reasoned);
    kit::paint_menu_row({edge, pitch, width - 2 * edge, pitch}, ink, label, shortcut_first);
    kit::paint_menu_row({edge, 2 * pitch, width - 2 * edge, pitch}, ink, label, shortcut_only);
    kit::paint_menu_row({edge, 3 * pitch, width - 2 * edge, pitch}, ink, label, enabled_reason);
    Fl_Surface_Device::pop_current();
    const Pixels reason_pixels(reason_surface);
    // Reason-plus-shortcut vs shortcut-only: the shortcut paints in the same
    // slot in both rows; the reason's extra extent left of it stays blank
    // in both, and only the reason-only row paints there.
    // Absence strips sit where no glyph is painted: under Xft the fringe
    // blends of text ink pass through the disabled/secondary grays, so an
    // exact-ink search is only meaningful clear of the label and shortcut.
    expect(has_color(reason_pixels, ink.disabled,
                     {right - reason_px / 2 - 4, 0, reason_px / 2 + 4, pitch}),
           name + " disabled trailing reason paints in disabled ink");
    expect(
        has_color(reason_pixels, ink.disabled,
                  {right - shortcut_px - 4, pitch, shortcut_px + 4, pitch}) &&
            !has_color(reason_pixels, ink.disabled, {right - shortcut_px - 34, pitch, 30, pitch}) &&
            !has_color(reason_pixels, ink.disabled,
                       {right - shortcut_px - 34, 2 * pitch, 30, pitch}),
        name + " a shortcut keeps the trailing slot over a reason");
    expect(!has_color(reason_pixels, ink.disabled,
                      {right - reason_px / 2 - 4, 3 * pitch, reason_px / 2 + 4, pitch}) &&
               !has_color(reason_pixels, ink.secondary,
                          {right - reason_px / 2 - 4, 3 * pitch, reason_px / 2 + 4, pitch}),
           name + " an enabled row never paints a reason in either ink");
  }
  // F18: "Ctrl+," at its natural measured width paints the same glyphs as an
  // independent generously clipped reference at the same right edge and font.
  {
    const kit::MenuLabel options{"Options...", FL_HELVETICA, static_cast<Fl_Fontsize>(body)};
    const kit::MenuRow comma_row{.shortcut = "Ctrl+,"};
    int comma_height{};
    const int natural = kit::menu_row_width(options, comma_row, comma_height);
    const int comma_pitch = kit::menu_item_pitch(comma_height);
    fl_font(options.font, options.size);
    const int shortcut_width = static_cast<int>(std::ceil(fl_width("Ctrl+,")));
    Fl_Image_Surface natural_surface(natural + 2 * edge, comma_pitch);
    Fl_Surface_Device::push_current(&natural_surface);
    kit::paint_menu_frame({0, 0, natural + 2 * edge, comma_pitch}, ink);
    kit::paint_menu_row({edge, edge, natural, comma_pitch - 2 * edge}, ink, options, comma_row);
    Fl_Surface_Device::pop_current();
    const Pixels natural_pixels(natural_surface);
    const auto generous = [&](const char *shortcut, const Fl_Align align) {
      const int width = natural + 2 * edge + 96;
      Fl_Image_Surface surface(width, comma_pitch);
      Fl_Surface_Device::push_current(&surface);
      fl_rectf(0, 0, width, comma_pitch, kit::fl_of(ink.fill));
      const auto cues = fl_draw_shortcut;
      fl_draw_shortcut = 0;
      fl_font(options.font, options.size);
      fl_color(kit::fl_of(ink.secondary));
      fl_draw(shortcut, 8, 0, width - 16, comma_pitch, align);
      fl_draw_shortcut = cues;
      Fl_Surface_Device::pop_current();
      return Pixels(surface);
    };
    const Pixels right_reference = generous("Ctrl+,", FL_ALIGN_RIGHT);
    const Pixels left_reference = generous("Ctrl+,", FL_ALIGN_LEFT);
    const Pixels left_shortened = generous("Ctrl+", FL_ALIGN_LEFT);
    const int right_natural = natural + edge - inset;
    const int right_reference_edge = natural + 2 * edge + 96 - 8;
    // Rasterizer fringe may land a pixel either way; the contract is that
    // no reference glyph pixel (well away from the fill) is clipped at the
    // natural width.
    const auto away_from_fill = [&](const std::uint32_t color) {
      const auto channel = [](const std::uint32_t value, const unsigned shift) {
        return static_cast<int>((value >> shift) & 0xffU);
      };
      return std::abs(channel(color, 16U) - channel(ink.fill, 16U)) > 48 ||
             std::abs(channel(color, 8U) - channel(ink.fill, 8U)) > 48 ||
             std::abs(channel(color, 0U) - channel(ink.fill, 0U)) > 48;
    };
    bool same_glyphs = true;
    int reference_ink = 0;
    for (int y = edge; y < comma_pitch - edge; ++y)
      for (int back = 0; back <= shortcut_width + 1; ++back) {
        const auto expected = right_reference.at(right_reference_edge - back, y);
        same_glyphs &=
            !away_from_fill(expected) || away_from_fill(natural_pixels.at(right_natural - back, y));
        reference_ink += away_from_fill(expected);
      }
    expect(same_glyphs && reference_ink > 0,
           name + " natural-width Ctrl+, paints every reference glyph pixel");
    int comma_diff = 0, comma_low = 0;
    for (int y = 0; y < comma_pitch; ++y)
      for (int x = 8; x < 8 + shortcut_width + 2 && x < natural + 2 * edge + 96; ++x)
        if (left_reference.at(x, y) != left_shortened.at(x, y)) {
          ++comma_diff;
          comma_low += y > comma_pitch / 2;
        }
    expect(comma_diff > 0 && comma_low > 0, name + " reference proves the comma glyph rides low");
  }
}

void menu_pointer(Fl_Window &popup, const int event, const int x, const int y) {
  const int old_x = Fl::e_x_root, old_y = Fl::e_y_root;
  Fl::e_x_root = popup.x() + x;
  Fl::e_y_root = popup.y() + y;
  popup.handle(event);
  Fl::e_x_root = old_x;
  Fl::e_y_root = old_y;
}

void menu_move(Fl_Window &popup, const int x, const int y) { menu_pointer(popup, FL_MOVE, x, y); }

void menu_scroll(Fl_Window &popup, const int lines) {
  const int old = Fl::e_dy;
  Fl::e_dy = lines;
  popup.handle(FL_MOUSEWHEEL);
  Fl::e_dy = old;
}

struct MenuProbe {
  Fl_Window &document;
  std::function<void(Fl_Menu_ &, Fl_Window &)> inspect;
  bool ran{};

  static void run(void *context) {
    auto &probe = *static_cast<MenuProbe *>(context);
    auto *owner = editor::popup_owner();
    auto *popup = Fl::grab();
    probe.ran = owner && popup;
    if (!probe.ran) {
      probe.document.hide();
      return;
    }
    probe.inspect(*owner, *popup);
    const int key = Fl::e_keysym;
    Fl::e_keysym = FL_Escape;
    popup->handle(FL_KEYBOARD);
    Fl::e_keysym = key;
  }

  void track(const std::function<void()> &open) {
    Fl::add_timeout(0.0, run, this);
    open();
    Fl::remove_timeout(run, this);
    expect(ran && !Fl::grab() && !editor::popup_owner(),
           "menu probe ran inside tracking and dismissed the popup");
  }
};

struct ExpectedMenu {
  std::uint32_t fill, hover, disabled, border;
};

void capture_popup(Fl_Window &window, Fl_Menu_ &owner, Fl_Window &popup, const int selected,
                   const kit::MenuInk &ink, const ExpectedMenu &expected, const std::string &name,
                   const int open_title) {
  const auto popup_row = [&](const int index) {
    auto bounds = editor::popup_item_bounds(owner, index);
    if (bounds) {
      bounds->x += window.x_root() - popup.x();
      bounds->y += window.y_root() - popup.y();
    }
    return bounds;
  };
  const auto row = popup_row(selected);
  if (!expect(row.has_value(), name + " active popup row has bounds")) return;
  const int x = row->x + 2, y = row->y;
  if (!editor::popup_current(owner, selected)) menu_move(popup, x, y + 2);
  expect(editor::popup_current(owner, selected), name + " painted row can be highlighted");
  const auto *bar = dynamic_cast<editor::EditorMenuBar *>(&owner);
  const int top = bar ? bar->h() : 0;
  const int left = bar ? popup.x() - window.x_root() : 0;
  const int width = bar ? std::max(left + popup.w(), bar->w()) : popup.w();
  Fl_Image_Surface surface(width, top + popup.h());
  if (bar) {
    Fl_Image_Surface popup_surface(popup.w(), popup.h());
    popup_surface.draw(&popup);
    const std::unique_ptr<Fl_RGB_Image> popup_image(popup_surface.image());
    if (!expect(popup_image != nullptr, name + " captured its popup pixels")) return;
    Fl_Surface_Device::push_current(&surface);
    fl_rectf(0, 0, width, top + popup.h(), kit::fl_of(editor::current_editor_tokens().background));
    surface.draw(&owner);
    popup_image->draw(left, top);
    Fl_Surface_Device::pop_current();
  } else {
    surface.draw(&popup);
  }
  const Pixels pixels(surface);
  const int hot_x = left + x, hot_y = top + y;
  const auto hot = expected.hover;
  expect(pixels.at(left, top) == expected.border && pixels.at(hot_x, hot_y + 2) == hot &&
             pixels.at(hot_x, hot_y) == ink.accent,
         name + " tracked popup paints its role highlight and frame");
  if (bar) {
    const auto title = editor::popup_item_bounds(owner, open_title);
    if (expect(title.has_value(), name + " File title has bounds")) {
      expect(pixels.at(title->x + 2, title->y + 2) == hot &&
                 pixels.at(title->x + 2, title->y) == ink.accent &&
                 pixels.at(2, bar->h() / 2) == expected.fill &&
                 pixels.at(2, bar->h() - 1) == ink.divider &&
                 pixels.at(2, bar->h() - 2) == expected.fill,
             name + " open title highlight and one-pixel strip line");
      fl_font(owner.textfont(), owner.textsize());
      int label_width{}, label_height{};
      fl_measure("File", label_width, label_height);
      const int body = kit::body();
      expect(bar->h() == (body == 12 ? 28 : 33) && bar->h() == kit::metric(Metric::status_strip) &&
                 label_height <= title->height && title->height == bar->h() - 1,
             name + " title fits the bar at its body size (body=" + std::to_string(body) +
                 ", bar=" + std::to_string(bar->h()) +
                 ", metric=" + std::to_string(kit::metric(Metric::status_strip)) + ", title=" +
                 std::to_string(title->height) + ", label=" + std::to_string(label_height) + ")");
    }
  }
  const bool context = !bar && !dynamic_cast<editor::EditorChoice *>(&owner);
  bool saw_disabled = false;
  for (int i = 0; i < owner.size() - 1; ++i) {
    if (owner.menu()[i].active()) continue;
    const auto bounds = popup_row(i);
    if (!bounds) continue;
    const int dx = left + bounds->x + 2, dy = top + bounds->y;
    expect(pixels.at(dx, dy + bounds->height / 2) == expected.fill,
           name + " disabled row rests on its role fill");
    const bool has_text = has_color(pixels, expected.disabled,
                                    {dx + 3, dy + 1, bounds->width - 7, bounds->height - 2});
    if (context) expect(has_text, name + " disabled context row paints the Toolbar disabled ink");
    saw_disabled = true;
    break;
  }
  if (context) expect(saw_disabled, name + " real context menu has a visible disabled row");
}

void popup_geometry(Fl_Window &document, const int body) {
  const int pitch = body == 12 ? 24 : 28, edge = 1;
  int wx{}, wy{}, ww{}, wh{};
  Fl::screen_work_area(wx, wy, ww, wh, document.x(), document.y());
  const int count = wh / pitch + 7;
  Fl_Group::current(&document);
  editor::EditorChoice choice(180, 55, 168, kit::metric(Metric::combo_height));
  Fl_Group::current(nullptr);
  choice.textsize(static_cast<Fl_Fontsize>(body));
  const auto divided = [count](int index) { return index % 3 == 0 && index + 1 < count; };
  int content = 0;
  for (int i = 0; i < count; ++i) {
    choice.add(("Entry " + std::to_string(i + 1)).c_str(), 0, nullptr, nullptr,
               divided(i) ? FL_MENU_DIVIDER : 0);
    content += pitch + (divided(i) ? edge : 0);
  }
  choice.value(0);
  const auto ink = kit::menu_ink(EditorRole::edit);
  const auto hot = ink.hover_fill;
  MenuProbe probe{
      document, [&](Fl_Menu_ &owner, Fl_Window &popup) {
        expect(&owner == &choice && popup.h() == wh, "long popup is clamped to the work area");
        const int scrolled = content + 2 * edge - popup.h();
        expect(scrolled > 0, "long popup has real scroll overflow");
        for (const int offset : {0, scrolled}) {
          const int wheel = offset ? count : -count;
          menu_scroll(popup, wheel);
          int top = edge - offset;
          for (int index = 0; index < count; ++index) {
            const int bottom = top + pitch;
            const int visible_top = std::max(edge, top),
                      visible_bottom = std::min(popup.h() - edge, bottom);
            const auto bounds = a11y::local_bounds({&owner, a11y::TargetKind::menu_item, index});
            if (visible_top < visible_bottom) {
              expect(bounds && bounds->left == popup.x() + edge - document.x_root() &&
                         bounds->top == popup.y() + visible_top - document.y_root() &&
                         bounds->width == popup.w() - 2 * edge &&
                         bounds->height == visible_bottom - visible_top,
                     "menu a11y bounds equal the visible painted row before/after scrolling");
              for (int y : {visible_top, visible_bottom - 1}) {
                menu_move(popup, edge, y);
                expect(editor::popup_current(owner, index),
                       "menu hit test selects the painted row at either edge");
                if (visible_top > top || visible_bottom < bottom) menu_scroll(popup, wheel);
              }
              if (visible_top == top && visible_bottom == bottom) {
                Fl_Image_Surface surface(popup.w(), popup.h());
                surface.draw(&popup);
                const Pixels pixels(surface);
                expect(pixels.at(3, top + 1) == hot && pixels.at(3, bottom - 2) == hot &&
                           pixels.at(3, top) == ink.accent &&
                           pixels.at(3, bottom - 1) == ink.accent,
                       "menu paint has the same first and last pixels as the hit rectangle");
              }
            } else
              expect(!bounds, "scrolled-out menu rows have no a11y rectangle");
            if (divided(index) && bottom >= edge && bottom < popup.h() - edge) {
              menu_move(popup, 3, bottom);
              bool hit = false;
              for (int i = 0; i < count; ++i) hit |= editor::popup_current(owner, i);
              Fl_Image_Surface surface(popup.w(), popup.h());
              surface.draw(&popup);
              expect(!hit && Pixels(surface).at(3, bottom) == ink.divider,
                     "painted separator pixel is not a row or hit target, even after scrolling");
            }
            top = bottom + (divided(index) ? edge : 0);
          }
        }
      }};
  probe.track([&] { editor::track_editor_popup(choice); });
}

// The wheel moves rows under a still pointer. A release chooses only the row
// that is both selected and still there.
void popup_press(Fl_Window &document, const int body) {
  constexpr int initial = 3, pressed = 5, lines = 2;
  int left{}, top{}, width{}, height{};
  Fl::screen_work_area(left, top, width, height, document.x(), document.y());
  const int count = height / (body == 12 ? 24 : 28) + 7;
  const auto choose = [&](const std::function<void(Fl_Menu_ &, Fl_Window &, int, int)> &act) {
    Fl_Group::current(&document);
    editor::EditorChoice choice(180, 55, 168, kit::metric(Metric::combo_height));
    Fl_Group::current(nullptr);
    choice.textsize(static_cast<Fl_Fontsize>(body));
    for (int i = 0; i < count; ++i) choice.add(("Entry " + std::to_string(i + 1)).c_str());
    choice.value(initial);
    const int click = Fl::event_is_click();
    MenuProbe probe{document, [&](Fl_Menu_ &owner, Fl_Window &popup) {
                      menu_scroll(popup, -count);
                      const auto row = editor::popup_item_bounds(owner, pressed);
                      if (!expect(row.has_value(), "the pressed row is visible")) return;
                      const int x = popup.w() / 2;
                      const int y = row->y + row->height / 2 + document.y_root() - popup.y();
                      Fl::event_is_click(1);
                      menu_pointer(popup, FL_PUSH, x, y);
                      expect(editor::popup_current(owner, pressed), "a press selects its row");
                      act(owner, popup, x, y);
                    }};
    probe.track([&] { editor::track_editor_popup(choice); });
    Fl::event_is_click(click);
    return choice.value();
  };
  const int pitch = body == 12 ? 24 : 28;
  expect(choose([](Fl_Menu_ &, Fl_Window &popup, const int x, const int y) {
           menu_pointer(popup, FL_RELEASE, x, y);
         }) == pressed,
         "a press and release choose the row");
  expect(choose([](Fl_Menu_ &owner, Fl_Window &popup, const int x, const int y) {
           menu_scroll(popup, lines);
           menu_pointer(popup, FL_RELEASE, x, y);
           expect(editor::popup_owner() == &owner,
                  "a release over a scrolled row keeps the menu open");
         }) == initial,
         "a row the wheel moved away is not chosen");
  expect(choose([](Fl_Menu_ &owner, Fl_Window &popup, const int x, const int y) {
           menu_scroll(popup, lines);
           menu_pointer(popup, FL_RELEASE, x, y);
           menu_pointer(popup, FL_PUSH, x, y);
           expect(editor::popup_current(owner, pressed + lines),
                  "the next press selects the scrolled row");
           menu_pointer(popup, FL_RELEASE, x, y);
         }) == pressed + lines,
         "the next press chooses the row it shows");
  expect(choose([](Fl_Menu_ &, Fl_Window &popup, const int x, const int y) {
           menu_scroll(popup, lines);
           menu_scroll(popup, -lines);
           menu_pointer(popup, FL_RELEASE, x, y);
         }) == pressed,
         "a row scrolled back under the pointer is chosen");
  expect(choose([pitch](Fl_Menu_ &, Fl_Window &popup, const int x, const int y) {
           Fl::event_is_click(0);
           menu_pointer(popup, FL_DRAG, x, y + pitch);
           menu_pointer(popup, FL_RELEASE, x, y + pitch);
         }) == pressed + 1,
         "a drag chooses the row it ends on");
  expect(choose([](Fl_Menu_ &owner, Fl_Window &popup, int, const int y) {
           Fl::event_is_click(0);
           menu_pointer(popup, FL_DRAG, -20, y);
           menu_pointer(popup, FL_RELEASE, -20, y);
           expect(editor::popup_owner() == &owner, "a drag that ends outside keeps the menu open");
           menu_pointer(popup, FL_PUSH, -20, y);
           expect(!editor::popup_owner(), "a press outside dismisses the menu");
         }) == initial,
         "a drag outside and an outside press choose nothing");
  expect(choose([](Fl_Menu_ &, Fl_Window &popup, int, int) {
           menu_scroll(popup, lines);
           const int key = Fl::e_keysym;
           Fl::e_keysym = FL_Enter;
           popup.handle(FL_KEYBOARD);
           Fl::e_keysym = key;
         }) == pressed,
         "Enter chooses the selected row wherever it scrolled");
}

void menu_mark_gutter(Fl_Window &document, editor::EditorMenuBar &bar, const int body) {
  const std::string name = "mark gutter body-" + std::to_string(body);
  const int edge = kit::metric(Metric::outline);
  const int margin = kit::metric(Metric::margin);
  const int mark = kit::metric(Metric::checkbox);
  const int trail = kit::metric(Metric::gap_dialog);
  // The mark, then the space a check box leaves before its label.
  const int slot = mark + kit::metric(Metric::gap_dialog);
  Fl_Group::current(&document);
  editor::EditorChoice marked(120, 95, 100, kit::metric(Metric::combo_height));
  editor::EditorChoice plain(120, 130, 100, kit::metric(Metric::combo_height));
  Fl_Group::current(nullptr);
  marked.textsize(static_cast<Fl_Fontsize>(body));
  plain.textsize(static_cast<Fl_Fontsize>(body));
  // Common-prefix labels (FLTK add() replaces duplicate labels): the plain
  // row is widest, so the popup width must measure its level gutter to fit.
  marked.add("Mode A plain widest label", 0, nullptr, nullptr, 0);
  marked.add("Mode B", 0, nullptr, nullptr, FL_MENU_TOGGLE);
  marked.add("Mode C", FL_CTRL | 'm', nullptr, nullptr, FL_MENU_TOGGLE);
  marked.add("Mode D", 0, nullptr, nullptr, FL_MENU_RADIO);
  marked.mode(2, FL_MENU_TOGGLE | FL_MENU_VALUE);
  marked.mode(3, FL_MENU_RADIO | FL_MENU_VALUE);
  plain.add("Mode A plain widest label", 0, nullptr, nullptr, 0);
  plain.add("Mode C", FL_CTRL | 'm', nullptr, nullptr, 0);
  // popup_item_bounds is document-relative; painted surfaces are window-local.
  const auto local_row = [&](Fl_Window &popup, const EditorBounds &bounds) {
    return EditorBounds{bounds.x + document.x_root() - popup.x(),
                        bounds.y + document.y_root() - popup.y(), bounds.width, bounds.height};
  };
  // Label span tolerant of subpixel antialiasing: any pixel well away from
  // the row's own background (fill, or hover when highlighted), sampled at
  // the row corner where no glyph or mark can reach. Search stays one pixel
  // inside the row so an accent state outline cannot pose as label ink.
  const auto glyph_span = [](const Pixels &pixels, const EditorBounds &row, const int skip_left,
                             const int limit_x) {
    const std::uint32_t background = pixels.at(row.x + 1, row.y + 1);
    const auto channel = [](const std::uint32_t color, const unsigned shift) {
      return static_cast<int>((color >> shift) & 0xffU);
    };
    const auto away = [&](const std::uint32_t color) {
      return std::abs(channel(color, 16U) - channel(background, 16U)) > 48 ||
             std::abs(channel(color, 8U) - channel(background, 8U)) > 48 ||
             std::abs(channel(color, 0U) - channel(background, 0U)) > 48;
    };
    std::optional<std::pair<int, int>> span;
    const int begin_x = std::max(row.x + skip_left, row.x + 1);
    for (int y = row.y + 1; y < row.y + row.height - 1; ++y)
      for (int x = begin_x; x < std::min(limit_x, row.x + row.width - 1); ++x)
        if (away(pixels.at(x, y))) {
          if (!span)
            span = std::pair{x, x};
          else {
            span->first = std::min(span->first, x);
            span->second = std::max(span->second, x);
          }
        }
    return span;
  };
  std::optional<int> marked_label_x;
  int marked_width{};
  {
    const auto ink = kit::menu_ink(EditorRole::edit);
    MenuProbe probe{
        document, [&](Fl_Menu_ &owner, Fl_Window &popup) {
          expect(&owner == &marked, name + " marked fixture opens its popup");
          Fl_Image_Surface surface(popup.w(), popup.h());
          surface.draw(&popup);
          const Pixels pixels(surface);
          // Search shortcut ink only in the trail zone: in palettes where the
          // secondary ink approaches the text ink, label fringe could otherwise
          // pose as the shortcut's first pixel.
          fl_font(marked.textfont(), static_cast<Fl_Fontsize>(body));
          const int shortcut_px = static_cast<int>(std::ceil(fl_width("Ctrl+M")));
          const int shortcut_skip = std::max(0, popup.w() - 2 * edge - trail - shortcut_px - 4);
          std::optional<int> common;
          for (int index = 0; index < 4; ++index) {
            const auto bounds = editor::popup_item_bounds(owner, index);
            if (!expect(bounds.has_value(), name + " every marked row is visible")) continue;
            const auto row = local_row(popup, *bounds);
            const int skip = index == 0 ? 0 : margin + mark;
            // Secondary ink has no solid core pixel at this size on grayscale
            // rasterizers, so bound the shortcut by background difference in
            // the trail zone instead of exact secondary ink.
            const auto shortcut_span =
                index == 2 ? glyph_span(pixels, row, shortcut_skip, row.x + row.width)
                           : std::nullopt;
            const auto label = glyph_span(pixels, row, skip,
                                          shortcut_span ? shortcut_span->first : row.x + row.width);
            if (expect(label.has_value(), name + " Mode label paints in text ink")) {
              if (!common) {
                common = label->first;
                marked_label_x = label->first;
              }
              expect(label->first == *common, name + " plain/toggle/radio labels share one start");
              expect(label->first >= row.x + margin + slot,
                     name + " a mark does not touch the text");
            }
            const EditorBounds square{row.x + margin, row.y, mark, row.height};
            if (index == 2)
              expect(has_color(pixels, ink.text, square),
                     name + " checked toggle paints its tick in the gutter");
            else
              expect(!has_color(pixels, ink.text, square),
                     name + " gutter stays empty unless a mark is checked");
            if (index == 3)
              expect(has_color(pixels, ink.accent, square),
                     name + " checked radio paints its dot in the gutter");
            if (index == 2) {
              expect(shortcut_span.has_value() && label.has_value() &&
                         shortcut_span->first > label->second &&
                         shortcut_span->second <= popup.w() - edge - trail,
                     name + " shortcut fits inside the measured width");
            }
          }
          marked_width = popup.w();
          int height{};
          const kit::MenuLabel widest{"Mode A plain widest label", marked.textfont(),
                                      static_cast<Fl_Fontsize>(body)};
          const int with_slot = kit::menu_row_width(widest, {.mark_slot = true}, height);
          const int without_slot = kit::menu_row_width(widest, {}, height);
          expect(popup.w() - 2 * edge >= with_slot && with_slot - without_slot == slot,
                 name + " popup width measures the level gutter on the widest plain row");
        }};
    probe.track([&] { editor::track_editor_popup(marked); });
  }
  {
    MenuProbe probe{
        document, [&](Fl_Menu_ &owner, Fl_Window &popup) {
          expect(&owner == &plain && marked_label_x.has_value(),
                 name + " unmarked fixture opens after the marked level");
          Fl_Image_Surface surface(popup.w(), popup.h());
          surface.draw(&popup);
          const Pixels pixels(surface);
          for (int index = 0; index < 2; ++index) {
            const auto bounds = editor::popup_item_bounds(owner, index);
            if (!expect(bounds.has_value(), name + " every unmarked row is visible")) continue;
            const auto row = local_row(popup, *bounds);
            const auto label = glyph_span(pixels, row, 0, row.x + row.width);
            expect(label.has_value() && marked_label_x.has_value() &&
                       label->first == *marked_label_x - slot,
                   name + " unmarked level has no gutter (labels start one gutter earlier)");
          }
          expect(marked_width > 0 && popup.w() == marked_width - slot,
                 name + " unmarked popup is exactly one gutter narrower");
        }};
    probe.track([&] { editor::track_editor_popup(plain); });
  }
  // A fixture-only submenu exercises radio gutters independently of Options.
  bar.add("&Sample/&Text size/&100 %", 0, nullptr, nullptr, FL_MENU_RADIO | FL_MENU_VALUE);
  bar.add("&Sample/&Text size/115 %", 0, nullptr, nullptr, FL_MENU_RADIO);
  bar.add("&Sample/&Text size/130 %", 0, nullptr, nullptr, FL_MENU_RADIO);
  const int view_title = bar.find_index("&Sample");
  int text_size = -1, first_size = -1;
  for (int i = 0; i < bar.size() - 1; ++i) {
    const char *label = bar.menu()[i].label();
    if (!label) continue;
    if (label[0] == '&') ++label;
    if (std::strcmp(label, "Text size") == 0) text_size = i;
    if (std::strcmp(label, "100 %") == 0) first_size = i;
  }
  if (expect(view_title >= 0 && text_size > view_title && first_size == text_size + 1,
             name + " fixture exposes a radio submenu")) {
    MenuProbe probe{
        document, [&](Fl_Menu_ &owner, Fl_Window &popup) {
          const auto opener = editor::popup_item_bounds(owner, text_size);
          if (!expect(opener.has_value(), name + " Text size opener is visible")) return;
          const auto opener_local = local_row(popup, *opener);
          menu_move(popup, opener_local.x + 2, opener_local.y + 2);
          expect(editor::popup_current(owner, text_size),
                 name + " Text size opener can be highlighted");
          expect(dynamic_cast<Fl_Double_Window *>(&popup) != nullptr,
                 name + " menu is double buffered");
          popup.clear_damage();
          menu_move(popup, opener_local.x + 3, opener_local.y + 3);
          expect(!popup.damage() && editor::popup_item_bounds(owner, first_size).has_value(),
                 name + " moving within the opener keeps the submenu without repainting");
          const int keysym = Fl::e_keysym;
          Fl::e_keysym = FL_Right;
          popup.handle(FL_KEYBOARD);
          Fl::e_keysym = keysym;
          // Fl::grab() stays at the first level; identify the shown nested window
          // by the root point of its first row instead.
          const auto first = editor::popup_item_bounds(owner, first_size);
          Fl_Window *child = nullptr;
          if (expect(first.has_value(), name + " Right exposes the nested rows")) {
            const int rx = first->x + document.x_root(), ry = first->y + document.y_root();
            int best_area = -1;
            for (auto *candidate = Fl::first_window(); candidate;
                 candidate = Fl::next_window(candidate)) {
              if (candidate == &popup || candidate == &document || !candidate->shown()) continue;
              if (rx >= candidate->x() && rx < candidate->x() + candidate->w() &&
                  ry >= candidate->y() && ry < candidate->y() + candidate->h()) {
                const int area = candidate->w() * candidate->h();
                if (!child || area < best_area) {
                  child = candidate;
                  best_area = area;
                }
              }
            }
            expect(child && editor::popup_document_window(child) == &document,
                   name + " nested level is a shown transient of the document");
          }
          if (!child) return;
          Fl_Image_Surface surface(child->w(), child->h());
          surface.draw(child);
          const Pixels pixels(surface);
          std::optional<int> common;
          for (int i = 0; i < 3; ++i) {
            const auto bounds = editor::popup_item_bounds(owner, first_size + i);
            if (!expect(bounds.has_value(), name + " nested radio row is visible")) continue;
            const auto row = local_row(*child, *bounds);
            const auto label = glyph_span(pixels, row, margin + mark, row.x + row.width);
            if (expect(label.has_value(), name + " nested radio label paints in text ink")) {
              if (!common) common = label->first;
              // Thin '1' stems antialias to slightly different core columns on
              // hover vs fill backgrounds; a missing gutter would shift by a mark.
              expect(std::abs(label->first - *common) <= 2,
                     name + " nested radio labels share one start");
            }
          }
          Fl::e_keysym = FL_Left;
          popup.handle(FL_KEYBOARD);
          Fl::e_keysym = keysym;
          expect(!editor::popup_item_bounds(owner, first_size).has_value() &&
                     editor::popup_item_bounds(owner, text_size).has_value(),
                 name + " Left closes only the nested level");
        }};
    probe.track([&] { editor::track_editor_popup(bar, view_title); });
  }
  if (view_title >= 0) bar.remove(view_title);
}

void menu_mode(editor::EditorApp &app, editor::EditorMenuBar &bar,
               const editor::EditorAppearance &appearance, const bool contrast,
               const std::string &name) {
  const int body = kit::body();
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(contrast);
#endif
  auto &window = *app.main_window();
  bar.textsize(static_cast<Fl_Fontsize>(body));
  editor::apply_editor_appearance(appearance, window, nullptr, nullptr);
  const auto &palette = editor::editor_style_contrast_palette();
  expect(palette.has_value() == contrast, name + " requested menu palette is active");
  const auto tokens = editor::current_editor_tokens();
  const bool system = appearance.theme == EditorTheme::system && !contrast;
  const auto disabled = system ? kit::rgb_of(fl_inactive(FL_FOREGROUND_COLOR)) : tokens.disabled;
  const auto expected = [&](EditorRole role) {
    const auto index = static_cast<std::size_t>(role);
    const auto &parts = appearance.overrides[index];
    const auto fill = palette ? palette->roles[index].fill
                              : parts.fill.value_or(role == EditorRole::toolbar ? tokens.background
                                                                                : tokens.input);
    const auto hover =
        contrast ? fill
                 : parts.hover.value_or(system                        ? fill
                                        : role == EditorRole::toolbar ? tokens.button_hover
                                                                      : tokens.row_hover);
    return ExpectedMenu{fill, hover, contrast ? disabled : parts.disabled.value_or(disabled),
                        palette ? tokens.border
                                : parts.border.value_or(editor::control_border(fill))};
  };
  const auto tool_ink = kit::menu_ink(EditorRole::toolbar),
             edit_ink = kit::menu_ink(EditorRole::edit);
  const auto tool = expected(EditorRole::toolbar), edit = expected(EditorRole::edit);
  expect(tool_ink.state_outline == (system || contrast) &&
             edit_ink.state_outline == (system || contrast) &&
             tool_ink.secondary == tokens.secondary &&
             tool_ink.divider == (system ? disabled : tokens.divider) &&
             tool_ink.accent == tokens.accent && tool_ink.disabled == tool.disabled,
         name + " menu ink is resolved by role and theme");
  const auto id = name + "-body-" + std::to_string(body);
  menu_painter_contract(body, tool_ink, name);
  menu_title_contract(body, tool_ink, name);
  const int title = bar.find_index("&File");
  if (expect(title >= 0, "File menu is present")) {
    MenuProbe file{window, [&](Fl_Menu_ &owner, Fl_Window &popup) {
                     capture_popup(window, owner, popup, title + 1, tool_ink, tool, id + "-file",
                                   title);
                   }};
    file.track([&] { editor::track_editor_popup(bar, title); });
  }
  expect(bar.find_index("&View") < 0, "there is no redundant View menu");
  const int view = bar.find_index("&Help");
  if (expect(view >= 0, "Help menu is present")) {
    MenuProbe view_probe{window, [&](Fl_Menu_ &owner, Fl_Window &popup) {
                           capture_popup(window, owner, popup, view + 1, tool_ink, tool,
                                         id + "-help", view);
                         }};
    view_probe.track([&] { editor::track_editor_popup(bar, view); });
  }
  const int edit_reason = bar.find_index("&Edit");
  auto &menus = *editor::EditorAppTestAccess::menus(app);
  if (!app.session.has_document()) {
    // The menu fixture starts document-less; a fresh draft is the ungrouped
    // single-cooldown bar the disabled Split probes expect.
    app.command(editor::EditorCommand::new_profile);
    menus.update();
  }
  if (expect(edit_reason >= 0, "Edit menu is present for the Split reason") &&
      expect(app.session.has_document(), name + " the menu fixture has a profile open")) {
    const void *split_token{};
    // One extraction for every Edit probe: Split's row in popup pixels.
    // `reason` is the text expected in the trailing slot; empty is the
    // enabled row, which paints no reason.
    const auto probe_split = [&](const std::string_view suffix, const std::string_view reason,
                                 const std::string &what, const bool stale_check) {
      MenuProbe probe{
          window, [&](Fl_Menu_ &owner, Fl_Window &popup) {
            const int split =
                owner.find_index(editor::command_spec(editor::EditorCommand::split_bars).menu_path);
            if (!expect(split >= 0, name + " Split grouped bars is in Edit")) return;
            split_token = owner.menu()[split].user_data();
            if (!expect(app.command_enabled(editor::EditorCommand::split_bars) == reason.empty() &&
                            (owner.menu()[split].active() != 0) == reason.empty() &&
                            bar.menu_item_description(split) == reason,
                        what))
              return;
            const auto bounds = editor::popup_item_bounds(owner, split);
            if (!expect(bounds.has_value(), name + " Split row is visible")) return;
            const int inset = kit::metric(Metric::gap_dialog);
            const EditorBounds row{bounds->x + window.x_root() - popup.x(),
                                   bounds->y + window.y_root() - popup.y(), bounds->width,
                                   bounds->height};
            Fl_Image_Surface surface(popup.w(), popup.h());
            surface.draw(&popup);
            const Pixels pixels(surface);
            fl_font(owner.textfont(), owner.textsize());
            const std::string_view shown =
                reason.empty() ? "Needs a bar with multiple cooldowns only." : reason;
            const int reason_px = static_cast<int>(std::ceil(fl_width(std::string(shown).c_str())));
            const int reason_right = row.x + row.width - inset;
            std::string split_label;
            for (const char *p = owner.menu()[split].label(); p && *p; ++p)
              if (*p != '&') split_label += *p;
            const int label_px = static_cast<int>(std::ceil(fl_width(split_label.c_str())));
            const int label_x = row.x + kit::metric(Metric::margin);
            // Trailing strip measured from the label's end: exact-ink absence is
            // only meaningful where no label glyph fringe can reach (under Xft
            // the fringe blends pass through the disabled gray on gray themes).
            const int strip_x = std::max(reason_right - reason_px - 4, label_x + label_px + 2);
            const auto ink_count = [&](const int x0, const int y0, const int wdt, const int hgt,
                                       const std::uint32_t ink) {
              int count = 0;
              for (int y = y0; y < y0 + hgt; ++y)
                for (int x = x0; x < x0 + wdt; ++x) count += pixels.at(x, y) == ink;
              return count;
            };
            if (!reason.empty()) {
              const EditorBounds slot{reason_right - reason_px, row.y, reason_px, row.height};
              if (!expect(
                      matches_disabled_reason(pixels, slot, tool_ink, owner, std::string(reason)),
                      id + std::string(suffix) +
                          " disabled Split paints its reason in disabled ink"))
                return;
              expect(label_x + label_px + inset <= reason_right - reason_px + 2,
                     name + " Split label and reason do not overlap");
              const int split_count = ink_count(strip_x, row.y, reason_right + 4 - strip_x,
                                                row.height, tool_ink.disabled);
              for (int i = 0; i < owner.size() - 1; ++i) {
                if (i == split || !owner.menu()[i].active()) continue;
                const auto other = editor::popup_item_bounds(owner, i);
                if (!other) continue;
                const EditorBounds other_row{other->x + window.x_root() - popup.x(),
                                             other->y + window.y_root() - popup.y(), other->width,
                                             other->height};
                std::string other_label;
                for (const char *p = owner.menu()[i].label(); p && *p; ++p)
                  if (*p != '&') other_label += *p;
                const int other_label_px =
                    static_cast<int>(std::ceil(fl_width(other_label.c_str())));
                const int other_x =
                    std::max(other_row.x + other_row.width - inset - reason_px - 4,
                             other_row.x + kit::metric(Metric::margin) + other_label_px + 2);
                const int other_w = other_row.x + other_row.width - inset + 4 - other_x;
                if (other_w <= 0) continue;
                const int other_disabled =
                    ink_count(other_x, other_row.y, other_w, other_row.height, tool_ink.disabled);
                const int other_secondary =
                    ink_count(other_x, other_row.y, other_w, other_row.height, tool_ink.secondary);
                // Fringe blends may reach the disabled gray, but a painted
                // reason dwarfs them and carries no secondary shortcut ink.
                expect(other_disabled <= other_secondary + 8 && other_disabled < split_count + 8,
                       name + " only the disabled Split row paints a trailing reason (row " +
                           std::to_string(i) + ": disabled=" + std::to_string(other_disabled) +
                           " secondary=" + std::to_string(other_secondary) +
                           " split=" + std::to_string(split_count) + ")");
              }
            } else {
              expect(!has_color(pixels, tool_ink.disabled,
                                {strip_x, row.y, reason_right + 4 - strip_x, row.height}),
                     name + " enabled Split paints no reason");
            }
            if (stale_check) {
              // Description only: no flag, label, or fixture change. The open
              // session's snapshot must notice and cancel.
              bar.set_item_description(split_token, "Needs a bar with a different shape.");
              expect(bar.menu_item_description(split) == "Needs a bar with a different shape." &&
                         !owner.menu()[split].active() && editor::popup_owner() == nullptr,
                     name + " a reason-only change cancels the stale popup session");
            }
          }};
      probe.track([&] { editor::track_editor_popup(bar, edit_reason); });
    };
    probe_split("-split-reason", "Needs a bar with multiple cooldowns only.",
                name + " Split grouped bars is disabled with its reason", true);
    if (split_token)
      bar.set_item_description(split_token, "Needs a bar with multiple cooldowns only.");
    menus.update();
    const auto seeded = app.session.edit([](auto &profile) {
      profile.game.executable_name = "fixture.exe";
      auto second = profile.cooldowns.front();
      second.id = "other";
      second.name = "Other ability";
      profile.cooldowns.push_back(std::move(second));
      profile.panels.front().cooldown_ids.emplace_back("other");
    });
    if (expect(!seeded, name + " seed a grouped bar for the enabled Split capture" +
                            (seeded ? ": " + *seeded : ""))) {
      menus.update();
      probe_split("-split-enabled", "", name + " enabled Split grouped bars carries no reason",
                  false);
      app.command(editor::EditorCommand::undo);
      menus.update();
    }
    const auto path = app.session.document().path();
    app.session.close_document();
    menus.update();
    probe_split("-split-no-profile", "Open a profile first.",
                name + " with no profile Split grouped bars asks for one", false);
    if (!path.empty()) {
      expect(!app.session.open_path(path) && app.session.has_document(),
             name + " the fixture profile reopens");
    } else {
      app.command(editor::EditorCommand::new_profile);
      expect(app.session.has_document(), name + " a fresh draft reopens for later modes");
    }
    menus.update();
  }
  const int tools = bar.find_index("&Tools");
  if (expect(tools >= 0, "Tools menu is present")) {
    MenuProbe tools_probe{window, [&](Fl_Menu_ &owner, Fl_Window &popup) {
                            capture_popup(window, owner, popup, tools + 1, tool_ink, tool,
                                          id + "-tools", tools);
                          }};
    tools_probe.track([&] { editor::track_editor_popup(bar, tools); });
  }
  MenuProbe context{window, [&](Fl_Menu_ &owner, Fl_Window &popup) {
                      int selected = -1;
                      for (int i = 0; i < owner.size() - 1; ++i)
                        if (owner.menu()[i].active()) {
                          selected = i;
                          break;
                        }
                      if (expect(selected >= 0, "context has an enabled command"))
                        capture_popup(window, owner, popup, selected, tool_ink, tool,
                                      id + "-context", -1);
                    }};
  // A draft has a name to edit but no file to delete. Exercise disabled
  // ink on its row; empty space only offers the two creation commands.
  const auto open_profiles = [&](bool row) {
    app.show_context_menu(editor::EditorMenuContext::profiles, row, EditorBounds{70, 72, 0, 0});
  };
  context.track([&] { open_profiles(true); });
  MenuProbe empty{window, [&](Fl_Menu_ &owner, Fl_Window &) {
                    expect(owner.size() == 3 && owner.find_index("&New profile") == 0 &&
                               owner.find_index("&Import pack or JSON...") == 1 &&
                               owner.menu()[0].active() && owner.menu()[1].active() &&
                               editor::popup_item_bounds(owner, 0) &&
                               editor::popup_item_bounds(owner, 1),
                           name + " empty profile space shows only enabled New and Import rows");
                  }};
  empty.track([&] { open_profiles(false); });
  Fl_Group::current(&window);
  editor::EditorChoice choice(72, 95, 180, kit::metric(Metric::combo_height));
  Fl_Group::current(nullptr);
  choice.textsize(static_cast<Fl_Fontsize>(body));
  choice.add("Nearest|Automatic|Manual");
  choice.value(1);
  MenuProbe dropdown{window, [&](Fl_Menu_ &owner, Fl_Window &popup) {
                       capture_popup(window, owner, popup, 1, edit_ink, edit, id + "-dropdown", -1);
                     }};
  dropdown.track([&] { editor::track_editor_popup(choice); });
}

#ifdef _WIN32
// Opens a menu, gives its pane the window focus, then gives it to another window.
struct MenuFocusLoss {
  HWND other{};
  bool focused{}, stuck{};

  static void enter(void *data) {
    auto &loss = *static_cast<MenuFocusLoss *>(data);
    if (const auto *pane = Fl::grab()) {
      (void)::SetFocus(fl_xid(pane));
      loss.focused = ::GetFocus() == fl_xid(pane);
    }
    Fl::add_timeout(.1, leave, data);
  }
  static void leave(void *data) { (void)::SetFocus(static_cast<MenuFocusLoss *>(data)->other); }
  static void give_up(void *data) {
    static_cast<MenuFocusLoss *>(data)->stuck = true;
    const int key = Fl::e_keysym;
    Fl::e_keysym = FL_Escape;
    if (auto *pane = Fl::grab()) (void)pane->handle(FL_KEYBOARD);
    Fl::e_keysym = key;
  }

  void track(const std::string &name, const std::function<void()> &open) {
    focused = stuck = false;
    Fl::add_timeout(0.0, enter, this);
    Fl::add_timeout(3.0, give_up, this);
    open();
    for (const auto step : {enter, leave, give_up}) Fl::remove_timeout(step, this);
    expect(focused, name + " takes the window focus");
    expect(!stuck && !Fl::grab() && !editor::popup_owner(),
           name + " closes when another window takes the focus from it");
  }
};
#endif
} // namespace

#ifdef _WIN32
void windows_fltk_nested_menu_uia() {
  namespace uia = layerc::test::uia_text;
  uia::Apartment sta(COINIT_APARTMENTTHREADED);
  if (!uia::ok(sta.result, "initialize the editor COM STA")) return;
  const layerc::test::EditorTestEnvironment store("layerc-uia-menu",
                                                  layerc::test::EditorTestScope::widget);
  editor::install_editor_style();
  editor::EditorApp app;
  app.build();
  app.show();
  app.command(editor::EditorCommand::new_profile);
  auto &window = *app.main_window();
  auto *name = editor::EditorAppTestAccess::name(app);
  if (!expect(name && name->take_focus(), "focus the Profile name field before opening Edit") ||
      !expect(app.sync_accessibility(), "publish the editor's native UIA provider") ||
      !expect(Fl::lock() == 0, "initialize FLTK for the UIA client thread"))
    return;
  Fl::check();
  const HWND hwnd = fl_xid(&window);
  const int original_scale = editor::current_editor_text_scale();
  const auto key = +[](void *data) {
    const int old_key = Fl::e_keysym;
    Fl::e_keysym = *static_cast<const int *>(data);
    if (auto *popup = Fl::grab()) (void)popup->handle(FL_KEYBOARD);
    Fl::e_keysym = old_key;
  };
  int end = FL_End, left = FL_Left, right = FL_Right, escape = FL_Escape;
  // Stands in for another application's window.
  const HWND other = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"other", WS_POPUP, 0, 0, 40, 30,
                                     nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!expect(other != nullptr, "create a window that can take the focus")) return;
  ShowWindow(other, SW_SHOWNOACTIVATE);
  const auto popup_key = [&](int &symbol) {
    expect(Fl::awake(key, &symbol) == 0, "queue a key to the fixture popup");
  };
  std::atomic<bool> done{}, menu_focused{};
  std::jthread client([&] {
    struct Finish {
      Fl_Awake_Handler key;
      int &escape;
      std::atomic<bool> &flag;
      ~Finish() {
        // Every return, including a failed assertion, escapes the nested wait.
        (void)Fl::awake(key, &escape);
        flag.store(true);
      }
    } finish{key, escape, done};
    uia::Client api;
    const auto root = api.root(hwnd);
    if (!expect(api && root, "UIA exposes the production editor")) return;
    const auto edit_menu = uia::find(*api.automation, *root, L"Edit");
    const auto panels = uia::find(*api.automation, *root, L"Panels");
    const auto first = uia::find(*api.automation, *root, L"Add panel");
    const auto prior = uia::find(*api.automation, *root, L"Profile name");
    const auto add_cooldown = uia::find(*api.automation, *root, L"Add cooldown");
    const auto elsewhere = uia::find(*api.automation, *root, L"Application");
    if (!edit_menu || !panels || !first || !prior || !add_cooldown || !elsewhere) return;
    const auto pattern = [](IUIAutomationElement &element) {
      uia::Ref<IUIAutomationExpandCollapsePattern> expansion;
      uia::ok(element.GetCurrentPatternAs(UIA_ExpandCollapsePatternId,
                                          IID_IUIAutomationExpandCollapsePattern,
                                          reinterpret_cast<void **>(expansion.put())),
              "UIA ExpandCollapse pattern");
      return expansion;
    };
    const auto edit_pattern = pattern(*edit_menu);
    const auto panels_pattern = pattern(*panels);
    if (!expect(edit_pattern && panels_pattern, "both menu openers publish ExpandCollapse")) return;
    const auto expanded = [](IUIAutomationExpandCollapsePattern &p, bool open) {
      ExpandCollapseState state{};
      return SUCCEEDED(p.get_CurrentExpandCollapseState(&state)) &&
             state == (open ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed);
    };
    const auto has_focus = [](IUIAutomationElement &element) {
      BOOL flag{};
      return SUCCEEDED(element.get_CurrentHasKeyboardFocus(&flag)) && flag != FALSE;
    };
    const auto offscreen = [](IUIAutomationElement &element, bool hidden) {
      BOOL flag{};
      return SUCCEEDED(element.get_CurrentIsOffscreen(&flag)) && (flag != FALSE) == hidden;
    };
    const auto parent_open = [&] {
      return expanded(*edit_pattern, true) && offscreen(*panels, false);
    };
    const auto child_open = [&] {
      return expanded(*panels_pattern, true) && offscreen(*first, false) && has_focus(*first);
    };
    const auto child_closed = [&] {
      return parent_open() && expanded(*panels_pattern, false) && offscreen(*first, true) &&
             has_focus(*panels);
    };
    if (!uia::ok(edit_pattern->Expand(), "UIA opens Edit") ||
        !expect(uia::wait_for([&] {
                  return parent_open() && expanded(*panels_pattern, false) &&
                         offscreen(*first, true);
                }),
                "Edit opens without exposing the Panels rows"))
      return;
    // UI Automation focuses an element before it expands it, so a row that is
    // not highlighted yet takes another path than one the keyboard reached.
    if (!uia::ok(panels_pattern->Expand(), "UIA opens Panels before any row is highlighted") ||
        !expect(uia::wait_for(child_open), "the first Expand opens Panels and keeps Edit open"))
      return;
    if (!uia::ok(panels_pattern->Collapse(), "UIA collapses Panels again")) return;
    expect(uia::wait_for(child_closed), "Edit stays open after the first Collapse");
    if (!uia::ok(add_cooldown->SetFocus(), "UIA focuses another row of the open menu")) return;
    expect(uia::wait_for([&] { return parent_open() && has_focus(*add_cooldown); }),
           "UIA SetFocus highlights the row and keeps Edit open");
    // FLTK gives the focus back to the menu, and reports the loss as a press far
    // off the screen.
    const auto refocus = +[](void *data) { (void)::SetFocus(static_cast<HWND>(data)); };
    expect(Fl::awake(refocus, hwnd) == 0, "queue the focus change to the editor window");
    popup_key(end);
    expect(uia::wait_for(child_closed), "End selects the last Edit item without opening it");
    if (!uia::ok(panels_pattern->Expand(), "UIA opens the visible Panels submenu") ||
        !expect(uia::wait_for(child_open),
                "UIA reports the visible and focused first panel command"))
      return;
    popup_key(left);
    expect(uia::wait_for(child_closed), "Left closes only Panels and focuses its opener");
    popup_key(right);
    expect(uia::wait_for(child_open), "Right reopens Panels and focuses its first row");
    if (!uia::ok(panels_pattern->Collapse(), "UIA collapses Panels")) return;
    expect(uia::wait_for(child_closed),
           "UIA Collapse preserves Edit and focuses the submenu opener");
    popup_key(escape);
    expect(uia::wait_for([&] {
             return expanded(*edit_pattern, false) && offscreen(*first, true) && has_focus(*prior);
           }),
           "Escape closes Edit and restores Profile name focus");

    // FLTK hands a focus given to the editor on to the newest pane, so the menu
    // itself can hold the window focus.
    const auto focus_menu = +[](void *focused) {
      auto *pane = Fl::modal();
      if (!pane) return;
      (void)::SetFocus(fl_xid(pane));
      static_cast<std::atomic<bool> *>(focused)->store(::GetFocus() == fl_xid(pane));
    };
    const auto edit_closed = [&] {
      return expanded(*edit_pattern, false) && offscreen(*panels, true);
    };
    if (!uia::ok(edit_pattern->Expand(), "UIA opens Edit again") ||
        !expect(uia::wait_for(parent_open), "Edit is open again") ||
        !uia::ok(panels_pattern->Expand(), "UIA opens Panels again") ||
        !expect(uia::wait_for(child_open), "Panels is open again"))
      return;
    // UI Automation's calls overtake queued handlers, so wait for this one.
    if (!expect(Fl::awake(focus_menu, &menu_focused) == 0 &&
                    uia::wait_for([&] { return menu_focused.load(); }),
                "the submenu takes the window focus") ||
        !uia::ok(panels_pattern->Collapse(), "UIA collapses the submenu that has the focus"))
      return;
    expect(uia::wait_for(child_closed), "Edit stays open when a submenu with the focus closes");
    expect(Fl::awake(focus_menu, &menu_focused) == 0 && Fl::awake(refocus, other) == 0,
           "queue the focus change to Edit, then to another window");
    expect(uia::wait_for(edit_closed), "Edit closes when another window takes the focus from it");

    expect(Fl::awake(refocus, hwnd) == 0, "queue the focus change back to the editor");
    if (!uia::ok(edit_pattern->Expand(), "UIA opens Edit a third time") ||
        !expect(uia::wait_for(parent_open), "Edit is open a third time") ||
        !uia::ok(elsewhere->SetFocus(), "UIA focuses a field behind the open menu"))
      return;
    expect(uia::wait_for([&] { return edit_closed() && has_focus(*elsewhere); }),
           "focusing a field ends the menu and reaches the field");

    // What FLTK does when the editor jumps to a screen with another scale.
    const auto distant_press = +[](void *) {
      Fl::e_x_root = 1000000;
      if (auto *pane = Fl::modal()) (void)pane->handle(FL_PUSH);
    };
    if (!uia::ok(edit_pattern->Expand(), "UIA opens Edit a fourth time") ||
        !expect(uia::wait_for(parent_open), "Edit is open a fourth time"))
      return;
    expect(Fl::awake(distant_press) == 0, "queue the press that closes menus");
    expect(uia::wait_for(edit_closed), "Edit closes when its window changes scale");

    const auto to_front = +[](void *data) { (void)SetForegroundWindow(static_cast<HWND>(data)); };
    const bool in_front = Fl::awake(to_front, other) == 0 &&
                          uia::wait_for([&] { return GetForegroundWindow() == other; });
    // A desktop that is not on the screen has no foreground window at all. A
    // hosted runner's desktop is, so there this step always has to run.
    wchar_t hosted[8]{};
    if (!in_front && GetForegroundWindow() == nullptr &&
        GetEnvironmentVariableW(L"GITHUB_ACTIONS", hosted, 8) == 0) {
      std::cout << "Not applicable: this desktop has no foreground window\n";
      return;
    }
    if (!expect(in_front, "another application's window is in front")) return;
    if (!uia::ok(edit_pattern->Expand(), "UIA opens Edit from the background")) return;
    expect(uia::wait_for([&] { return parent_open() && GetForegroundWindow() == hwnd; }),
           "opening a closed menu brings the editor to the front");
  });
  // Bound a broken popup without relying on delivery from the client thread.
  Fl::add_timeout(25.0, key, &escape);
  while (!done.load()) Fl::wait(.01);
  Fl::remove_timeout(key, &escape);
  client.join();
  Fl::check();
  Fl::unlock();
  {
    MenuFocusLoss loss{other};
    (void)::SetFocus(hwnd);
    Fl::check();
    loss.track("a context menu", [&] {
      app.show_context_menu(editor::EditorMenuContext::profiles, false, EditorBounds{70, 72, 0, 0});
    });
    Fl_Group::current(&window);
    editor::EditorChoice choice(72, 95, 180, kit::metric(Metric::combo_height));
    Fl_Group::current(nullptr);
    choice.add("Nearest|Automatic|Manual");
    choice.value(1);
    (void)::SetFocus(hwnd);
    Fl::check();
    loss.track("a drop-down", [&] { editor::track_editor_popup(choice); });
  }
  DestroyWindow(other);
  expect(!Fl::grab() && !editor::popup_owner() &&
             editor::current_editor_text_scale() == original_scale,
         "menu navigation releases tracking without changing text size");
  window.hide();
}
#endif

void fltk_kit_menus_contracts() {
  const layerc::test::EditorTestEnvironment store("layerc-kit-menus",
                                                  layerc::test::EditorTestScope::widget);
  editor::install_editor_style();
  const auto saved = editor::current_editor_style_appearance();
  const int body_before = kit::body();
  const auto font_before = FL_NORMAL_SIZE;
  editor::EditorApp app;
  app.build();
  auto &window = *app.main_window();
  editor::EditorMenuBar *bar = nullptr;
  for (int i = 0; i < window.children() && !bar; ++i)
    bar = dynamic_cast<editor::EditorMenuBar *>(window.child(i));
  if (!expect(bar != nullptr, "document owns an EditorMenuBar")) return;
  window.position(40, 45);
  window.show();
  Fl::check();
  for (const int body : {12, 14}) {
    kit::set_body(body);
    FL_NORMAL_SIZE = static_cast<Fl_Fontsize>(body);
    // The bar was built at the native body size; relayout resizes it (and
    // the rest of the window) to the metrics for this body size.
    app.relayout_main();
    Fl::check();
    for (const auto &[theme, name] :
         {std::pair{EditorTheme::dark, "graphite"}, std::pair{EditorTheme::copper, "copper"},
          std::pair{EditorTheme::system, "system"}}) {
      editor::EditorAppearance appearance;
      appearance.theme = theme;
      menu_mode(app, *bar, appearance, false, name);
    }
#ifdef _WIN32
    menu_mode(app, *bar, {}, true, "contrast");
#endif
    editor::EditorAppearance override;
    override.theme = EditorTheme::copper;
    auto &toolbar = override.overrides[static_cast<std::size_t>(EditorRole::toolbar)];
    toolbar.fill = 0x302539;
    toolbar.hover = 0x462D51;
    toolbar.disabled = 0xDB82B6;
    override.overrides[static_cast<std::size_t>(EditorRole::edit)].hover = 0x2B4C52;
    menu_mode(app, *bar, override, false, "role-overrides");
    override.theme = EditorTheme::system;
    menu_mode(app, *bar, override, false, "system-role-overrides");
#ifdef _WIN32
    menu_mode(app, *bar, override, true, "contrast-ignores-overrides");
    layerc::platform::set_native_high_contrast_override(false);
    editor::apply_editor_appearance({}, window, nullptr, nullptr);
#endif
    popup_geometry(window, body);
    popup_press(window, body);
    menu_mark_gutter(window, *bar, body);
  }
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(std::nullopt);
#endif
  FL_NORMAL_SIZE = font_before;
  kit::set_body(body_before);
  editor::apply_editor_appearance(saved, window, nullptr, nullptr);
  app.relayout_main();
  window.hide();
}
