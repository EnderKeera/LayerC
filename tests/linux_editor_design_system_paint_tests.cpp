// Native FLTK painting contracts. All windows belong to this disposable test;
// no input events or desktop settings are synthesized or changed.
#include "accessible_widgets.hpp"
#include "appearance_window.hpp"

#include <FL/fl_draw.H>
#include "editor_app.hpp"
#include "editor_menus.hpp"
#include "editor_style.hpp"
#include "editor_test_environment.hpp"
#include "kit/check_box.hpp"
#include "kit/layout.hpp"
#include "layerc/core/panel_geometry.hpp"
#include "layerc/platform/profile_store.hpp"
#include "linux_editor_test_access.hpp"
#include "platform/services.hpp"
#include "profile_edit.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>
#include <FL/fl_draw.H>
#include <FL/platform.H>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {
using layerc::test::expect;
namespace editor = layerc::editor;

class PaintWindow final : public Fl_Double_Window {
public:
  using Fl_Double_Window::Fl_Double_Window;
  void paint() { damage(FL_DAMAGE_ALL); draw(); }
};

class PreviewEdit final : public editor::OnWindowEdit {
public:
  void begin(std::uint64_t, editor::OnWindowEditBegin) override {}
  void live_profile(std::string) override {}
  void anchor(std::string, double, double, bool) override {}
  void direct_drag(bool) override {}
  void end(bool) override {}
  std::vector<editor::OnWindowEditEvent> take_events() override { return {}; }
};

class Offscreen final {
public:
  Offscreen(int width, int height) : surface_(fl_create_offscreen(width, height)) {
    expect(surface_ != 0, "the fixture gets an offscreen drawing surface");
    fl_begin_offscreen(surface_);
  }
  ~Offscreen() { fl_end_offscreen(); fl_delete_offscreen(surface_); }
  Offscreen(const Offscreen &) = delete;
  Offscreen &operator=(const Offscreen &) = delete;
private:
  Fl_Offscreen surface_{};
};

struct Pixels {
  int width{};
  std::vector<unsigned char> rgb;
  [[nodiscard]] std::uint32_t at(int x, int y) const {
    const auto index = static_cast<std::size_t>((y * width + x) * 3);
    return (static_cast<std::uint32_t>(rgb.at(index)) << 16U) |
           (static_cast<std::uint32_t>(rgb.at(index + 1)) << 8U) | rgb.at(index + 2);
  }
};

Pixels capture(PaintWindow &window) {
  window.make_current();
  Offscreen surface(window.w(), window.h());
  window.paint();
  std::unique_ptr<unsigned char[]> pixels(fl_read_image(nullptr, 0, 0, window.w(), window.h()));
  expect(pixels != nullptr, "the fixture's pixels can be read");
  const auto bytes = static_cast<std::size_t>(window.w() * window.h() * 3);
  return {window.w(), std::vector<unsigned char>(pixels.get(), pixels.get() + bytes)};
}

Pixels capture(Fl_Widget &widget) {
  Fl_Image_Surface surface(widget.w(), widget.h());
  surface.draw(&widget);
  const std::unique_ptr<Fl_RGB_Image> image(surface.image());
  if (!expect(image && image->data_w() == widget.w() && image->data_h() == widget.h() &&
                  image->d() == 3,
              "the fixture paints RGB pixels at one sample per layout pixel")) return {};
  const auto row_bytes = widget.w() * 3;
  const auto stride = image->ld() ? image->ld() : row_bytes;
  Pixels pixels{widget.w(), {}};
  pixels.rgb.reserve(static_cast<std::size_t>(row_bytes) * widget.h());
  for (int y = 0; y < widget.h(); ++y) {
    const auto *row = image->array + y * stride;
    pixels.rgb.insert(pixels.rgb.end(), row, row + row_bytes);
  }
  return pixels;
}

void ring(const Pixels &pixels, const Fl_Widget &widget, std::uint32_t color) {
  expect(pixels.at(widget.x(), widget.y()) == color &&
             pixels.at(widget.x() + 1, widget.y() + 1) == color &&
             pixels.at(widget.x() + widget.w() - 1, widget.y() + widget.h() - 1) == color &&
             pixels.at(widget.x() + widget.w() - 2, widget.y() + widget.h() - 2) == color,
         "focus is a square two-pixel outline around the full widget");
}

