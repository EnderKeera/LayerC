#include "appearance_window.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "kit/list_browser.hpp"
#include "kit/scrollbar.hpp"
#include "test_support.hpp"

#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#else
#include <cstdlib>
#endif

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Scrollbar.H>
#include <FL/fl_draw.H>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>

namespace {
namespace editor = layerc::editor;
namespace kit = editor::kit;
using editor::EditorTheme;
using kit::Metric;
using layerc::test::expect;

class ScrollPaintWindow final : public Fl_Double_Window {
public:
  using Fl_Double_Window::Fl_Double_Window;
  void paint() {
    clear_damage(FL_DAMAGE_ALL);
    Fl_Window::draw();
  }
};

class ScrollPixels {
public:
  explicit ScrollPixels(ScrollPaintWindow &window) {
    Fl_Image_Surface surface(window.w(), window.h());
    Fl_Surface_Device::push_current(&surface);
    window.paint();
    Fl_Surface_Device::pop_current();
    image_.reset(surface.image());
    if (!expect(image_ && image_->data_w() == window.w() && image_->data_h() == window.h() &&
                image_->d() == 3, "scrollbar fixture reads an RGB image in logical coordinates")) {
      image_.reset();
      return;
    }
    stride_ = image_->ld() ? image_->ld() : image_->data_w() * 3;
  }

