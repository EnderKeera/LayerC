#include "appearance_window.hpp"
#include "editor_app.hpp"
#include "editor_menus.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "kit/list_browser.hpp"
#include "kit/pointer_state.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#endif

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/fl_draw.H>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>

namespace {
namespace editor = layerc::editor;
namespace kit = editor::kit;
using editor::EditorBounds;
using editor::EditorRole;
using editor::EditorTheme;
using kit::Metric;
using layerc::test::expect;

class PaintWindow final : public Fl_Double_Window {
public:
  using Fl_Double_Window::Fl_Double_Window;
  void paint() {
    clear_damage(FL_DAMAGE_ALL);
    Fl_Window::draw();
  }
};

std::filesystem::path capture_directory() {
  constexpr auto name = "LAYERC_TEST_KIT_LIST_CAPTURES";
#ifdef _WIN32
  const auto size = GetEnvironmentVariableA(name, nullptr, 0);
  if (!size) return {};
  std::string value(size, '\0');
  const auto length = GetEnvironmentVariableA(name, value.data(), size);
  if (length == 0 || length >= size) return {};
  value.resize(length);
  return value;
#else
  const auto *value = std::getenv(name);
  return value ? std::filesystem::path(value) : std::filesystem::path{};
#endif
}

class ListPixels {
public:
  explicit ListPixels(PaintWindow &window) {
    Fl_Image_Surface surface(window.w(), window.h());
    Fl_Surface_Device::push_current(&surface);
    window.paint();
    Fl_Surface_Device::pop_current();
    image_.reset(surface.image());
    if (!expect(image_ && image_->data_w() == window.w() && image_->data_h() == window.h() &&
                image_->d() == 3, "list fixture captures one RGB sample per logical pixel")) {
      image_.reset();
      return;
    }
    stride_ = image_->ld() ? image_->ld() : image_->data_w() * image_->d();
  }