class RestoreSystem final {
public:
  explicit RestoreSystem(Fl_Window &window) : window_(window) {}
  ~RestoreSystem() {
    Fl::focus(nullptr);
    editor::EditorAppearance system;
    system.theme = editor::EditorTheme::system;
    editor::apply_editor_appearance(system, window_);
  }
private:
  Fl_Window &window_;
};
} // namespace

void linux_editor_design_system_paint_contracts() {
  layerc::test::require_fltk_editor_window();
  editor::install_editor_style();
  PaintWindow window(440, 200, "LayerE paint test fixture");
  editor::EditorField<Fl_Input> field(20, 25, 260, editor::kit::metric(editor::kit::Metric::control_height));
  editor::EditorChoice choice(20, 80, 260, editor::kit::metric(editor::kit::Metric::combo_height));
  choice.add("Copper|Teal");
  choice.value(0);
  editor::kit::CheckBox check(20, 130, 260, editor::kit::metric(editor::kit::Metric::control_height), "Whole checkbox label");
  Fl_Button apply(310, 25, 110, editor::kit::metric(editor::kit::Metric::control_height), "Apply");
  editor::primary_button(apply);
  window.end();
  RestoreSystem restore(window);
  editor::EditorAppearance appearance;
  editor::apply_editor_appearance(appearance, window);
  window.show();
  Fl::check();
  const auto tokens = editor::current_editor_tokens();
  Fl::focus(nullptr);
  const auto before = capture(window);
  Fl::focus(&field);
  const auto focused_field = capture(window);
  ring(focused_field, field, tokens.accent);
  expect(focused_field.at(field.x() + field.w() - 8, field.y() + field.h() / 2) ==
             before.at(field.x() + field.w() - 8, field.y() + field.h() / 2),
         "focusing an edit does not tint its fill");
  Fl::focus(&choice);
  const auto focused_choice = capture(window);
  ring(focused_choice, choice, tokens.accent);
  expect(choice.value() == 0 &&
             focused_choice.at(choice.x() + choice.w() - 35, choice.y() + choice.h() / 2) ==
                 before.at(choice.x() + choice.w() - 35, choice.y() + choice.h() / 2),
         "a focused choice keeps both its selection and its ordinary fill");
  Fl::focus(&check);
  const auto focused_check = capture(window);
  fl_font(check.labelfont(), check.labelsize());
  int label_width = 0, label_height = 0;
  fl_measure(check.label(), label_width, label_height);
  const int right = check.x() + editor::kit::check_label_offset() + label_width +
                    editor::kit::check_ring_margin();
  expect(focused_check.at(check.x(), check.y()) == tokens.accent &&
             focused_check.at(right - 1, check.y()) == tokens.accent &&
             focused_check.at(right - 1, check.y() + check.h() - 1) == tokens.accent &&
             focused_check.at(right, check.y()) == before.at(right, check.y()) &&
             focused_check.at(check.x() + check.w() - 1, check.y()) ==
                 before.at(check.x() + check.w() - 1, check.y()),
         "a checkbox ring encloses its indicator and label, not the full widget");
  Fl::focus(&apply);
  ring(capture(window), apply, tokens.text);
}