  [[nodiscard]] std::uint32_t at(int x, int y) const {
    if (!image_ || x < 0 || y < 0 || x >= image_->data_w() || y >= image_->data_h()) return 0x1000000U;
    const auto *p = image_->array + y * stride_ + x * 3;
    return (static_cast<std::uint32_t>(p[0]) << 16U) |
           (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }

  void save(const std::filesystem::path &dir, const std::string &name) const {
    if (!image_ || dir.empty()) return;
    std::ofstream out(dir / (name + ".ppm"), std::ios::binary);
    out << "P6\n" << image_->data_w() << ' ' << image_->data_h() << "\n255\n";
    for (int y = 0; y < image_->data_h(); ++y)
      out.write(image_->data()[0] + y * stride_, image_->data_w() * 3);
    expect(out.good(), "scrollbar fixture writes " + name);
  }

private:
  std::unique_ptr<Fl_RGB_Image> image_;
  int stride_{};
};

std::filesystem::path capture_dir() {
#ifdef _WIN32
  constexpr auto name = L"LAYERC_TEST_KIT_SCROLLBAR_CAPTURES";
  const auto size = GetEnvironmentVariableW(name, nullptr, 0);
  if (size == 0) return {};
  std::wstring value(size, L'\0');
  const auto length = GetEnvironmentVariableW(name, value.data(), size);
  if (length == 0 || length >= size) return {};
  value.resize(length);
  return value;
#else
  const auto *value = std::getenv("LAYERC_TEST_KIT_SCROLLBAR_CAPTURES");
  return value ? std::filesystem::path(value) : std::filesystem::path{};
#endif
}

template <class F> void pointer(int x, int y, F deliver) {
  const auto old_x = std::exchange(Fl::e_x, x), old_y = std::exchange(Fl::e_y, y);
  const auto old_key = std::exchange(Fl::e_keysym, FL_Button + FL_LEFT_MOUSE);
  deliver();
  Fl::e_keysym = old_key;
  Fl::e_y = old_y;
  Fl::e_x = old_x;
}

void move_pointer(Fl_Window &window, int x, int y) {
  pointer(x, y, [&] { Fl::handle(FL_MOVE, &window); });
}

void scroll_press(Fl_Scrollbar &bar, int event, int axis, bool horizontal) {
  const int x = horizontal ? axis : bar.x() + bar.w() / 2;
  const int y = horizontal ? bar.y() + bar.h() / 2 : axis;
  pointer(x, y, [&] { bar.handle(event); });
}

void geometry_and_drag(int body) {
  const int thickness = body, thumb = body == 12 ? 6 : 7;
  for (const bool horizontal : {false, true}) {
    for (const bool end_zones : {false, true}) {
      const int length = (end_zones ? 10 : 2) * thickness;
      const int end = end_zones ? thickness : 0;
      const int extent = end_zones ? 2 * thickness : thickness / 2 + 1;
      const int room = length - 2 * end - extent;
      Fl_Scrollbar bar(17, 23, horizontal ? length : thickness, horizontal ? thickness : length);
      if (horizontal) bar.type(FL_HORIZONTAL);
      bar.value(0, 25, 0, 100);
      const int origin = horizontal ? bar.x() : bar.y();
      for (const int value : {0, 30, 75}) {
        bar.value(value);
        const auto g = kit::scrollbar_geometry(bar, false);
        const int start = origin + end + (room * value + 37) / 75;
        expect((horizontal ? g.thumb.x : g.thumb.y) == start &&
                   (horizontal ? g.thumb.width : g.thumb.height) == extent &&
                   (horizontal ? g.thumb.height : g.thumb.width) == thumb &&
                   (horizontal ? g.edge.y : g.edge.x) == (horizontal ? bar.y() : bar.x()) + thickness - 1,
               "thumb is placed in the toolkit drag range and the edge faces the content");
      }
      bar.value(30);
      const auto g = kit::scrollbar_geometry(bar, true);
      const int centre = horizontal ? g.thumb.x + g.thumb.width / 2 : g.thumb.y + g.thumb.height / 2;
      scroll_press(bar, FL_PUSH, centre, horizontal);
      expect(bar.value() == 30, "pressing the painted thumb does not page the stock scrollbar");
      scroll_press(bar, FL_DRAG, centre + 3, horizontal);
      const int moved = ((room * 30 + 37) / 75 + 3) * 75;
      expect(bar.value() == (moved + room / 2) / room, "the painted thumb drags by FLTK's range");
      scroll_press(bar, FL_RELEASE, centre + 3, horizontal);
      if (end_zones) {
        bar.value(30);
        scroll_press(bar, FL_PUSH, origin + 1, horizontal);
        expect(bar.value() == 30 - bar.linesize(), "the arrow-free end square still line-steps");
        scroll_press(bar, FL_RELEASE, origin + 1, horizontal);
      }
    }
  }
}

struct RestoreScrollStyle {
  Fl_Window &window;
  const editor::EditorAppearance appearance = editor::current_editor_style_appearance();
  const int body = kit::body();
  const int screen = window.screen_num();
  const float scale = Fl::screen_scale(screen);
  ~RestoreScrollStyle() {
    Fl::belowmouse(nullptr);
    kit::set_body(body);
#ifdef _WIN32
    layerc::platform::set_native_high_contrast_override(std::nullopt);
#endif
    editor::apply_editor_appearance(appearance, window);
  }
};

void check_paint(ScrollPaintWindow &window, kit::ListBrowser &list, editor::EditorScroll &host,
                 const std::filesystem::path &dir, const std::string &name) {
  // The list's keyboard-focus edge legitimately crosses the scrollbar end.
  // Clear focus so this probe measures the arrow-free track itself.
  move_pointer(window, 1, 1);
  Fl::focus(nullptr);
  const ScrollPixels rest(window);
  const auto &v = list.scrollbar;
  const auto &h = host.hscrollbar;
  if (!expect(v.visible() && h.visible() && host.scrollbar.visible(), "list and pane expose both scroll directions"))
    return;
  const auto vg = kit::scrollbar_geometry(v, true);
  const auto hg = kit::scrollbar_geometry(h, true);
  const auto ink = kit::scrollbar_ink();
  const auto tokens = editor::current_editor_tokens();
  const bool contrast = editor::editor_style_contrast_palette().has_value();
  const bool distinct_highlight = tokens.accent != tokens.input && tokens.accent != tokens.border;
  expect(ink.track == tokens.input &&
             ink.hot_thumb == (contrast && distinct_highlight ? tokens.accent : tokens.secondary) &&
             ink.hot_outline == (contrast && !distinct_highlight ? std::optional{tokens.input} : std::nullopt),
         "scrollbar ground and hover follow the preset or system contrast tokens");
  if (contrast || editor::current_editor_style_appearance().theme != EditorTheme::system)
    expect(ink.edge == tokens.divider && ink.thumb == tokens.border,
           "preset and contrast track borders use divider and border");
  expect(v.w() == kit::metric(Metric::scrollbar_track) && h.h() == v.w(),
         "visible bars follow the body metric in logical pixels");
  const int vx = vg.thumb.x + vg.thumb.width / 2, vy = vg.thumb.y + vg.thumb.height / 2;
  const int hx = hg.thumb.x + hg.thumb.width / 2, hy = hg.thumb.y + hg.thumb.height / 2;
  const auto clean_track = [&](const bool horizontal) {
    const auto g = horizontal ? hg : vg;
    const int end = horizontal ? g.track.height : g.track.width;
    for (int y = g.track.y; y < g.track.y + g.track.height; ++y)
      for (int x = g.track.x; x < g.track.x + g.track.width; ++x) {
        const int pos = horizontal ? x - g.track.x : y - g.track.y;
        const int length = horizontal ? g.track.width : g.track.height;
        if ((pos < end || pos >= length - end) &&
            rest.at(x, y) != (g.edge.contains(x, y) ? ink.edge : ink.track)) return false;
      }
    return true;
  };
  expect(clean_track(false) && clean_track(true), "track ends have no stock arrow, border or fill");
  expect(rest.at(vg.edge.x, vy) == ink.edge && rest.at(vx, vy) == ink.thumb &&
             rest.at(hx, hg.edge.y) == ink.edge && rest.at(hx, hy) == ink.thumb &&
             rest.at(host.scrollbar.x() + 2, h.y() + 2) == ink.track,
         "both orientations paint the resting thumb, content edge and corner");
  move_pointer(window, vx, vy);
  const ScrollPixels hot_list(window);
  expect(hot_list.at(vx, vy) == ink.hot_thumb && hot_list.at(hx, hy) == ink.thumb &&
             hot_list.at(vg.thumb.x, vy) == ink.hot_outline.value_or(ink.hot_thumb) &&
             (hot_list.at(vx, vy) != rest.at(vx, vy) ||
              hot_list.at(vg.thumb.x, vy) != rest.at(vg.thumb.x, vy)),
         "vertical hover has a visible cue without recoloring the pane");
  hot_list.save(dir, name + "-list");
  move_pointer(window, hx, hy);
  const ScrollPixels hot_pane(window);
  expect(hot_pane.at(vx, vy) == ink.thumb && hot_pane.at(hx, hy) == ink.hot_thumb &&
             hot_pane.at(hx, hg.thumb.y) == ink.hot_outline.value_or(ink.hot_thumb) &&
             (hot_pane.at(hx, hy) != rest.at(hx, hy) ||
              hot_pane.at(hx, hg.thumb.y) != rest.at(hx, hg.thumb.y)),
         "leaving the list restores its thumb and horizontal hover has a visible cue");
  hot_pane.save(dir, name + "-pane");
  move_pointer(window, h.x() + 1, hy);
  expect(ScrollPixels(window).at(hx, hy) == ink.thumb, "the track end is not a hovered thumb");
}

void nested_clip() {
  ScrollPaintWindow window(280, 210, "Nested scroll fixture");
  editor::EditorScroll outer(15, 15, 210, 160);
  outer.type(Fl_Scroll::VERTICAL);
  Fl_Box canvas(16, 16, 192, 440);
  editor::EditorScroll inner(32, 97, 160, 120);
  inner.type(Fl_Scroll::VERTICAL);
  Fl_Box content(36, 101, 110, 370, "Nested content");
  inner.end();
  outer.end();
  window.end();
  const ScrollPixels pixels(window);
  const auto g = kit::scrollbar_geometry(inner.scrollbar, true);
  const int x = g.track.x + g.track.width - 2;
  expect(inner.scrollbar.visible() && g.track.contains(x, 130) && g.track.contains(x, 187) &&
             pixels.at(x, 130) == kit::scrollbar_ink().track &&
             pixels.at(x, 187) != kit::scrollbar_ink().track,
         "the outer viewport clips the nested scrollbar's overpaint");
}

} // namespace

void fltk_kit_scrollbar_contracts() {
  layerc::test::require_fltk_editor_window();
  editor::install_editor_style();
  ScrollPaintWindow window(540, 228, "LayerE scrollbar fixture");
  kit::ListBrowser list(16, 16, 220, 190, nullptr, editor::EditorRole::sidebar);
  for (int i = 1; i <= 26; ++i) list.add(("Profile " + std::to_string(i) + "   Game").c_str());
  list.value(6);
  list.vposition(75);
  editor::EditorScroll host(256, 16, 268, 190);
  Fl_Box content(266, 29, 550, 700, "Wide scrollable form");
  content.align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT);
  host.end();
  window.end();
  const RestoreScrollStyle restore{window};
  // FLTK's scale setter waits for every mapped window to expose. A private
  // Windows desktop need not expose it; test logical geometry before mapping.
  for (int body : {12, 14}) {
    kit::set_body(body);
    for (float scale : {1.0F, 1.5F}) {
      Fl::screen_scale(restore.screen, scale);
      expect(Fl::scrollbar_size() == body, "screen scale does not multiply the logical scrollbar metric");
      geometry_and_drag(body);
    }
  }
  Fl::screen_scale(restore.screen, 1.0F);
  window.show();
  Fl::check();
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(false);
#endif
  host.scroll_to(24, 46);
  const auto captures = capture_dir();
  for (int body : {12, 14}) {
    kit::set_body(body);
    for (const auto theme : {EditorTheme::dark, EditorTheme::copper, EditorTheme::system}) {
      editor::EditorAppearance appearance;
      appearance.theme = theme;
      editor::apply_editor_appearance(appearance, window, &list);
      check_paint(window, list, host, captures, std::string(editor::theme_name(theme)) + "-" + std::to_string(body));
    }
  }
  const editor::EditorAppearance appearance;
  editor::apply_editor_appearance(appearance, window, &list);
  nested_clip();
#ifdef _WIN32
  layerc::platform::set_native_high_contrast_override(true);
  editor::apply_editor_appearance(appearance, window, &list);
  check_paint(window, list, host, captures, "contrast");
#endif
  window.hide();
  Fl::screen_scale(restore.screen, restore.scale);
}