  [[nodiscard]] std::uint32_t at(const int x, const int y) const {
    if (!image_ || x < 0 || y < 0 || x >= image_->data_w() || y >= image_->data_h()) return 0x1000000;
    const auto *p = image_->array + y * stride_ + x * 3;
    return (static_cast<std::uint32_t>(p[0]) << 16U) |
           (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }

  [[nodiscard]] bool has(const EditorBounds &area, const std::uint32_t color) const {
    for (int y = area.y; y < area.y + area.height; ++y)
      for (int x = area.x; x < area.x + area.width; ++x)
        if (at(x, y) == color) return true;
    return false;
  }

  [[nodiscard]] std::optional<int> first_ink_x(const EditorBounds &area, const std::uint32_t fill) const {
    if (!image_) return std::nullopt;
    for (int x = area.x; x < area.x + area.width; ++x)
      for (int y = area.y; y < area.y + area.height; ++y)
        if (at(x, y) != fill) return x;
    return std::nullopt;
  }

  void save(const std::filesystem::path &path) const {
    if (!image_ || path.empty()) return;
    std::ofstream file(path, std::ios::binary);
    file << "P6\n" << image_->data_w() << ' ' << image_->data_h() << "\n255\n";
    for (int y = 0; y < image_->data_h(); ++y)
      file.write(reinterpret_cast<const char *>(image_->array) + y * stride_, image_->data_w() * 3);
    expect(file.good(), "list fixture writes its screenshot");
  }

private:
  std::unique_ptr<Fl_RGB_Image> image_;
  int stride_{};
};

struct RestoreListFixture {
  Fl_Window &window;
  editor::EditorAppearance appearance{editor::current_editor_style_appearance()};
  int body{kit::body()}, visible_focus{Fl::visible_focus()};
  ~RestoreListFixture() {
    kit::clear_pointer_state_for_test();
    Fl::focus(nullptr);
    Fl::visible_focus(visible_focus);
    kit::set_body(body);
#ifdef _WIN32
    layerc::platform::set_native_high_contrast_override(std::nullopt);
#endif
    editor::apply_editor_appearance(appearance, window);
  }
};

void pointer(kit::ListBrowser &rows, const int event, const int x, const int y, const int wheel = 0) {
  const int old_x = Fl::e_x, old_y = Fl::e_y, old_dx = Fl::e_dx, old_dy = Fl::e_dy;
  Fl::e_x = x;
  Fl::e_y = y;
  Fl::e_dx = 0;
  Fl::e_dy = wheel;
  rows.handle(event);
  Fl::e_x = old_x;
  Fl::e_y = old_y;
  Fl::e_dx = old_dx;
  Fl::e_dy = old_dy;
}

std::string name_for(const EditorTheme theme, const int body) {
  return std::string(editor::theme_name(theme)) + "-" + std::to_string(body);
}

void row_states(PaintWindow &window, kit::ListBrowser &rows, const std::string &name,
                const std::filesystem::path &captures) {
  const auto span = rows.row_bounds(1);
  const auto hot_row = rows.row_bounds(2);
  const auto plain_row = rows.row_bounds(3);
  if (!expect(span && hot_row && plain_row, name + " three rows are visible")) return;
  const auto &first = *span;
  const int pitch = kit::metric(Metric::profile_row);
  const int rail = kit::metric(Metric::accent_rail);
  const int inset = rail + kit::metric(Metric::list_text_inset);
  const int focus = kit::metric(Metric::focus_width);
  const int right = first.x + first.width - inset;
  const auto tokens = editor::current_editor_tokens();
  const auto fill = kit::rgb_of(rows.color());
  const auto selection = kit::rgb_of(rows.selection_color());
  const auto ink = kit::control_ink(rows.appearance_role(), fill);
  const bool contrast = editor::editor_style_contrast_palette().has_value();
  const auto &appearance = editor::current_editor_style_appearance();
  const auto &overrides = appearance.overrides[static_cast<std::size_t>(rows.appearance_role())];
  const auto text = kit::rgb_of(rows.textcolor());
  const auto selected_text = contrast ? tokens.on_accent
      : appearance.theme == EditorTheme::system && !overrides.selection && !overrides.text
          ? kit::rgb_of(fl_contrast(rows.textcolor(), rows.selection_color())) : text;
  const auto tops = rows.row_tops();
  const editor::a11y::RowGeometry &geometry = rows;
  const auto reported = geometry.row_bounds(2, tops);
  expect(first.height == pitch && hot_row->y == first.y + pitch && plain_row->y == first.y + 2 * pitch &&
             first.x == rows.x() + kit::metric(Metric::outline), name + " scales the pitch and viewport inset");
  expect(reported && reported->y == hot_row->y && reported->height == pitch &&
             reported->x == first.x && reported->width == first.width &&
             rows.row_at(reported->x, reported->y) == 2 && rows.row_at(reported->x - 1, reported->y) == 0 &&
             rows.row_at(reported->x + reported->width, reported->y) == 0,
         name + " accessible row edges match hit testing and exclude the border and scrollbar");

  rows.value(1);
  Fl::focus(nullptr);
  kit::set_pointer_state_for_test(&rows, nullptr, nullptr);
  pointer(rows, FL_ENTER, right, hot_row->y + pitch / 2);
  const ListPixels body(window);
  expect(body.at(right, first.y + pitch / 2) == selection &&
             body.at(first.x + rail - 1, first.y + pitch / 2) == tokens.accent &&
             body.at(first.x + rail, first.y + pitch / 2) == selection,
         name + " selected row paints the selection fill and exact rail width");
  const auto hover = contrast ? fill : overrides.hover.value_or(ink.state_outline ? fill : tokens.row_hover);
  expect(body.at(right, hot_row->y + pitch / 2) == hover &&
             body.at(right, hot_row->y) == (ink.state_outline ? tokens.accent : hover) &&
             body.at(right, plain_row->y) == fill,
         name + " only the hovered row tints or draws an outline");
  const EditorBounds label{first.x + inset, first.y, 90, first.height};
  const EditorBounds before_label{first.x + rail, first.y, inset - rail, first.height};
  expect(body.has(label, selected_text) && !body.has(before_label, selected_text),
         name + " selected text uses its role ink and starts after the inset");
  const int second_cell = first.x + rows.column_widths()[0];
  const int second_x = second_cell + inset;
  // Small glyphs can be entirely antialiased. Check the empty gutter and first
  // em of the label against the row fill; the first column checks the ink role.
  const auto second_ink = body.first_ink_x({second_cell, first.y, inset + rows.textsize(), first.height}, selection);
  expect(second_ink && *second_ink >= second_x, name + " the second column starts at its own inset");

  Fl::focus(&rows);
  const ListPixels focused(window);
  const int mid = first.y + pitch / 2;
  const auto ring = selection == tokens.accent ? tokens.on_accent : tokens.accent;
  expect(focused.at(first.x + focus - 1, mid) == ring &&
             focused.at(first.x + focus, mid) == selection,
         name + " the focused row replaces its rail with a ring");
  expect(focused.at(right, rows.y() + rows.h() - focus) == tokens.accent,
         name + " the focused list has the accent bottom edge");
  if (!captures.empty()) focused.save(captures / (name + "-rows.ppm"));

  Fl::focus(nullptr);
  rows.deselect();
  rows.deactivate();
  const ListPixels disabled(window);
  expect(disabled.at(right, hot_row->y + pitch / 2) == kit::rgb_of(fl_inactive(rows.color())) &&
             disabled.has(label, ink.disabled), name + " the disabled list drops hover and uses its Disabled ink");
  rows.activate();
  pointer(rows, FL_LEAVE, right, hot_row->y + pitch / 2);
  kit::clear_pointer_state_for_test();
}

void scroll_and_refit(PaintWindow &window, kit::ListBrowser &rows) {
  kit::set_body(12);
  rows.vposition(0);
  rows.deselect();
  static_cast<void>(ListPixels(window));
  const auto first = rows.row_bounds(1);
  const auto second = rows.row_bounds(2);
  if (!expect(first && second && rows.scrollbar.visible(), "wheel fixture shows the vertical scrollbar")) return;
  const auto tokens = editor::current_editor_tokens();
  const int x = first->x + first->width - kit::metric(Metric::list_text_inset), y = second->y + second->height / 2;
  kit::set_pointer_state_for_test(&rows, nullptr, nullptr);
  pointer(rows, FL_ENTER, x, y);
  pointer(rows, FL_MOUSEWHEEL, x, y, 1);
  const ListPixels after(window);
  const int old = rows.vposition();
  const auto clipped = rows.row_bounds(2);
  expect(old == kit::metric(Metric::profile_row) && !rows.row_bounds(1) && clipped &&
             clipped->y == first->y && rows.row_at(x, y) == 3 &&
             after.at(x, y) == tokens.row_hover && after.at(x, first->y + first->height / 2) == tokens.input,
         "wheel scrolling moves the hover to the new row under a still pointer");
  pointer(rows, FL_LEAVE, x, y);
  kit::clear_pointer_state_for_test();
  rows.value(3);
  rows.vposition(old + 3);
  kit::set_body(14);
  static_cast<void>(ListPixels(window));
  const int pitch = kit::metric(Metric::profile_row);
  const auto tops = rows.row_tops();
  const auto resized = rows.row_bounds(2, tops);
  expect(rows.value() == 3 && rows.selected(3) && rows.textsize() == 14 &&
             rows.vposition() == pitch + 3 && resized && resized->y == first->y &&
             resized->height == pitch - 3 && rows.row_at(x, resized->y) == 2,
         "changing the body preserves selection and scrolled row slices");
  rows.value(4);
  expect(rows.selected(4) && !rows.selected(3), "refitting never leaves an old row selected");
}

void dispatch(Fl_Window &window, int event, int x, int y,
              int key = FL_Button + FL_LEFT_MOUSE, int state = 0) {
  const int old_event = Fl::e_number, old_key = Fl::e_keysym, old_original = Fl::e_original_keysym;
  const int old_x = Fl::e_x, old_y = Fl::e_y, old_root_x = Fl::e_x_root, old_root_y = Fl::e_y_root;
  const int old_state = Fl::e_state, old_clicks = Fl::e_clicks, old_length = Fl::e_length;
  Fl::e_keysym = Fl::e_original_keysym = key;
  Fl::e_x = x;
  Fl::e_y = y;
  Fl::e_x_root = window.x_root() + x;
  Fl::e_y_root = window.y_root() + y;
  Fl::e_state = state;
  Fl::e_clicks = 0;
  Fl::e_length = 0;
  Fl::handle(event, &window);
  Fl::e_number = old_event;
  Fl::e_keysym = old_key;
  Fl::e_original_keysym = old_original;
  Fl::e_x = old_x;
  Fl::e_y = old_y;
  Fl::e_x_root = old_root_x;
  Fl::e_y_root = old_root_y;
  Fl::e_state = old_state;
  Fl::e_clicks = old_clicks;
  Fl::e_length = old_length;
}

void select_rows(PaintWindow &window, kit::ListBrowser &rows, kit::ListBrowser &other) {
  struct Selection {
    int count{}, row{}, veto{};
    Fl_Callback_Reason reason{};
  } selection;
  rows.callback([](Fl_Widget *widget, void *data) {
    auto &browser = *static_cast<kit::ListBrowser *>(widget);
    auto &state = *static_cast<Selection *>(data);
    ++state.count;
    state.row = browser.value();
    state.reason = Fl::callback_reason();
    if (state.veto) browser.value(state.veto);
  }, &selection);
  rows.when(FL_WHEN_RELEASE_ALWAYS);

  for (int body : {12, 14}) {
    kit::set_body(body);
    other.vposition(0);
    rows.value(3);
    rows.vposition(kit::metric(Metric::profile_row) + 3);
    static_cast<void>(ListPixels(window));
    const auto row = rows.row_bounds(3);
    const auto item = other.row_bounds(1);
    if (!expect(row && item && row->height == kit::metric(Metric::profile_row) &&
                item->height == kit::metric(Metric::list_row),
                "scrolled profile and ordinary item rows use their own metrics")) break;
    const int x = row->x + row->width / 2, boundary = row->y;
    const auto press = [&](int y) { dispatch(window, FL_PUSH, x, y, FL_Button + FL_LEFT_MOUSE, FL_BUTTON1); };
    selection = {};
    press(boundary - 1);
    dispatch(window, FL_RELEASE, x, boundary - 1);
    expect(rows.value() == 2 && selection.count == 1 && selection.row == 2 &&
               selection.reason == FL_REASON_CHANGED,
           "click one pixel before a scrolled row boundary selects the preceding row");
    rows.vposition(kit::metric(Metric::profile_row) + 3);
    static_cast<void>(ListPixels(window));
    press(boundary);
    dispatch(window, FL_RELEASE, x, boundary);
    expect(rows.value() == 3 && selection.count == 2 && selection.row == 3,
           "click on the scrolled row boundary selects the painted and accessible row");

    press(boundary);
    dispatch(window, FL_DRAG, x, boundary + row->height, FL_Button + FL_LEFT_MOUSE, FL_BUTTON1);
    dispatch(window, FL_RELEASE, x, boundary + row->height);
    expect(rows.value() == 4 && selection.count == 3 && selection.row == 4,
           "drag across a row boundary follows the same half-open geometry");

    rows.when(FL_WHEN_CHANGED);
    selection.veto = 3;
    rows.value(3);
    press(boundary + row->height);
    dispatch(window, FL_RELEASE, x, boundary + row->height);
    expect(rows.value() == 3 && selection.row == 4 && selection.count == 4,
           "an ordinary selection callback can veto and restore the previous row");
    selection.veto = 0;
    rows.when(FL_WHEN_RELEASE_ALWAYS);

    Fl::focus(&rows);
    const int elsewhere_x = item->x + item->width / 2;
    dispatch(window, FL_MOVE, elsewhere_x, item->y);
    dispatch(window, FL_KEYDOWN, elsewhere_x, item->y, FL_Page_Down);
    const int next = rows.value();
    expect(next > 4 && selection.row == next && rows.row_bounds(next) && other.value() == 0,
           "Page Down moves by a visible page in the focused list, not the list under the pointer");
    dispatch(window, FL_KEYDOWN, elsewhere_x, item->y, FL_Page_Up);
    expect(rows.value() == 3 && selection.row == 3 && Fl::focus() == &rows,
           "Page Up reverses the page and retains focus in the list");
  }

  rows.callback(static_cast<Fl_Callback *>(nullptr), nullptr);
}
} // namespace

void fltk_kit_list_browser_contracts() {
  layerc::test::require_fltk_editor_window();
  editor::install_editor_style();
  const layerc::test::EditorTestEnvironment environment("layerc-kit-list", layerc::test::EditorTestScope::widget);
  editor::EditorApp app;
  PaintWindow window(474, 246, "LayerE list row fixture");
  editor::ContextBrowser rows(16, 16, 442, 128, nullptr, app, editor::EditorMenuContext::profiles);
  editor::ContextBrowser empty(16, 154, 442, 76, nullptr, app, editor::EditorMenuContext::cooldowns);
  const int columns[]{190, 0};
  rows.column_widths(columns);
  rows.add("MM @Rules & windows\tClient build");
  rows.add("Raid\tLauncher");
  rows.add("Practice\tEditor fixture");
  for (int i = 0; i < 12; ++i) rows.add("Another profile\tBackground task");
  window.end();
  const RestoreListFixture restore{window};
  Fl::visible_focus(1);
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(false);
#endif
  window.show();
  Fl::check();
  const auto captures = capture_directory();
  for (const int body : {12, 14}) {
    kit::set_body(body);
    for (const auto theme : {EditorTheme::dark, EditorTheme::copper, EditorTheme::system}) {
      editor::EditorAppearance appearance;
      appearance.theme = theme;
      editor::apply_editor_appearance(appearance, window);
      rows.vposition(0);
      static_cast<void>(ListPixels(window));
      row_states(window, rows, name_for(theme, body), captures);
    }
  }

  editor::EditorAppearance custom;
  const auto colors = editor::editor_tokens(custom);
  auto &sidebar = custom.overrides[static_cast<std::size_t>(EditorRole::sidebar)];
  sidebar.fill = colors.panel;
  sidebar.text = colors.warning;
  sidebar.border = colors.accent_2;
  sidebar.hover = colors.pressed;
  sidebar.selection = colors.button_hover;
  sidebar.disabled = colors.subtext;
  editor::apply_editor_appearance(custom, window);
  rows.vposition(0);
  const ListPixels overridden(window);
  expect(overridden.at(rows.x(), rows.y() + rows.h() / 2) == *sidebar.border &&
             kit::rgb_of(rows.color()) == *sidebar.fill && kit::rgb_of(empty.color()) == colors.input,
         "the sidebar gets its own fill and Border, not the Lists colors");
  row_states(window, rows, "sidebar-override", captures);
  custom.theme = EditorTheme::system;
  editor::apply_editor_appearance(custom, window);
  rows.vposition(0);
  row_states(window, rows, "system-sidebar-override", captures);
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(true);
  editor::apply_editor_appearance(custom, window);
  expect(editor::editor_style_contrast_palette().has_value(), "the contrast theme seam reports the palette");
  row_states(window, rows, "contrast", captures);
  layerc::platform::set_native_high_contrast_override(false);
#endif
  editor::apply_editor_appearance(editor::EditorAppearance{}, window);
  scroll_and_refit(window, rows);
  empty.add("An item row");
  select_rows(window, rows, empty);
}