void linux_editor_design_system_tab_and_glyph_contracts() {
  layerc::test::require_fltk_editor_window();
  editor::install_editor_style();
  PaintWindow window(440, 230, "LayerE page and glyph test fixture");
  Fl_Group first(20, 20, 400, 95);
  first.end();
  Fl_Group second(20, 125, 400, 40);
  second.end();
  editor::EditorStatusMark mark(20, 175, 18, 38);
  window.end();
  RestoreSystem restore(window);
  editor::EditorAppearance appearance;
  editor::apply_editor_appearance(appearance, window);
  window.show();
  Fl::check();
  Fl::focus(nullptr);
  const auto tokens = editor::current_editor_tokens();
  expect(first.x() >= 20 && first.x() + first.w() <= window.w() &&
             second.y() >= first.y() + first.h() &&
             (!first.label() || !*first.label()) && (!second.label() || !*second.label()),
         "page groups have empty labels and do not overlap");
  const auto unmarked = capture(window);
  const std::array kinds{editor::StatusKind::success, editor::StatusKind::failure,
                         editor::StatusKind::warning, editor::StatusKind::information};
  const std::array colors{tokens.yes, tokens.no, tokens.warning, tokens.accent_2};
  for (std::size_t index = 0; index < kinds.size(); ++index) {
    mark.kind(kinds[index]);
    const auto image = capture(window);
    int ink = 0;
    for (int y = mark.y(); y < mark.y() + mark.h(); ++y)
      for (int x = mark.x(); x < mark.x() + mark.w(); ++x)
        if (image.at(x, y) == colors[index]) ++ink;
    expect(ink > 0 && ink < 72,
           "each status glyph is sparse token-colored ink, not a solid message background");
  }
  mark.kind(editor::StatusKind::none);
  const auto cleared = capture(window);
  bool no_ink = true;
  for (int y = mark.y(); y < mark.y() + mark.h(); ++y)
    for (int x = mark.x(); x < mark.x() + mark.w(); ++x)
      no_ink = no_ink && cleared.at(x, y) == unmarked.at(x, y);
  expect(mark.kind() == editor::StatusKind::none && no_ink,
         "clearing a status removes every pixel of its previous colored glyph");
  expect((!mark.label() || !*mark.label()) && !mark.visible_focus(),
          "the decorative glyph adds no duplicate accessible text or tab stop");
}

void linux_editor_empty_state_contracts() {
  layerc::test::require_fltk_editor_window();
  editor::install_editor_style();
  layerc::test::EditorTestEnvironment store("layerc-editor-empty-ink-paint", layerc::test::EditorTestScope::widget,
                                            "fixture control namespace is private");
  editor::EditorApp app;
  PaintWindow window(300, 200, "LayerE empty-state fixture");
  editor::ContextBrowser empty(20, 20, 260, 160, nullptr, app, editor::EditorMenuContext::profiles);
  window.end();
  RestoreSystem restore(window);
  editor::EditorAppearance appearance;
  editor::apply_editor_appearance(appearance, window);
  window.show();
  Fl::check();
  const auto image = capture(window);
  const auto tokens = editor::current_editor_tokens();
  bool title = false, hint = false;
  for (int y = empty.y() + 2; y < empty.y() + empty.h() - 2; ++y)
    for (int x = empty.x() + 2; x < empty.x() + empty.w() - 2; ++x) {
      title = title || image.at(x, y) == tokens.secondary;
      hint = hint || image.at(x, y) == tokens.subtext;
    }
  expect(title && hint,
         "empty lists draw both a secondary title and subtext instruction inside the list");
  const auto fill = editor::theme_role_colors(appearance, editor::EditorRole::sidebar)->fill;
  const auto partner = editor::theme_role_colors(appearance, editor::EditorRole::window)->fill;
  expect(image.at(empty.x() + 12, empty.y() + 12) == fill,
         "the real list paints the active Lists fill under its ink");
  empty.deactivate();
  const auto inactive = capture(window);
  expect(inactive.at(empty.x() + 12, empty.y() + 12) == editor::fltk_inactive_rgb(fill, partner),
         "the real inactive list paints the modeled dimmed fill");
  expect(std::string(editor::editor_empty_state(editor::EditorMenuContext::profiles).hint).find("New") != std::string::npos,
         "the profiles hint names its visible New action");
  expect(std::string(editor::editor_empty_state(editor::EditorMenuContext::cooldowns).hint).find("Add cooldown") != std::string::npos &&
         std::string(editor::editor_empty_state(editor::EditorMenuContext::bindings).hint).find("Add key") != std::string::npos &&
         std::string(editor::editor_empty_state(editor::EditorMenuContext::panels).hint).find("Add panel") != std::string::npos,
         "every context names its existing add button");
}

void linux_editor_inactive_rgb_matches_fltk() {
  layerc::test::require_fltk_editor_window();
  Fl_Double_Window window(220, 100, "LayerE inactive blend fixture");
  window.end();
  RestoreSystem restore(window);
  editor::EditorAppearance appearance;
  const auto index = static_cast<std::size_t>(editor::EditorRole::window);
  const auto color = [](std::uint32_t rgb) {
    return fl_rgb_color(static_cast<uchar>(rgb >> 16U),
                        static_cast<uchar>(rgb >> 8U), static_cast<uchar>(rgb));
  };
  for (const auto fill : {0x171717U, 0xFF0000U, 0x0C34EFU}) {
    appearance.overrides[index].fill = fill == 0x0C34EFU ? 0x001EFFU : 0x008C30U;
    editor::apply_editor_appearance(appearance, window);
    const auto partner = fill == 0x0C34EFU ? 0x011EFEU : 0x018C30U;
    expect(editor::fltk_inactive_rgb(fill, partner) == (Fl::get_color(fl_inactive(color(fill))) >> 8U),
           "the modeled inactive fill equals FLTK's RGB, including a clamped Window partner");
  }
}

// Optional rendered-sample output: when
// LAYERC_PREVIEW_SAMPLE_DIR is set, writes the captured preview as a P6 PPM.
std::string preview_sample_dir() {
#if defined(_WIN32)
  char *value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, "LAYERC_PREVIEW_SAMPLE_DIR") != 0 || value == nullptr)
    return {};
  std::string result(value);
  std::free(value);
  return result;
#else
  const char *value = std::getenv("LAYERC_PREVIEW_SAMPLE_DIR");
  return value != nullptr ? value : "";
#endif
}

void save_preview_sample(const Pixels &image, const char *name) {
  const std::string dir = preview_sample_dir();
  if (dir.empty() || image.rgb.empty() || image.width <= 0) return;
  const int height = static_cast<int>(
      image.rgb.size() / (static_cast<std::size_t>(image.width) * 3U));
  if (height <= 0) return;
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  std::ofstream out(std::filesystem::path(dir) / (std::string(name) + ".ppm"),
                    std::ios::binary);
  if (!expect(out.good(), "preview sample file opens")) return;
  out << "P6\n" << image.width << ' ' << height << "\n255\n";
  out.write(reinterpret_cast<const char *>(image.rgb.data()),
            static_cast<std::streamsize>(image.rgb.size()));
  expect(out.good(), "preview sample file writes");
}

void linux_editor_preview_caption_uses_preview_ink() {
  layerc::test::require_fltk_editor_window();
  layerc::test::EditorTestEnvironment store("layerc-editor-preview-ink-paint", layerc::test::EditorTestScope::widget,
                                            "fixture control namespace is private");
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "preview-fixture.exe";
  constexpr auto profile_ink = 0x2860B8U;
  auto &bar = profile.panels.front().bar;
  bar.background_color = bar.fill_color = bar.border_color = profile_ink;
  if (!expect(layerc::platform::write_profile_file(layerc::platform::profile_directory() / "fixture.json",
                  layerc::core::serialize_profile_json(profile)).ok(), "write a private preview profile")) return;

  constexpr auto preview_role = static_cast<std::size_t>(editor::EditorRole::preview);
  constexpr auto labels = static_cast<std::size_t>(editor::EditorRole::label);
  constexpr auto preview_ink = 0xF8F4D0U, next_ink = 0xD0F4F8U, label_ink = 0xF0A0C0U;
  editor::EditorAppearance appearance;
  appearance.overrides[preview_role].text = preview_ink;
  appearance.overrides[labels].text = label_ink;
  editor::EditorApp app;
  app.build(editor::AppearanceLoad{appearance, {}});
  using Access = editor::EditorAppTestAccess;
  auto &window = Access::window(app);
  auto &preview = *Access::preview(app);
  RestoreSystem restore(window);
  window.show();
  Fl::check();
  expect((Fl::get_color(preview.labelcolor()) >> 8U) == preview_ink,
         "startup sets the Preview label color before Appearance is ever opened");
  Access::set_on_window_edit(app, std::make_unique<PreviewEdit>());
  editor::TaskCandidate target;
  target.window = 1;
  target.title = "Preview fixture";
  target.executable_name = profile.game.executable_name;
  target.width = preview.w() - 10;
  window.size(editor::kit::scaled(1500), editor::kit::scaled(950));
  Fl::check();
  target.width = preview.w() - 10;
  target.height = preview.h() - 10;
  Access::position_on(app, target);
  if (!expect(app.placement_active(), "the private matching target starts positioning")) return;
  Fl::focus(nullptr);
  const auto before = capture(preview);
  appearance.overrides[preview_role].text = next_ink;
  editor::apply_editor_appearance(appearance, window, Access::profiles(app), &preview);
  const auto after = capture(preview);
  if (before.rgb.empty() || after.rgb.empty()) return;
  const auto view = Access::preview_panel(app, app.session.document().profile().panels.front());
  const auto geometry = layerc::core::panel_geometry(view.panel, view.presentation.items.size());
  const int actual_h = view.presentation.visible && !view.presentation.items.empty()
      ? geometry.size.height + editor::kit::metric(editor::kit::Metric::profile_row) +
            editor::kit::metric(editor::kit::Metric::gap_dialog)
      : 0;
  const auto frame = editor::preview_corner(0, 0, preview.w(), preview.h(),
      target.width, target.height, editor::kit::metric(editor::kit::Metric::margin), actual_h).frame;
  bool caption = false, new_caption = false, labels_in_caption = false;
  for (int y = frame.y + 1; y < frame.y + 17; ++y)
    for (int x = frame.x + 1; x < frame.x + frame.width - 1; ++x) {
      caption = caption || before.at(x, y) == preview_ink;
      new_caption = new_caption || after.at(x, y) == next_ink;
      labels_in_caption = labels_in_caption || before.at(x, y) == label_ink || after.at(x, y) == label_ink;
    }
  expect(caption && new_caption && !labels_in_caption,
         "the positioning caption paints Preview text (including live changes), not Labels text");

  bool panel = false, unchanged = true;
  for (int y = frame.y + 20; y < frame.y + frame.height; ++y)
    for (int x = 0; x < preview.w(); ++x) {
      panel = panel || before.at(x, y) == profile_ink;
      unchanged = unchanged && before.at(x, y) == after.at(x, y);
    }
  expect(panel && unchanged, "changing Preview text leaves the whole profile-painted area unchanged");

  // The caption is measured and clipped to the frame; the full target
  // remains available as the accessible description and tooltip.
  const auto description = [&] {
    return std::string(editor::accessibility::accessible_description(preview));
  };
  expect(description().find("Positioning on Preview fixture (" +
                                std::to_string(target.width) + "x" +
                                std::to_string(target.height) + ").") !=
             std::string::npos &&
             description().find("Drag the selected bar.") != std::string::npos &&
             std::string(preview.tooltip() ? preview.tooltip() : "") == description(),
         "positioning syncs the full target description and tooltip");
  const auto frame_for = [&](const editor::TaskCandidate &candidate) {
    return editor::preview_corner(0, 0, preview.w(), preview.h(), candidate.width,
                                  candidate.height,
                                  editor::kit::metric(editor::kit::Metric::margin),
                                  actual_h).frame;
  };
  const auto caption_state = [&](const Pixels &image, const auto &fr) {
    std::array<bool, 3> state{}; // caption ink inside band, caption ink outside frame, bar ink
    for (int y = 0; y < preview.h(); ++y)
      for (int x = 0; x < preview.w(); ++x) {
        const auto pixel = image.at(x, y);
        const bool inside = x >= fr.x && x < fr.x + fr.width && y >= fr.y &&
                            y < fr.y + fr.height;
        state[1] = state[1] || (pixel == next_ink && !inside);
        state[2] = state[2] || pixel == profile_ink;
      }
    for (int y = fr.y + 1; y < fr.y + 17 && y < fr.y + fr.height; ++y)
      for (int x = fr.x + 1; x < fr.x + fr.width - 1; ++x)
        state[0] = state[0] || image.at(x, y) == next_ink;
    return state;
  };
  const auto place = [&](const editor::TaskCandidate &candidate) {
    Access::end_placement(app);
    Access::position_on(app, candidate);
    Fl::check();
  };
  {
    auto candidate = target;
    candidate.title = std::string(300, 'A') + " tail";
    place(candidate);
    const auto image = capture(preview);
    const auto state = caption_state(image, frame_for(candidate));
    expect(!state[1] && state[0] && state[2],
           "a long ASCII caption stays inside the frame with the bar unchanged");
    expect(description().find(candidate.title) != std::string::npos &&
               std::string(preview.tooltip() ? preview.tooltip() : "") == description(),
           "the full long title stays in the description and tooltip");
    save_preview_sample(image, "long-ascii");
  }
  {
    auto candidate = target;
    candidate.title.clear();
    for (int i = 0; i < 12; ++i) candidate.title += "F\u00e9n\u00eatre \u754c\u9762 \u30c6\u30b9\u30c8 \u2014 window ";
    place(candidate);
    const auto image = capture(preview);
    const auto state = caption_state(image, frame_for(candidate));
    expect(!state[1] && state[0] && state[2],
           "a multibyte caption stays inside the frame with the bar unchanged");
    expect(description().find(candidate.title) != std::string::npos,
           "the full multibyte title stays in the description");
    save_preview_sample(image, "multibyte");
  }
  fl_font(FL_HELVETICA, static_cast<int>(FL_NORMAL_SIZE));
  const int inset = editor::kit::metric(editor::kit::Metric::gap_dialog) / 2;
  const auto dims_text = [](const editor::TaskCandidate &candidate) {
    return "(" + std::to_string(candidate.width) + "x" +
           std::to_string(candidate.height) + ")";
  };
  {
    // Genuinely narrow (tall) frame: wide enough for the dimensions alone,
    // too narrow for even the shortest prefixed caption.
    editor::TaskCandidate candidate = target;
    candidate.title = std::string(300, 'B') + " tail";
    bool calibrated = false;
    for (const int width : {120, 200, 300, 400}) {
      for (const int height : {4000, 3000, 2000, 1500, 1200, 1000, 800, 600, 500, 400}) {
        candidate.width = width;
        candidate.height = height;
        const auto fr = frame_for(candidate);
        const int avail_w = fr.width - inset * 2;
        const std::string shortest = "Positioning " + dims_text(candidate);
        calibrated = avail_w >= fl_width(dims_text(candidate).c_str()) &&
                     avail_w < fl_width(shortest.c_str()) &&
                     fr.height - inset * 2 >= fl_height();
        if (calibrated) break;
      }
      if (calibrated) break;
    }
    expect(calibrated,
           "a tall narrow frame fits the dimensions but not the prefix");
    if (calibrated) {
      place(candidate);
      const auto image = capture(preview);
      const auto state = caption_state(image, frame_for(candidate));
      expect(!state[1] && state[0] && state[2],
             "the dimensions paint in the narrow fallback, inside the frame");
      save_preview_sample(image, "narrow-dims");
    }
  }
  {
    // Wide but too short for one full line of caption text.
    editor::TaskCandidate candidate = target;
    candidate.title = "short";
    bool calibrated = false;
    for (const int height : {120, 80, 60, 40, 30, 20, 10}) {
      candidate.width = 4000;
      candidate.height = height;
      const auto fr = frame_for(candidate);
      calibrated = fr.height - inset * 2 < fl_height();
      if (calibrated) break;
    }
    expect(calibrated, "a wide short frame cannot fit a full caption line");
    if (calibrated) {
      place(candidate);
      const auto image = capture(preview);
      const auto state = caption_state(image, frame_for(candidate));
      expect(!state[0] && !state[1],
             "a too-short frame omits the caption entirely");
      save_preview_sample(image, "too-short");
    }
  }
  {
    // Tall but too narrow even for the dimensions alone.
    auto candidate = target;
    candidate.width = 120;
    candidate.height = 4000;
    candidate.title = "tiny";
    const auto fr = frame_for(candidate);
    expect(fr.width - inset * 2 < fl_width(dims_text(candidate).c_str()),
           "a tiny tall frame cannot fit even the dimensions");
    place(candidate);
    const auto image = capture(preview);
    const auto state = caption_state(image, frame_for(candidate));
    expect(!state[0] && !state[1],
           "a too-narrow frame omits the caption entirely");
    save_preview_sample(image, "too-narrow");
  }
  Access::end_placement(app);
  expect(description().find("Drag the selected bar.") != std::string::npos &&
             description().find("Positioning on") == std::string::npos &&
             std::string(preview.tooltip() ? preview.tooltip() : "") == description(),
         "ending positioning restores the drag-only description and tooltip");
#ifndef _WIN32
  // X11 has no remote edit session. Switching profiles must still retire
  // the preview target, both when returning to A and when starting on B.
  auto other = profile;
  other.id = "other-profile";
  other.name = "Other profile";
  other.game.executable_name = "no-such-layerc-test-target.exe";
  const auto directory = layerc::platform::profile_directory();
  if (!expect(layerc::platform::write_profile_file(directory / "other.json",
                  layerc::core::serialize_profile_json(other)).ok(), "write second saved profile")) return;
  app.session.rescan();
  const auto open = [&](const char *file) {
    expect(!app.session.open_path(directory / file), "open saved placement fixture");
    app.refresh();
  };
  for (int pass = 0; pass < 2; ++pass) {
    Access::position_on(app, target);
    expect(app.placement_active(), "start positioning on A");
    open("other.json");
    expect(!app.placement(), "switching to B retires A without a live hub");
    if (pass) {
      app.command(editor::EditorCommand::position);
      auto *tasks = Access::tasks_window(app);
      expect(tasks && tasks->shown(), "first Position on B opens target selection instead of ending A");
      if (tasks) tasks->hide();
    }
    open("fixture.json");
    expect(!app.placement(), "returning to A never revives the old placement");
  }
#endif

  // Only the last item has this label. Selecting it must pan the 1:1
  // painting, not just move the list highlight or the scaled frame.
  for (const auto layout : {layerc::core::PanelLayout::row, layerc::core::PanelLayout::column}) {
    const auto error = app.session.edit_items([&](auto &model, auto &) -> std::optional<std::string> {
      auto &panel = model.panels.front();
      panel.style = layerc::core::PanelStyle::card;
      panel.layout = layout;
      auto &items = panel.items.emplace();
      for (int n = 0; n < 16; ++n) {
        layerc::core::OverlayItem item;
        item.id = "slot-" + std::to_string(n);
        item.content = layerc::core::CooldownItem{model.cooldowns.front().id};
        item.label = n == 15 ? "Late" : "First";
        items.push_back(std::move(item));
      }
      panel.cooldown_ids = layerc::core::overlay_cooldown_projection(items);
      return std::nullopt;
    });
    if (!expect(!error, "build a long typed panel")) return;
    app.refresh();
    auto *rows = Access::items(app);
    if (!expect(rows && rows->size() == 16, "all typed rows appear in the sidebar")) return;
    const auto strip = [&](int row) {
      rows->value(row);
      rows->do_callback();
      const auto image = capture(preview);
      const int bottom = preview.h() - editor::kit::metric(editor::kit::Metric::margin);
      const int top = bottom - Access::preview_strip_height(app) +
          editor::kit::metric(editor::kit::Metric::profile_row) + editor::kit::metric(editor::kit::Metric::gap_dialog);
      std::vector<std::uint32_t> result;
      if (image.rgb.empty() || !expect(top > 0 && top < bottom, "the Actual size viewport remains visible"))
        return result;
      // Even a tall column centered on the target must leave clear space
      // between the Actual size caption and the 1:1 paint.
      bool clear_gap = true;
      for (int x = 0; x < image.width; ++x)
        clear_gap &= image.at(x, top - 1) == image.at(0, top - 1);
      expect(clear_gap, "scaled panels stop before the Actual size caption");
      for (int y = top; y < bottom; ++y)
        for (int x = 0; x < image.width; ++x) result.push_back(image.at(x, y));
      if (row == 16) save_preview_sample(image, layout == layerc::core::PanelLayout::row ? "late-row" : "late-column");
      return result;
    };
    const auto first = strip(1);
    const auto last = strip(16);
    expect(!first.empty() && last.size() == first.size() && last != first && strip(1) == first,
           "Actual size follows the selected item on both axes and returns to the first");
  }
}
