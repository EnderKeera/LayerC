#include "kit/metrics.hpp"
#include "test_support.hpp"

#include <array>

namespace {
namespace kit = layerc::editor::kit;
using kit::Metric;
using layerc::test::expect;
}

void fltk_kit_metric_scaling() {
  constexpr std::array bodies{11, 12, 13, 14, 16};
  struct Row { Metric metric; std::array<int, std::tuple_size_v<decltype(bodies)>> expected; };
  constexpr std::array rows{
      Row{Metric::control_height, {26, 26, 28, 30, 35}},
      Row{Metric::combo_height, {23, 23, 25, 27, 31}},
      Row{Metric::row_pitch, {34, 34, 37, 40, 45}},
      Row{Metric::list_row, {27, 27, 29, 32, 36}},
      Row{Metric::outline, {1, 1, 1, 1, 1}},
      Row{Metric::focus_width, {2, 2, 2, 2, 3}},
      Row{Metric::accent_rail, {3, 3, 3, 4, 4}},
      Row{Metric::list_text_inset, {10, 10, 11, 12, 13}},
      Row{Metric::gap_dialog, {8, 8, 9, 9, 11}},
  };
  for (const auto &row : rows) {
    for (std::size_t i = 0; i < bodies.size(); ++i) {
      expect(kit::metric_at(row.metric, bodies[i]) == row.expected[i],
             "kit uses the body floor, token scaling and half-away-from-zero rounding");
    }
  }
  expect(kit::scaled_at(480, 11) == 480 && kit::scaled_at(480, 14) == 560 &&
             kit::scaled_at(110, 14) == 128, "dialog dimensions share the kit body and its floor");
  expect(kit::scaled_at(6, 13) == 7 && kit::scaled_at(-6, 13) == -7 &&
             kit::scaled(110) == kit::scaled_at(110, kit::body()),
         "dialog dimensions round half away from zero and use the current body");
}

void fltk_kit_metrics_change_notifications() {
  const int old_body = kit::body();
  const int first = old_body == 14 ? 12 : 14;
  const int second = first == 14 ? 12 : 14;
  int first_calls = 0, second_calls = 0;
  const auto a = kit::subscribe_metrics_changed([&] {
    ++first_calls;
    expect(kit::metric(Metric::control_height) ==
               kit::metric_at(Metric::control_height, kit::body()),
           "subscribers see the updated body and metric");
  });
  const auto b = kit::subscribe_metrics_changed([&] { ++second_calls; });
  kit::set_body(old_body);
  expect(first_calls == 0 && second_calls == 0, "an equal initial body does not notify");
  kit::set_body(first);
  kit::set_body(first);
  expect(kit::body() == first && first_calls == 1 && second_calls == 1,
         "both subscribers receive exactly one notification for one change");
  kit::unsubscribe_metrics_changed(a);
  kit::set_body(second);
  expect(kit::body() == second && first_calls == 1 && second_calls == 2,
         "an unsubscribed callback is not notified on the next change");
  kit::unsubscribe_metrics_changed(b);
  kit::set_body(old_body);
  expect(second_calls == 2, "the last unsubscribed callback is no longer notified");
}

#ifdef LAYERC_KIT_WIDGET_TESTS
#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "binding_capture.hpp"
#include "cooldown_groups_window.hpp"
#include "diagnostics_window.hpp"
#include "editor_commands.hpp"
#include "editor_color_chooser.hpp"
#include "editor_file_chooser.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "layerc/core/calibration_readiness.hpp"
#include <FL/fl_draw.H>
#include "editor_test_environment.hpp"
#include "editor_tools.hpp"
#include "export_selection_window.hpp"
#include "hid_binding_dialog.hpp"
#include "layerc/platform/profile_store.hpp"
#include "linux_editor_test_access.hpp"
#include "options_window.hpp"
#include "item_preview.hpp"
#include "overlay_preview_draw.hpp"
#include "panel_item_dialog.hpp"
#include "platform/services.hpp"
#include "profile_edit.hpp"
#ifdef _WIN32
#include "platform/win32/window_chrome.hpp"
#include "platform/win32/window_settings.hpp"
#else
#include "calibration_window.hpp"
#endif

#include "kit/layout.hpp"
#include <FL/Fl_Window.H>
#include <FL/Fl_Browser.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Spinner.H>
#include <FL/Fl_Value_Input.H>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

class RecordingWrappedText final : public kit::WrappedText {
public:
  using kit::WrappedText::WrappedText;
  int drawn_w = -1;
  void draw() override {
    drawn_w = w();
    kit::WrappedText::draw();
  }
};

void wrapped_text_draws_at_measured_width() {
  // FLTK insets a left/right-aligned plain label by 3 px per side, so a
  // plain Fl_Box wraps at width - 6 while kit::WrappedText draws at the
  // full width the layout measured.
  const char *text =
      "Alpha bravo charlie delta echo foxtrot golf hotel india juliet kilo lima";
  int width = -1;
  for (int w = 80; w <= 400; ++w)
    if (kit::wrapped_height(text, w - 6) > kit::wrapped_height(text, w)) {
      width = w;
      break;
    }
  expect(width > 11, "wrapped text: found a width where the plain-box inset adds a line");
  if (width <= 11) return;
  const int height = kit::wrapped_height(text, width);
  expect(kit::wrapped_height(text, width - 6) > height,
         "wrapped text: a plain Fl_Box would wrap one more line at this width");
  const int margin = kit::metric(kit::Metric::margin);
  Fl_Window window(0, 0, width + 2 * margin, height + 2 * margin);
  auto *box = new RecordingWrappedText(margin, margin, width, height, text);
  box->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  window.show();
  // X11 maps and exposes asynchronously: wait for the first paint on a
  // monotonic deadline rather than a single event pass.
  for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
       box->drawn_w < 0 && std::chrono::steady_clock::now() < end;)
    Fl::wait(0.01);
  expect(box->drawn_w == width, "wrapped text: draws at the full measured width");
  expect(box->h() == kit::wrapped_height(text, box->drawn_w),
         "wrapped text: the reserved height fits the drawn width");
  window.hide();
}

namespace layerc::test { void press_dialog_key(Fl_Window &, int); }

namespace {
namespace editor = layerc::editor;
namespace core = layerc::core;
namespace platform = layerc::platform;
using Access = editor::EditorAppTestAccess;

struct Edges {
  int left, top, right, bottom;
};

Edges edges(const Fl_Widget &widget) {
  const auto *window = dynamic_cast<const Fl_Window *>(&widget);
  const int x = window ? 0 : widget.x();
  const int y = window ? 0 : widget.y();
  return {x, y, x + widget.w(), y + widget.h()};
}

bool contains(Edges parent, Edges child) {
  return parent.left <= child.left && parent.top <= child.top &&
         child.right <= parent.right && child.bottom <= parent.bottom;
}

bool intersects(Edges a, Edges b) {
  return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

std::string name(const Fl_Widget &widget) {
  return widget.label() ? widget.label() :
      "(" + std::to_string(widget.x()) + ", " + std::to_string(widget.y()) + ")";
}

std::optional<Metric> control_metric(const Fl_Widget &widget) {
  if (dynamic_cast<const Fl_Choice *>(&widget)) return Metric::combo_height;
  if (const auto *input = dynamic_cast<const Fl_Input_ *>(&widget);
      input && input->input_type() != FL_MULTILINE_INPUT)
    return Metric::control_height;
  if (const auto *button = dynamic_cast<const Fl_Button *>(&widget);
      button && button->type() == FL_RADIO_BUTTON && button->parent() &&
      editor::accessibility::accessible_name(*button->parent()) == "Palette")
    return Metric::palette_swatch_height;
  if (dynamic_cast<const Fl_Button *>(&widget) || dynamic_cast<const Fl_Spinner *>(&widget) ||
      dynamic_cast<const Fl_Value_Input *>(&widget))
    return Metric::control_height;
  return std::nullopt;
}

bool is_control(const Fl_Widget &widget) {
  return control_metric(widget).has_value() || dynamic_cast<const Fl_Input_ *>(&widget);
}

int inspect(Fl_Group &parent, const std::string &surface) {
  int count = 0;
  for (int i = 0; i < parent.children(); ++i) {
    const auto &child = *parent.child(i);
    if (!child.visible_r()) continue;
    const auto metric = control_metric(child);
    if (is_control(child)) {
      const auto here = surface + ": " + name(child);
      if (metric) {
        ++count;
        const int height = kit::metric(*metric);
        expect(child.h() == height, here + ": height " + std::to_string(child.h()) +
            ", expected " + std::to_string(height));
      }
      // A scroll viewport clips its content; the content can extend past it.
      if (!dynamic_cast<const Fl_Scroll *>(&parent))
        expect(contains(edges(parent), edges(child)), here + ": stays inside its parent");
      for (int j = i + 1; j < parent.children(); ++j) {
        const auto &sibling = *parent.child(j);
        if (sibling.visible_r() && is_control(sibling))
          expect(!intersects(edges(child), edges(sibling)), here + ": clears sibling " + name(sibling));
      }
    }
    if (auto *group = dynamic_cast<Fl_Group *>(parent.child(i));
        group && !metric)
      count += inspect(*group, surface);
  }
  return count;
}

void inspect_surface(Fl_Window &window, const std::string &surface) {
  expect(window.shown(), surface + ": real FLTK window is shown");
  expect(inspect(window, surface) != 0, surface + ": exercises visible single-line controls");
}

void show_and_inspect(Fl_Window &window) {
  window.show();
  Fl::check();
  inspect_surface(window, name(window));
  window.hide();
}

class ModalProbe {
public:
  ModalProbe(std::string title, std::function<void(Fl_Window &)> inspect_window)
      : title_(std::move(title)), inspect_(std::move(inspect_window)), prior_(Fl::modal()) {
    Fl::add_timeout(.01, inspect_modal, this);
  }
  ~ModalProbe() {
    Fl::remove_timeout(inspect_modal, this);
    expect(delivered_, title_ + ": expected modal opened and was inspected");
  }
  ModalProbe(const ModalProbe &) = delete;
  ModalProbe &operator=(const ModalProbe &) = delete;

private:
  static void inspect_modal(void *data) {
    auto &self = *static_cast<ModalProbe *>(data);
    auto *window = Fl::modal();
    if (window && window != self.prior_ && window->shown() && name(*window) == self.title_) {
      self.delivered_ = true;
      self.inspect_(*window);
      if (window->shown()) window->do_callback();
    } else if (++self.attempts_ < 100) {
      Fl::add_timeout(.01, inspect_modal, data);
    } else if (window && window != self.prior_) {
      window->hide();
    }
  }

  std::string title_;
  std::function<void(Fl_Window &)> inspect_;
  Fl_Window *prior_;
  int attempts_{};
  bool delivered_{};
};

template <typename Open>
void inspect_modal(std::string title, Open open) {
  ModalProbe probe(title, [&](Fl_Window &window) { inspect_surface(window, title); });
  open();
}

core::GameProfile write_fixture() {
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  auto cooldown = profile.cooldowns.front();
  cooldown.id = "second";
  cooldown.name = "Second";
  profile.cooldowns.push_back(std::move(cooldown));
  const auto file = platform::profile_directory() / "fixture.json";
  expect(platform::write_profile_file(file, core::serialize_profile_json(profile)).ok(),
         "save only the private metric test fixture");
  return profile;
}

template<class Widget> Widget *control(Fl_Group &group, const char *label = nullptr) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *widget = dynamic_cast<Widget *>(child); widget && (!label || name(*widget) == label))
      return widget;
    if (auto *nested = child->as_group())
      if (auto *widget = control<Widget>(*nested, label)) return widget;
  }
  return nullptr;
}

void close_by_key(Fl_Window &window, Fl_Widget *focus, int key) {
  if (!expect(focus != nullptr, name(window) + ": key fixture found its control")) return;
  Fl::focus(focus);
  const auto original = window.callback();
  // An unwired Esc would call the window's default callback and also hide it.
  window.callback([](Fl_Widget *, void *) { expect(false, "key fell back to the window callback"); });
  layerc::test::press_dialog_key(window, key);
  window.callback(original);
  expect(!window.shown(), name(window) + ": the button action hid the dialog");
}

void dialog_key_outcomes(editor::EditorApp &app, const core::GameProfile &profile) {
  for (const int key : {FL_Escape, FL_Enter}) {
    const bool accept = key == FL_Enter;
    {
      editor::CooldownGroupsDialog dialog(app.session);
      dialog.show();
      if (auto *add = control<Fl_Button>(dialog, "&Add group")) add->do_callback();
      dialog.mode->value(1); dialog.mode->do_callback();
      dialog.name->value("Keyboard group");
      close_by_key(dialog, dialog.name, key);
      const auto &groups = app.session.document().profile().cooldown_groups;
      expect(dialog.applied == accept && (accept ? groups.size() == 1 && groups[0].name == "Keyboard group"
                                               : groups.empty()), "only Enter commits the staged group");
    }
    {
      editor::ExportSelectionDialog dialog(app.session.profiles().profiles, 0);
      dialog.show();
      close_by_key(dialog, dialog.profiles.front(), key);
      expect(accept ? dialog.selection == std::vector<std::size_t>{0} : !dialog.selection,
             "only Enter returns the checked export rows");
    }
    {
      std::optional<core::OverlayItem> applied;
      editor::PanelItemDialog dialog(profile, {}, {}, [&](const auto &draft) {
        applied = draft.item; return std::nullopt;
      });
      dialog.show();
      close_by_key(dialog, control<Fl_Check_Button>(dialog), key);
      expect(accept ? applied && std::get<core::CooldownItem>(applied->content).cooldown_id ==
                                  profile.cooldowns.front().id : !applied,
             "only Enter applies the overlay item for the selected cooldown");
    }
    {
      std::optional<editor::EditorOptions> committed;
      editor::OptionsWindow dialog({}, {}, 640, [&](const auto &value) {
        committed = value; return std::nullopt;
      }, [](const auto &) {}, {});
      dialog.show();
      auto *visual = control<Fl_Check_Button>(dialog, "Enable &visual recognition");
      if (expect(visual != nullptr, "Options has the visual recognition field")) {
        visual->value(0); visual->do_callback();
        close_by_key(dialog, visual, key);
        expect(accept ? committed && !committed->visual_recognition : !committed,
               "only Enter commits the edited option");
      }
    }
    {
      ModalProbe probe("Panel colors — LayerE", [&](Fl_Window &window) {
        auto *fill = control<Fl_Input>(window);
        auto *label = fill ? editor::accessibility::accessible_label(*fill) : nullptr;
        if (expect(label && name(*label) == "Fill #RRGGBB", "Panel colors labels the first Hex field")) {
          fill->value("#123456");
          close_by_key(window, fill, key);
        }
      });
      const auto result = editor::edit_panel_colors(*app.main_window(), {}, "panel fixture", true);
      expect(accept ? result && result->values[0] == 0x123456 : !result,
             "only Enter returns the edited panel color");
    }
    {
      ModalProbe probe("Appearance — LayerE", [&](Fl_Window &window) {
        auto *save = control<Fl_Button>(window, "Save appearance");
        auto *cancel = control<Fl_Button>(window, "Cancel");
        expect(save && cancel && save->visible_r() && cancel->visible_r() &&
                   save->y() == cancel->y() && save->x() < cancel->x() &&
                   save->y() + save->h() <= window.h() && cancel->x() + cancel->w() <= window.w() &&
                   editor::is_primary_button(*save),
               "the appearance footer is Save appearance then Cancel, primary first, within the window");
        auto *theme = control<Fl_Choice>(window, "Theme");
        if (theme) { theme->value(static_cast<int>(editor::EditorTheme::system)); theme->do_callback(); }
        close_by_key(window, control<Fl_Input>(window), key);
      });
      const auto result = editor::edit_editor_appearance({}, *app.main_window(), nullptr, nullptr);
      expect(accept ? result && result->theme == editor::EditorTheme::system : !result,
             "only Enter returns the staged appearance");
    }
    {
      // A failed save keeps the dialog open with the staged choices: the
      // failure mark and text show, and focus returns to Save appearance.
      ModalProbe probe("Appearance — LayerE", [&](Fl_Window &window) {
        auto *save = control<Fl_Button>(window, "Save appearance");
        if (!expect(save, "the appearance save-failure fixture finds Save appearance")) return;
        save->do_callback();
        const std::function<editor::EditorStatusMark *(Fl_Group &)> find_mark =
            [&find_mark](Fl_Group &group) -> editor::EditorStatusMark * {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(child)) return mark;
            if (auto *nested = dynamic_cast<Fl_Group *>(child))
              if (auto *found = find_mark(*nested)) return found;
          }
          return nullptr;
        };
        const std::function<bool(Fl_Group &)> shows_failure =
            [&shows_failure](Fl_Group &group) {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            if (auto *box = dynamic_cast<Fl_Box *>(child); box && box->label() &&
                std::string(box->label()).find("Could not save") != std::string::npos)
              return true;
            if (auto *nested = dynamic_cast<Fl_Group *>(child))
              if (shows_failure(*nested)) return true;
          }
          return false;
        };
        auto *mark = find_mark(window);
        expect(window.shown() && mark && mark->kind() == editor::StatusKind::failure &&
                   shows_failure(window) && Fl::focus() == save,
               "a failed appearance save stays open with the failure mark, its text, and focus on Save");
      });
      const auto result = editor::edit_editor_appearance(
          {}, *app.main_window(), nullptr, nullptr, nullptr,
          [](const editor::EditorAppearance &) -> std::optional<std::string> {
            return std::string{"Could not save the appearance (test fixture)."};
          });
      expect(!result, "a failed appearance save returns no appearance");
    }
    {
      editor::DiagnosticsWindow dialog([] { return editor::DaemonStatus{}; });
      dialog.show();
      auto *window = Fl::first_window();
      if (expect(window && name(*window) == "Runtime diagnostics — LayerE", "diagnostics is shown"))
        close_by_key(*window, control<Fl_Input>(*window), key);
      expect(!dialog.shown(), "either key closes diagnostics");
    }
    const auto text_dialog = [&](const char *title, auto open) {
      ModalProbe probe(title, [&](Fl_Window &w) {
        auto *field = control<Fl_Input>(w);
        close_by_key(w, field ? static_cast<Fl_Widget *>(field) : control<Fl_Browser>(w), key);
      });
      open();
    };
    text_dialog("About LayerE", [&] { editor::show_about_dialog(*app.main_window(), "Offline", "Fixture"); });
    {
      ModalProbe probe("Keyboard shortcuts — LayerE", [&](Fl_Window &window) {
        auto *ok = control<Fl_Button>(window, "OK");
        expect(ok && editor::is_primary_button(*ok), "shortcuts use the primary OK action");
        close_by_key(window, ok, key);
      });
      app.command(editor::EditorCommand::shortcuts_help);
    }
    text_dialog("Text fixture", [&] { editor::show_text_dialog(*app.main_window(), "Text fixture", "Read-only text"); });
  }
}

class HidFixture final : public editor::HidBindingCapture {
public:
  std::vector<std::string> scan(bool) override { return {"Fixture HID controller"}; }
  Update update;
  std::optional<std::string> start(std::size_t, Update next) override {
    update = std::move(next); return std::nullopt;
  }
  void stop() noexcept override { update = {}; }
  std::optional<std::string> assign_slot(const core::HidDeviceSelector &, bool) override {
    return "Not used";
  }
};

} // namespace

void fltk_kit_main_control_geometry() {
  layerc::test::EditorTestEnvironment fixture("layerc-kit-main", layerc::test::EditorTestScope::widget);
  (void)write_fixture();
  editor::install_editor_style();
  editor::EditorApp app;
  app.build();
  app.show();
  Fl::check();
  expect(kit::body() == FL_NORMAL_SIZE, "desktop font installation sets the kit body");
  Fl_Group *pages[]{Access::profile_tab(app), Access::cooldown_tab(app), Access::binding_tab(app),
                    Access::panel_tab(app), Access::visual(app)->group()};
  bool all_pages = true;
  for (auto *page : pages) all_pages = all_pages && page != nullptr;
  if (!expect(all_pages, "metric fixture owns the editor pages")) return;
  for (auto *page : pages) {
      Access::show_page(app, page);
      Fl::check();
      expect(page->visible_r(), "the page under inspection is visible");
      inspect_surface(*app.main_window(), name(*page));
  }
  // The binding capture buttons share the cooldown slot's right edge (the
  // name field) and never overlap, with HID visible at default and body-14
  // sizes.
  const auto check_capture_buttons = [&](const char *what) {
    Access::show_page(app, Access::cooldown_tab(app));
    Fl::check();
    auto *capture = Access::capture_key_button(app);
    auto *hid = Access::capture_hid_button(app);
    auto *name_field = Access::cooldown_name(app);
    const bool overlap =
        capture && hid && capture->x() < hid->x() + hid->w() &&
        hid->x() < capture->x() + capture->w() && capture->y() < hid->y() + hid->h() &&
        hid->y() < capture->y() + capture->h();
    // The HID capture button exists only in HID builds; where it does, it
    // must be visible, inside the slot, and clear of Capture key.
    const bool hid_ok =
        hid == nullptr || (hid->visible_r() &&
                           hid->x() + hid->w() <= name_field->x() + name_field->w());
    expect(capture && name_field && capture->visible_r() &&
               capture->x() + capture->w() <= name_field->x() + name_field->w() && hid_ok &&
               !overlap,
           what);
  };
  check_capture_buttons("capture buttons stay inside the cooldown slot at the default size");
  kit::set_body(14);
  check_capture_buttons("capture buttons stay inside the cooldown slot at body 14");
  kit::set_body(FL_NORMAL_SIZE);
  // Tools > Automation... hosts the automation controls in a tool window.
  app.command(editor::EditorCommand::automation);
  Fl::check();
  if (auto *automation = Access::automation(app)->group();
      expect(automation != nullptr && automation->visible_r(), "the Automation tool window is visible")) {
    inspect_surface(*automation->window(), "Automation");
    automation->window()->hide();
  }
  // Showing the binding page turned advanced settings on; Linux caches that
  // choice per process, so restore it before later cases in this binary.
  app.set_advanced_shown(false);
  app.main_window()->hide();
}

namespace {
// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_1([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile) {
  const int old_body = kit::body();
  kit::set_body(14);
  editor::CooldownGroupsDialog dialog(app.session);
  dialog.show(); Fl::check();
  int work_x{}, work_y{}, work_w{}, work_h{};
  Fl::screen_work_area(work_x, work_y, work_w, work_h, dialog.screen_num());
  auto *save_button = control<Fl_Button>(dialog, "&Save groups");
  auto *cancel_button = control<Fl_Button>(dialog, "&Cancel");
  expect(dialog.w() <= work_w && dialog.h() <= work_h,
         "the cooldown groups dialog fits its work area at body 14");
  expect(save_button && cancel_button && save_button->visible_r() &&
             cancel_button->visible_r() && save_button->y() == cancel_button->y() &&
             save_button->x() < cancel_button->x() &&
             save_button->y() + save_button->h() <= dialog.h(),
         "the body-14 groups dialog keeps Save groups before Cancel in a visible action row");
  expect(dialog.members.size() == app.session.document().profile().cooldowns.size(),
         "every cooldown has a group member row");
  fl_font(FL_HELVETICA, kit::body());
  const int caption_h = fl_height();
  const std::function<Fl_Widget *(Fl_Group &)> find_members_scroll =
      [&find_members_scroll](Fl_Group &group) -> Fl_Widget * {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (child->label() && std::string(child->label()) == "Group members") return child;
      if (auto *nested = dynamic_cast<Fl_Group *>(child))
        if (auto *match = find_members_scroll(*nested)) return match;
    }
    return nullptr;
  };
  auto *members_scroll = dynamic_cast<editor::EditorScroll *>(find_members_scroll(dialog));
  expect((dialog.groups->align() & FL_ALIGN_TOP_LEFT) == FL_ALIGN_TOP_LEFT &&
             dialog.groups->y() - caption_h >= dialog.groups->parent()->y(),
         "the Groups caption sits above its browser at its left edge, like Profiles");
  expect(members_scroll && (members_scroll->align() & FL_ALIGN_TOP_LEFT) == FL_ALIGN_TOP_LEFT &&
             members_scroll->y() - caption_h >= dialog.retrigger->y() + dialog.retrigger->h() &&
             members_scroll->x() > dialog.groups->x() + dialog.groups->w() &&
             members_scroll->x() < dialog.retrigger->x(),
         "the Group members caption sits above its scroll at the label column");
  dialog.hide();
  kit::set_body(old_body);
}

// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_2([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile) {
  std::vector<platform::StoredProfile> many(64);
  for (std::size_t i{}; i < many.size(); ++i) {
    many[i].profile.name = "Profile " + std::to_string(i);
    many[i].profile.id = "profile-" + std::to_string(i);
  }
  editor::ExportSelectionDialog dialog(many, 0);
  dialog.show(); Fl::check();
  int work_x{}, work_y{}, work_w{}, work_h{};
  Fl::screen_work_area(work_x, work_y, work_w, work_h, dialog.screen_num());
  auto *export_button = control<Fl_Button>(dialog, "&Export");
  auto *cancel_button = control<Fl_Button>(dialog, "&Cancel");
  expect(dialog.profiles.size() == 64 && dialog.w() <= work_w && dialog.h() <= work_h,
         "the 64-row export dialog fits its work area");
  expect(export_button && cancel_button && export_button->visible_r() &&
             cancel_button->visible_r() && export_button->y() == cancel_button->y() &&
             export_button->x() < cancel_button->x() &&
             export_button->y() + export_button->h() <= dialog.h(),
         "the 64-row export dialog keeps Export before Cancel in a visible action row");
  dialog.profiles.back()->take_focus(); Fl::check();
  expect(Fl::focus() == dialog.profiles.back(),
         "the last of 64 export check boxes is keyboard reachable");
  dialog.hide();
}

// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_3([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile, [[maybe_unused]] editor::PanelItemDialog &item) {
  editor::ItemPreview *preview = nullptr;
  std::function<void(Fl_Group &)> find_preview =
      [&](Fl_Group &group) {
        for (int i = 0; i < group.children() && !preview; ++i) {
          auto *child = group.child(i);
          if (auto *candidate =
                  dynamic_cast<editor::ItemPreview *>(child))
            preview = candidate;
          else if (auto *nested = child->as_group())
            find_preview(*nested);
        }
      };
  find_preview(item);
  expect(preview != nullptr,
         "the add overlay item dialog has a live preview well");
  if (preview)
    expect(!preview->paint().ops.empty(),
           "the preview well paints the draft item");
  auto *kind = control<Fl_Choice>(item, "Item type");
  auto *custom = control<Fl_Check_Button>(item, "Custom label");
  std::function<Fl_Input *(Fl_Group &)> find_label_input;
  find_label_input = [&](Fl_Group &group) -> Fl_Input * {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *input = dynamic_cast<Fl_Input *>(child);
          input && input->label() &&
          std::string(input->label()).find("label") != std::string::npos)
        return input;
      if (auto *nested = child->as_group())
        if (auto *found = find_label_input(*nested)) return found;
    }
    return nullptr;
  };
  auto *label = find_label_input(item);
  if (preview && kind) {
    for (int k = 1; k <= 5; ++k) {
      kind->value(k);
      kind->do_callback();
      Fl::check();
      preview->draw();
    }
    kind->value(0);
    kind->do_callback();
    Fl::check();
  }
  const int kind_y = kind ? kind->y() : -1;
  const int custom_y = custom ? custom->y() : -1;
  const int label_y = label ? label->y() : -1;
  if (custom && label) {
    custom->value(1);
    custom->do_callback();
    label->value("Dash");
    custom->do_callback();
    Fl::check();
  }
  if (preview)
    expect(editor::accessibility::accessible_description(*preview)
               .find("Dash") != std::string::npos,
           "the preview description names the draft item");
  expect(kind_y == (kind ? kind->y() : -1) &&
             custom_y == (custom ? custom->y() : -1) &&
             label_y == (label ? label->y() : -1),
         "nothing in the left column moves when the preview changes");
}

// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_4([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile, [[maybe_unused]] editor::PanelItemDialog &item) {
  const auto description_of = [&](const core::OverlayItem &current) {
    editor::PanelItemDialog dialog(
        profile, std::nullopt, current,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    const editor::ItemPreview *found = nullptr;
    const std::function<void(Fl_Group &)> find_preview =
        [&](Fl_Group &group) {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            if (auto *candidate =
                    dynamic_cast<const editor::ItemPreview *>(child))
              found = candidate;
            if (auto *nested = child->as_group()) find_preview(*nested);
          }
        };
    find_preview(dialog);
    const auto text = found ? editor::accessibility::accessible_description(*found)
                            : std::string{};
    dialog.hide();
    return text;
  };
  core::OverlayItem known;
  known.content = core::CooldownItem{profile.cooldowns.front().id};
  expect(description_of(known).find("Ready") != std::string::npos,
         "the item preview describes a known cooldown as Ready");
  core::OverlayItem unknown;
  unknown.content = core::CooldownItem{"missing-cooldown"};
  expect(description_of(unknown).find("Unavailable") != std::string::npos,
         "the item preview describes an unknown cooldown as Unavailable");
  const auto before = editor::overlay_paint_draw_call_count();
  editor::ItemPreview preview(0, 0, 10, 10);
  preview.draw();
  expect(editor::overlay_paint_draw_call_count() > before,
         "the item preview draws through the shared overlay painter");
}

// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_5([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile, [[maybe_unused]] editor::PanelItemDialog &item) {
  // Motion: a fake clock and scheduler stepped by hand, no sleeping.
  struct FakeWake {
    bool pending{};
    double delay{};
    Fl_Timeout_Handler handler{};
    void *data{};
  };
  static FakeWake wake;
  static core::TimePoint fake_now{};
  fake_now = core::MonotonicClock::now();
  const editor::SteadyTimeout::Now now_fn = [] { return fake_now; };
  const editor::SteadyTimeout::Scheduler scheduler{
      [](double delay, Fl_Timeout_Handler handler, void *data) {
        wake = FakeWake{true, delay, handler, data};
        return true;
      },
      [](Fl_Timeout_Handler handler, void *data) {
        if (wake.handler == handler && wake.data == data)
          wake.pending = false;
      }};
  const auto flush_wake = [&] {
    if (!wake.pending) return;
    auto *const handler = wake.handler;
    void *const data = wake.data;
    wake.pending = false;
    handler(data);
  };
  const auto ops_key = [](const editor::OverlayPreviewPaint &paint) {
    std::string key;
    for (const auto &op : paint.ops) {
      key += std::to_string(static_cast<int>(op.kind));
      key += '/' + std::to_string(op.rgb);
      key += '/' + op.text;
      key += '/' + std::to_string(op.x) + ',' +
             std::to_string(op.y) + ',' + std::to_string(op.width) +
             ',' + std::to_string(op.height) + ';';
    }
    return key;
  };
  const auto make_dialog = [&] {
    auto *dialog = new editor::PanelItemDialog(
        profile, std::nullopt, std::nullopt,
        [](const auto &) { return std::nullopt; }, nullptr, {},
        core::Panel{}, editor::PanelItemDialog::Announce{}, now_fn,
        scheduler);
    dialog->show();
    Fl::check();
    return dialog;
  };
  const auto find_preview = [](editor::PanelItemDialog &dialog) {
    editor::ItemPreview *found = nullptr;
    const std::function<void(Fl_Group &)> walk = [&](Fl_Group &group) {
      for (int i = 0; i < group.children() && !found; ++i) {
        auto *child = group.child(i);
        if (auto *candidate = dynamic_cast<editor::ItemPreview *>(child))
          found = candidate;
        else if (auto *nested = child->as_group())
          walk(*nested);
      }
    };
    walk(dialog);
    return found;
  };
  editor::set_preview_motion_override_for_testing(true);
  const auto duration = profile.cooldowns.front().duration;
  {
    std::unique_ptr<editor::PanelItemDialog> dialog(make_dialog());
    auto *preview = find_preview(*dialog);
    auto *kind = control<Fl_Choice>(*dialog, "Item type");
    auto *show = control<Fl_Choice>(*dialog, "Show");
    expect(kind && show && preview, "motion fixture controls exist");
    if (kind && show && preview) {
      kind->value(0);
      kind->do_callback();
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      expect(wake.pending,
             "motion on: a Cooling cooldown arms a timeout");
      const std::string first_ops = ops_key(preview->paint());
      const std::string before_desc =
          editor::accessibility::accessible_description(*preview);
      const int kind_y = kind->y();
      fake_now += duration / 4;
      flush_wake();
      expect(wake.pending, "motion on: the tick re-arms the cooldown");
      expect(ops_key(preview->paint()) != first_ops,
             "motion on: stepping by duration/4 changes the frame");
      expect(editor::accessibility::accessible_description(*preview) ==
                 before_desc,
             "motion on: a tick leaves description and lines unchanged");
      expect(kind->y() == kind_y,
             "motion on: a tick leaves the left column in place");
      fake_now += duration;
      flush_wake();
      expect(wake.pending, "motion on: the cooldown loops and re-arms");
      expect(ops_key(preview->paint()) == first_ops,
             "motion on: after the full duration the frame loops");
      expect(editor::accessibility::accessible_description(*preview) ==
                 before_desc,
             "motion on: the looped frame keeps the description");
      show->value(0);
      show->do_callback();
      Fl::check();
      expect(!wake.pending, "motion: Ready leaves nothing pending");
      show->value(1);
      show->do_callback();
      Fl::check();
      expect(wake.pending, "motion on: Cooling again arms a timeout");
      kind->value(4);
      kind->do_callback();
      Fl::check();
      expect(!wake.pending,
             "motion: a kind change to still Lit leaves nothing pending");
      kind->value(0);
      kind->do_callback();
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      dialog->hide();
      expect(!wake.pending, "motion: hiding leaves nothing pending");
    }
  }
  expect(!wake.pending, "motion: destruction leaves nothing pending");
  {
    std::unique_ptr<editor::PanelItemDialog> dialog(make_dialog());
    auto *kind = control<Fl_Choice>(*dialog, "Item type");
    auto *show = control<Fl_Choice>(*dialog, "Show");
    if (kind && show) {
      kind->value(0);
      kind->do_callback();
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      expect(wake.pending, "motion: destruction fixture arms");
    }
  }
  expect(!wake.pending,
         "motion: destroying a moving dialog cancels its timeout");
  editor::set_preview_motion_override_for_testing(false);
  {
    std::unique_ptr<editor::PanelItemDialog> dialog(make_dialog());
    auto *kind = control<Fl_Choice>(*dialog, "Item type");
    auto *show = control<Fl_Choice>(*dialog, "Show");
    if (kind && show) {
      kind->value(0);
      kind->do_callback();
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      expect(!wake.pending, "motion off: Cooling arms nothing");
    }
  }
  {
    // Without test seams the dialog arms the real steady wake: a
    // moving dialog built with the defaults ticks, hides and closes.
    editor::set_preview_motion_override_for_testing(true);
    editor::PanelItemDialog dialog(
        profile, std::nullopt, std::nullopt,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    auto *show = control<Fl_Choice>(dialog, "Show");
    expect(kind && show,
           "motion: a default-scheduler dialog has its controls");
    if (kind && show) {
      kind->value(0);
      kind->do_callback();
      show->value(1);
      show->do_callback();
      Fl::check();
    }
    dialog.hide();
    Fl::check();
  }
  editor::set_preview_motion_override_for_testing(std::nullopt);
  {
    core::OverlayItem draft;
    draft.content = core::CooldownItem{profile.cooldowns.front().id};
    const auto still = editor::stage_item_preview(
        profile, std::nullopt, core::Panel{}, draft, false, 1, fake_now,
        fake_now, false);
    const auto moving = editor::stage_item_preview(
        profile, std::nullopt, core::Panel{}, draft, false, 1,
        fake_now - duration / 2, fake_now, true);
    expect(ops_key(still.paint) == ops_key(moving.paint),
           "motion: the still staging is the moving frame at half");
  }
  {
    core::AutomationProfile automation;
    core::AutomationVariable variable;
    variable.id = "fixture.variable.indicator";
    variable.type = core::AutomationValueType::boolean;
    variable.default_value = core::AutomationValue(true);
    automation.variables.push_back(variable);
    core::OverlayItem draft;
    core::IndicatorItem indicator;
    indicator.variable = "fixture.variable.indicator";
    indicator.flash_hz = 4.0;
    draft.content = indicator;
    const auto at = [&](const long long offset_ms) {
      return editor::stage_item_preview(
          profile, automation, core::Panel{}, draft, false, 1, fake_now,
          fake_now + std::chrono::milliseconds{offset_ms}, true);
    };
    const auto on0 = at(0);
    const auto off = at(200);
    const auto on1 = at(334 + 66);
    expect(on0.next_wakeup.has_value(),
           "flash: the lit indicator schedules its next phase");
    expect(ops_key(on0.paint) != ops_key(off.paint),
           "flash: at 4 Hz the phase is off by 200 ms (3 Hz cap)");
    expect(ops_key(on0.paint) == ops_key(on1.paint),
           "flash: at 4 Hz the phase is on again at the 334 ms period");
  }
}

// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_6([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile, [[maybe_unused]] editor::PanelItemDialog &item) {
  fl_font(FL_HELVETICA_BOLD, 14);
  const std::string wide = "Gallery cooldown ready now";
  const int narrow = 60;
  const auto clipped = editor::preview_text_plan(
      editor::OverlayPreviewTextBound::clip, wide, narrow);
  expect(clipped.text == wide && clipped.clipped,
         "clip mode keeps the full text and clips it to the box");
  const auto ellipsized = editor::preview_text_plan(
      editor::OverlayPreviewTextBound::ellipsis, wide, narrow);
  expect(ellipsized.text.ends_with("...") && !ellipsized.clipped &&
             fl_width(ellipsized.text.c_str()) <= narrow &&
             fl_width(wide.c_str()) > narrow,
         "ellipsis mode ends with ... and fits the box");
  const auto literal = editor::preview_text_plan(
      editor::OverlayPreviewTextBound::ellipsis, "A @B & C", 200);
  expect(literal.text == "A @B & C",
         "text that fits is drawn unchanged, & and @ literal");
  const auto fits_clip = editor::preview_text_plan(
      editor::OverlayPreviewTextBound::clip, "Dash", 200);
  expect(fits_clip.text == "Dash", "fitting clip text is unchanged");
}

// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_7([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile, [[maybe_unused]] editor::PanelItemDialog &item) {
  core::GameProfile readme_profile = profile;
  if (!readme_profile.panels.empty() && !readme_profile.cooldowns.empty()) {
    auto &readme_panel = readme_profile.panels.front();
    readme_panel.style = core::PanelStyle::bar;
    readme_panel.bar.text_color = 0xF1F5F7U;
    readme_panel.bar.fill_color = 0x50BAC8U;
    readme_profile.cooldowns.front().name = "A";
  }
  core::GameProfile passing_profile = profile;
  if (!passing_profile.panels.empty() &&
      !passing_profile.cooldowns.empty()) {
    auto &passing_panel = passing_profile.panels.front();
    passing_panel.style = core::PanelStyle::bar;
    passing_panel.bar.text_color = 0x141414U;
    passing_panel.bar.background_color = 0xFFFFFFU;
    passing_panel.bar.border_color = 0x141414U;
    passing_panel.bar.fill_color = 0x6E8FB8U;
    passing_profile.cooldowns.front().name = "A";
  }
  const auto preview_description =
      [](editor::PanelItemDialog &dialog) {
        editor::ItemPreview *found = nullptr;
        const std::function<void(Fl_Group &)> visit =
            [&](Fl_Group &group) {
              for (int i = 0; i < group.children() && !found; ++i) {
                auto *child = group.child(i);
                if (auto *candidate =
                        dynamic_cast<editor::ItemPreview *>(child))
                  found = candidate;
                else if (auto *nested = child->as_group())
                  visit(*nested);
              }
            };
        if (auto *group = dialog.as_group()) visit(*group);
        return found ? editor::accessibility::accessible_description(*found)
                     : std::string{};
      };
  const auto contains = [](const std::string &text, const char *word) {
    return text.find(word) != std::string::npos;
  };
  const auto described = [&](const core::GameProfile &dialog_profile) {
    editor::PanelItemDialog dialog(
        dialog_profile, std::nullopt, std::nullopt,
        [](const auto &) { return std::nullopt; }, nullptr, "",
        dialog_profile.panels.front());
    dialog.show();
    Fl::check();
    const auto text = preview_description(dialog);
    dialog.hide();
    return text;
  };
  const auto failing = described(readme_profile);
  expect(contains(failing, "Light text #F1F5F7 on the fill #50BAC8") &&
             contains(failing, "try #141414"),
         "readability lines warn text against the fill with the "
         "#141414 suggestion");
  const auto passing = described(passing_profile);
  expect(!contains(passing, "is only") &&
             !contains(passing, "is cut to fit"),
         "a passing profile has no readability lines");
  {
    std::optional<editor::PanelItemDraft> saved;
    editor::PanelItemDialog dialog(
        readme_profile, std::nullopt, std::nullopt,
        [&](const auto &draft) {
          saved = draft;
          return std::nullopt;
        });
    dialog.show();
    Fl::check();
    auto *kind_field = control<Fl_Choice>(dialog, "Item type");
    auto *custom = control<Fl_Check_Button>(dialog, "Custom label");
    auto *label = control<Fl_Input>(dialog, "Item label");
    auto *primary = control<Fl_Button>(dialog, "&Add item");
    const int kind_y_before = kind_field ? kind_field->y() : -1;
    if (custom && label) {
      custom->value(1);
      custom->do_callback();
      label->value("A very long custom label that cannot fit the card");
      label->do_callback();
    }
    Fl::check();
    const auto long_text = preview_description(dialog);
    expect(contains(long_text,
                    "A very long custom label that cannot fit the card") &&
               contains(long_text, "is cut to fit the"),
           "a long label gives the cut readability line in the "
           "description");
    expect(kind_field && kind_field->y() == kind_y_before && primary &&
               primary->active() &&
               primary->y() + primary->h() <= dialog.h(),
           "with readability lines the footer stays visible and the "
           "left column does not move");
    if (primary) primary->do_callback();
    Fl::check();
    expect(saved.has_value() &&
               saved->item.label ==
                   "A very long custom label that cannot fit the card",
           "readability lines never block saving and the draft is "
           "unchanged");
    dialog.hide();
  }
}

// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_8([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile, [[maybe_unused]] editor::PanelItemDialog &item) {
  core::AutomationProfile show_automation;
  core::AutomationVariable count_variable;
  count_variable.id = "count";
  count_variable.type = core::AutomationValueType::integer;
  count_variable.default_value = core::AutomationValue(std::int64_t{0});
  core::AutomationVariable flag_variable;
  flag_variable.id = "flag";
  flag_variable.type = core::AutomationValueType::boolean;
  flag_variable.default_value = core::AutomationValue(false);
  show_automation.variables = {count_variable, flag_variable};
  core::AutomationAction create_timer;
  create_timer.kind = core::AutomationActionKind::create_timer;
  create_timer.target = "tick";
  core::AutomationRule timer_rule;
  timer_rule.actions = {create_timer};
  core::AutomationDefinition timer_definition;
  timer_definition.id = "timer-rule";
  timer_definition.rules = {timer_rule};
  show_automation.automations = {timer_definition};
  core::GameProfile active_profile = profile;
  if (!active_profile.cooldowns.empty())
    active_profile.cooldowns.front().active_duration =
        core::Milliseconds{4000};
  const auto find_preview = [](Fl_Widget &root) {
    editor::ItemPreview *found = nullptr;
    const std::function<void(Fl_Group &)> visit = [&](Fl_Group &group) {
      for (int i = 0; i < group.children() && !found; ++i) {
        auto *child = group.child(i);
        if (auto *candidate = dynamic_cast<editor::ItemPreview *>(child))
          found = candidate;
        else if (auto *nested = child->as_group())
          visit(*nested);
      }
    };
    if (auto *group = root.as_group()) visit(*group);
    return found;
  };
  const auto description = [&](editor::PanelItemDialog &dialog) {
    auto *preview = find_preview(dialog);
    return preview
               ? editor::accessibility::accessible_description(*preview)
               : std::string{};
  };
  const auto contains = [](const std::string &text, const char *word) {
    return text.find(word) != std::string::npos;
  };
  const auto save_with = [&](const core::GameProfile &dialog_profile,
                             int kind_value, int show_value, bool bright) {
    std::optional<editor::PanelItemDraft> saved;
    editor::PanelItemDialog dialog(
        dialog_profile, show_automation, std::nullopt,
        [&](const auto &draft) {
          saved = draft;
          return std::nullopt;
        });
    dialog.show();
    Fl::check();
    if (auto *kind = control<Fl_Choice>(dialog, "Item type")) {
      kind->value(kind_value);
      kind->do_callback();
    }
    if (auto *show = control<Fl_Choice>(dialog, "Show")) {
      show->value(show_value);
      show->do_callback();
    }
    if (bright) {
      if (auto *backdrop = control<Fl_Choice>(dialog, "Backdrop")) {
        backdrop->value(1);
        backdrop->do_callback();
      }
    }
    Fl::check();
    if (auto *primary = control<Fl_Button>(dialog, "&Add item"))
      primary->do_callback();
    Fl::check();
    dialog.hide();
    return saved;
  };
  {
    editor::PanelItemDialog dialog(
        profile, show_automation, std::nullopt,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    auto *show = control<Fl_Choice>(dialog, "Show");
    auto *backdrop = control<Fl_Choice>(dialog, "Backdrop");
    expect(kind && show && backdrop,
           "the item dialog has Show and Backdrop choices under the well");
    if (kind && show && backdrop) {
      kind->value(0);
      kind->do_callback();
      Fl::check();
      std::string words[3];
      for (int state = 0; state < 3; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        words[state] = description(dialog);
      }
      expect(contains(words[0], "Ready") &&
                 contains(words[1], "Cooling") &&
                 contains(words[2], "Unavailable"),
             "cooldown Show states describe Ready, Cooling and Unavailable");
      show->value(2);
      show->do_callback();
      kind->value(3);
      kind->do_callback();
      Fl::check();
      expect(show->value() == 0,
             "changing the item kind resets Show to its first state");
      kind->value(0);
      kind->do_callback();
      const int kind_y = kind->y();
      backdrop->value(1);
      backdrop->do_callback();
      Fl::check();
      auto *preview = find_preview(dialog);
      expect(preview &&
                 preview->backdrop() ==
                     editor::PreviewBackdropKind::bright &&
                 kind->y() == kind_y,
             "the Backdrop choice reaches the well paint without moving "
             "fields");
    }
    dialog.hide();
  }
  {
    const auto baseline = save_with(profile, 0, 0, false);
    const auto staged = save_with(profile, 0, 1, true);
    const auto cooldown_id =
        [](const std::optional<editor::PanelItemDraft> &saved) {
          if (!saved) return std::string{};
          if (const auto *item =
                  std::get_if<core::CooldownItem>(&saved->item.content))
            return item->cooldown_id;
          return std::string{};
        };
    expect(baseline && staged &&
               cooldown_id(baseline) == cooldown_id(staged) &&
               baseline->item.label == staged->item.label,
           "Show and Backdrop do not change the saved item");
  }
  {
    editor::PanelItemDialog dialog(
        profile, show_automation, std::nullopt,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    auto *show = control<Fl_Choice>(dialog, "Show");
    std::string automation_words[3];
    std::string counter_words[4];
    std::string counter_plain[4];
    std::string indicator_off_word;
    std::string indicator_words[4];
    if (kind && show) {
      kind->value(1);
      kind->do_callback();
      Fl::check();
      for (int state = 0; state < 3; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        automation_words[state] = description(dialog);
      }
      kind->value(3);
      kind->do_callback();
      Fl::check();
      if (auto *maximum =
              control<Fl_Input>(dialog, "Counter maximum (optional)")) {
        maximum->value("8");
        maximum->do_callback();
      }
      Fl::check();
      for (int state = 0; state < 4; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        counter_words[state] = description(dialog);
      }
      if (auto *maximum =
              control<Fl_Input>(dialog, "Counter maximum (optional)")) {
        maximum->value("");
        maximum->do_callback();
      }
      Fl::check();
      for (int state = 0; state < 4; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        counter_plain[state] = description(dialog);
      }
      kind->value(4);
      kind->do_callback();
      Fl::check();
      if (auto *flash = control<Fl_Input>(dialog, "Flash Hz (0 = off)")) {
        flash->value("2");
        flash->do_callback();
      }
      Fl::check();
      for (int state = 0; state < 4; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        indicator_words[state] = description(dialog);
      }
      if (auto *flash = control<Fl_Input>(dialog, "Flash Hz (0 = off)")) {
        flash->value("0");
        flash->do_callback();
      }
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      indicator_off_word = description(dialog);
    }
    expect(contains(automation_words[0], "Running") &&
               contains(automation_words[1], "Stopped") &&
               contains(automation_words[2], "Unavailable"),
           "automation timer Show states describe Running, Stopped and "
           "Unavailable");
    expect(contains(counter_words[0], "0/8") &&
               contains(counter_words[1], "4/8") &&
               contains(counter_words[2], "8/8") &&
               contains(counter_words[3], "Unavailable"),
           "counter Show states describe 0, Half, Maximum and Unavailable");
    expect(contains(indicator_words[0], "Lit") &&
               !contains(indicator_words[0], "flashing") &&
               contains(indicator_words[1], "Lit flashing") &&
               contains(indicator_words[2], "Off") &&
               contains(indicator_words[3], "Unavailable"),
           "indicator Show states describe Lit, Lit flashing, Off and "
           "Unavailable");
    expect(counter_plain[0] != counter_plain[1] &&
               counter_plain[1] != counter_plain[2] &&
               counter_plain[0] != counter_plain[2] &&
               contains(counter_plain[3], "Unavailable"),
           "counter Show values stay distinct without a maximum");
    expect(contains(indicator_off_word, "Lit (Flash Hz is off)") &&
               !contains(indicator_off_word, "flashing"),
           "indicator Show Lit flashing with the flash off says the "
           "rate is off");
    dialog.hide();
  }
  {
    double saved_flash{-1.0};
    editor::PanelItemDialog dialog(
        profile, show_automation, std::nullopt,
        [&](const editor::PanelItemDraft &accepted) {
          if (const auto *item = std::get_if<core::IndicatorItem>(
                  &accepted.item.content))
            saved_flash = item->flash_hz;
          return std::nullopt;
        });
    dialog.show();
    Fl::check();
    if (auto *kind = control<Fl_Choice>(dialog, "Item type")) {
      kind->value(4);
      kind->do_callback();
    }
    if (auto *source = control<Fl_Choice>(dialog, "Source");
        source && source->value() < 0)
      source->value(0);
    if (auto *flash = control<Fl_Input>(dialog, "Flash Hz (0 = off)"))
      flash->value("2");
    Fl::check();
    if (auto *primary = control<Fl_Button>(dialog, "&Add item"))
      primary->do_callback();
    expect(saved_flash == 2.0,
           "saving from the preview keeps the indicator flash_hz");
    dialog.hide();
  }
  {
    editor::PanelItemDialog dialog(
        active_profile, show_automation, std::nullopt,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    auto *show = control<Fl_Choice>(dialog, "Show");
    std::string active_words[3];
    if (kind && show) {
      kind->value(2);
      kind->do_callback();
      Fl::check();
      for (int state = 0; state < 3; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        active_words[state] = description(dialog);
      }
    }
    expect(contains(active_words[0], "Running") &&
               contains(active_words[1], "Stopped") &&
               contains(active_words[2], "Unavailable"),
           "active timer Show states describe Running, Stopped and "
           "Unavailable");
    dialog.hide();
  }
  {
    const int old_body = kit::body();
    kit::set_body(14);
    editor::PanelItemDialog dialog(
        profile, show_automation, std::nullopt,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *primary = control<Fl_Button>(dialog, "&Add item");
    expect(dialog.w() <= Fl::w() && dialog.h() <= Fl::h() && primary &&
               primary->visible_r(),
           "the item dialog fits at body 14 with its footer visible");
    dialog.hide();
    kit::set_body(old_body);
  }
}

// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_9([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile, [[maybe_unused]] editor::PanelItemDialog &item) {
  editor::PanelItemDialog add_item(profile, std::nullopt, std::nullopt,
                                   [](const auto &) { return std::nullopt; },
                                   nullptr, "Panel \u201C@Test & Co\u201D \u00B7 card \u00B7 row");
  add_item.show();
  Fl::check();
  auto *primary = control<Fl_Button>(add_item, "&Add item");
  auto *cancel = control<Fl_Button>(add_item, "&Cancel");
  expect(primary && cancel && primary->visible_r() && cancel->visible_r() &&
             primary->x() < cancel->x() &&
             primary->y() + primary->h() <= add_item.h() &&
             cancel->y() + cancel->h() <= add_item.h(),
         "the add overlay item dialog keeps Add item before Cancel in a visible footer");
  bool literal_caption = false;
  const std::function<void(Fl_Group &)> find_caption = [&](Fl_Group &group) {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *text = dynamic_cast<kit::WrappedText *>(child);
          text && text->label() &&
          std::string_view(text->label()).find("@@Test & Co") != std::string_view::npos)
        literal_caption = true;
      if (auto *nested = child->as_group()) find_caption(*nested);
    }
  };
  find_caption(add_item);
  expect(literal_caption, "the panel caption shows a user panel name literally");
  bool curly_caption = false;
  const std::function<void(Fl_Group &)> find_curly = [&](Fl_Group &group) {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *text = dynamic_cast<kit::WrappedText *>(child);
          text && text->label()) {
        const std::string_view label(text->label());
        if (label.find("\xE2\x80\x9C") != std::string_view::npos &&
            label.find("\xC2\xB7") != std::string_view::npos)
          curly_caption = true;
      }
      if (auto *nested = child->as_group()) find_curly(*nested);
    }
  };
  find_curly(add_item);
  expect(curly_caption,
         "the panel caption keeps U+201C quotes and U+00B7 middle dots");
  auto *kind_choice = control<Fl_Choice>(add_item, "Item type");
  auto *source_choice = control<Fl_Choice>(add_item, "Source");
  auto *label_input = control<Fl_Input>(add_item, "Item label");
  auto *maximum_input =
      control<Fl_Input>(add_item, "Counter maximum (optional)");
  auto *display_choice = control<Fl_Choice>(add_item, "Counter display");
  auto *flash_input = control<Fl_Input>(add_item, "Flash Hz (0 = off)");
  auto *interval_input = control<Fl_Input>(add_item, "Preset seconds");
  expect(kind_choice && source_choice && label_input && maximum_input &&
             display_choice && flash_input && interval_input,
         "the add overlay item dialog exposes every labeled field");
  if (kind_choice && source_choice && label_input && maximum_input &&
      display_choice && flash_input && interval_input) {
    fl_font(FL_HELVETICA, kit::body());
    const int label_h = fl_height();
    for (int kind_index = 0; kind_index < 6; ++kind_index) {
      kind_choice->value(kind_index);
      kind_choice->do_callback();
      Fl::check();
      std::vector<Fl_Widget *> labeled{kind_choice, source_choice,
                                       label_input};
      if (kind_index == 3) {
        labeled.push_back(maximum_input);
        labeled.push_back(display_choice);
      }
      if (kind_index == 4) labeled.push_back(flash_input);
      if (kind_index == 5) labeled.push_back(interval_input);
      int previous_bottom = labeled.front()->parent()->y();
      bool reserved = true;
      for (auto *widget : labeled) {
        if (!widget->visible_r() || !widget->label() || !widget->label()[0])
          reserved = false;
        // Without FL_ALIGN_TOP_LEFT the label draws left of the column
        // (FLTK's Fl_Input/Fl_Choice default) and is clipped away, even
        // though the strip above is reserved.
        if (!(widget->align() & FL_ALIGN_TOP) ||
            (widget->align() & FL_ALIGN_INSIDE))
          reserved = false;
        if (widget->y() - label_h < previous_bottom) reserved = false;
        previous_bottom = widget->y() + widget->h();
      }
      expect(reserved,
             "the add overlay item dialog reserves a visible label strip "
             "above every field (top-aligned label) for kind " +
                 std::to_string(kind_index));
    }
    kind_choice->value(0);
    kind_choice->do_callback();
    Fl::check();
  }
  add_item.hide();
}

// Split out of fltk_kit_dialog_control_geometry to bound its /analyze stack frame (C6262).
void dialog_geometry_part_10([[maybe_unused]] editor::EditorApp &app, [[maybe_unused]] const core::GameProfile &profile, [[maybe_unused]] editor::PanelItemDialog &item) {
  bool applied = false;
  core::OverlayItem current;
  current.content = core::IndicatorItem{"flag", 1.0};
  editor::PanelItemDialog edit_item(
      profile, std::nullopt, current,
      [&](const auto &) { applied = true; return std::nullopt; });
  edit_item.show();
  Fl::check();
  auto *primary = control<Fl_Button>(edit_item, "&Save item");
  auto *flash = control<Fl_Input>(edit_item, "Flash Hz (0 = off)");
  expect(primary && flash, "the edit overlay item dialog has Save item and Flash Hz");
  if (primary && flash) {
    flash->value("9");
    primary->do_callback();
    expect(edit_item.shown() && !applied,
           "a refused overlay item edit keeps the dialog open without applying");
    expect(Fl::focus() == flash,
           "a refused overlay item edit focuses the Flash Hz field");
  }
  edit_item.hide();
}

} // namespace

void fltk_kit_dialog_control_geometry() {
  layerc::test::EditorTestEnvironment fixture("layerc-kit-dialog", layerc::test::EditorTestScope::widget);
  const auto profile = write_fixture();
  editor::install_editor_style();
  editor::EditorApp app;
  app.build();
  app.show();
  Fl::check();
  {
    editor::OptionsWindow options({}, app.appearance(), 640,
                                  [](const auto &) { return std::nullopt; }, {}, {});
    show_and_inspect(options);
    editor::CooldownGroupsDialog groups(app.session);
    show_and_inspect(groups);
    dialog_geometry_part_1(app, profile);
    editor::ExportSelectionDialog selection(app.session.profiles().profiles, 0);
    show_and_inspect(selection);
    dialog_geometry_part_2(app, profile);
    editor::PanelItemDialog item(profile, std::nullopt, std::nullopt,
                                 [](const auto &) { return std::nullopt; });
    show_and_inspect(item);
    dialog_geometry_part_3(app, profile, item);
    dialog_geometry_part_4(app, profile, item);
    dialog_geometry_part_5(app, profile, item);
    dialog_geometry_part_6(app, profile, item);
    dialog_geometry_part_7(app, profile, item);
    dialog_geometry_part_8(app, profile, item);
    dialog_geometry_part_9(app, profile, item);
    dialog_geometry_part_10(app, profile, item);
  }
  dialog_key_outcomes(app, profile);
  inspect_modal("Appearance — LayerE", [&] { app.command(editor::EditorCommand::appearance); });
  {
    ModalProbe probe("Capture focused binding", [](Fl_Window &window) {
      inspect_surface(window, "Capture focused binding");
      for (const char *label : {"Clear", "Use chord", "Cancel"}) {
        auto *button = control<Fl_Button>(window, label);
        expect(button && button->visible_r() && button->y() + button->h() <= window.h() &&
                   button->x() >= 0 && button->x() + button->w() <= window.w(),
               "the binding capture fit keeps every action button inside the window");
      }
      auto *pad = control<Fl_Box>(window, "Mouse capture area: click a button or turn the wheel here");
      auto *use_chord = control<Fl_Button>(window, "Use chord");
      auto *clear = control<Fl_Button>(window, "Clear");
      expect(pad && use_chord && clear, "the binding capture pad and footer are reachable");
      if (pad && use_chord && clear) {
        const int pad_y = pad->y();
        const int use_y = use_chord->y();
        editor::binding_capture_record_gallery_key(window);
        expect(pad->y() == pad_y && use_chord->y() == use_y,
               "recording a chord does not move the capture pad or the footer");
        clear->do_callback();
        expect(pad->y() == pad_y && use_chord->y() == use_y,
               "clearing the chord does not move the capture pad or the footer");
      }
    });
    (void)editor::capture_focused_binding();
  }
  {
    ModalProbe probe("Choose color", [](Fl_Window &window) {
      inspect_surface(window, "Choose color");
      close_by_key(window, control<Fl_Input>(window), FL_KP_Enter);
    });
    const auto choice = editor::overlay_color_choice({0x334455, 0, 0, 0xFFFFFF, true},
        editor::OverlayColorPart::fill, "panel fixture");
    expect(editor::choose_color(*app.main_window(), choice) == 0x334455,
           "Choose color retains its keypad Enter return button");
  }
  inspect_modal("Panel colors — LayerE", [&] {
    (void)editor::edit_panel_colors(*app.main_window(), {}, "panel fixture", true);
  });
  inspect_modal("Keyboard shortcuts — LayerE", [&] { app.command(editor::EditorCommand::shortcuts_help); });
  inspect_modal("About LayerE", [&] { app.command(editor::EditorCommand::about); });
  for (const auto &[command, title] : {
      std::pair{editor::EditorCommand::diagnostics, "Runtime diagnostics — LayerE"},
      std::pair{editor::EditorCommand::tasks, "Detected Tasks — LayerE"}}) {
    app.command(command);
    Fl::check();
    auto *window = Fl::first_window();
    while (window && name(*window) != title) window = Fl::next_window(window);
    if (expect(window && window != app.main_window(),
               std::string(title) + ": modeless command opens its own window")) {
      inspect_surface(*window, title);
      if (command == editor::EditorCommand::diagnostics) window->do_callback();
      else {
        auto *rows = control<Fl_Hold_Browser>(*window);
        auto *close = control<Fl_Button>(*window, "Close");
        expect(rows && close && close->y() + close->h() <= window->h() &&
                   close->x() + close->w() <= window->w(),
               "Detected Tasks keeps its action row inside the window at the largest body");
        if (rows && close) {
          const int list_h = rows->h(), window_h = window->h();
          window->size(window->w(), window_h + kit::scaled(120));
          Fl::check();
          expect(rows->h() == list_h + kit::scaled(120) && window->h() == window_h + kit::scaled(120) &&
                     close->y() + close->h() <= window->h(),
                 "Detected Tasks grows its list by the resize delta with the action row kept");
        }
        window->hide();
      }
    }
  }
  HidFixture hid;
  {
    ModalProbe probe("Capture HID binding", [&](Fl_Window &window) {
      inspect_surface(window, "Capture HID binding");
      auto *save = control<Fl_Button>(window, "Use binding");
      auto *cancel = control<Fl_Button>(window, "Cancel");
      expect(save && cancel && save->x() < cancel->x() && save->y() == cancel->y() &&
                 save->x() + save->w() <= window.w() && cancel->x() + cancel->w() <= window.w(),
             "HID dialog footer is primary-first with its action row inside the window");
      if (auto *capture = control<Fl_Button>(window, "Capture")) capture->do_callback();
      if (expect(static_cast<bool>(hid.update), "fixture is listening for a HID control")) {
        hid.update({false, core::HidControlBinding{}, "Fixture control"});
        close_by_key(window, control<Fl_Input>(window, "Stable slot (1–32)"), FL_KP_Enter);
      }
    });
    expect(editor::capture_hid_binding(hid, app.appearance(), nullptr,
                                       [](const auto &, bool) { return std::nullopt; }),
           "HID binding retains its enabled keypad Enter activation");
  }
  {
    ModalProbe probe("Capture HID binding", [&](Fl_Window &window) {
      if (auto *capture = control<Fl_Button>(window, "Capture")) capture->do_callback();
      if (expect(static_cast<bool>(hid.update), "fixture is listening for a HID control")) {
        hid.update({false, core::HidControlBinding{}, "Fixture control"});
        close_by_key(window, control<Fl_Input>(window, "Stable slot (1–32)"), FL_Enter);
      }
    });
    expect(editor::capture_hid_binding(hid, app.appearance(), nullptr,
                                       [](const auto &, bool) { return std::nullopt; }),
           "HID binding retains its enabled Enter activation");
  }
#ifdef _WIN32
  {
    editor::WindowsWindowDecorator decorator;
    struct ResetPrompt {
      ~ResetPrompt() {
        editor::set_file_prompt_observer_for_test({});
        editor::set_native_file_presenter_for_test({});
        editor::set_editor_capture_exclusion(false);
      }
    } reset;
    bool inspected = false;
    editor::set_editor_capture_exclusion(true);
    editor::set_native_file_presenter_for_test([](const auto &, const auto &) {
      expect(false, "the typed file prompt does not reach the native chooser on cancel");
      return std::nullopt;
    });
    editor::set_file_prompt_observer_for_test([&](const auto &view, const auto stage) {
      if (stage != editor::FilePromptStage::shown_and_verified) return;
      inspect_surface(view.window, "Fixture file prompt");
      inspected = true;
      view.cancel.do_callback();
    });
    expect(!editor::choose_editor_file({app, editor::EditorFileRequest::Mode::open,
        "Fixture file prompt", "Import", "JSON", {"json"}}) && inspected,
        "the private file prompt was inspected and cancelled");
  }
#else
  const int calibration_body = kit::body();
  for (const int body : {12, 14}) {
    kit::set_body(body);
    auto seed = editor::CalibrationModel::open(profile, profile.cooldowns.front().id, std::nullopt);
    if (expect(seed.has_value(), "the calibration fixture has a selected cooldown")) {
      ModalProbe probe("LayerE — X11 visual calibration", [](Fl_Window &window) {
        inspect_surface(window, "LayerE — X11 visual calibration");
        int work_x{}, work_y{}, work_w{}, work_h{};
        Fl::screen_work_area(work_x, work_y, work_w, work_h, window.screen_num());
        auto *apply = control<Fl_Button>(window, "&Apply calibration");
        auto *cancel = control<Fl_Button>(window, "&Cancel");
        expect(window.w() <= work_w && window.h() <= work_h && apply && cancel &&
                   apply->visible_r() && cancel->visible_r() && apply->y() == cancel->y() &&
                   apply->x() < cancel->x() &&
                   apply->y() + apply->h() <= window.h() && cancel->x() + cancel->w() <= window.w() &&
                   editor::is_primary_button(*apply),
               "the calibration dialog fits its work area with Apply before Cancel visible");
        // No field or caption may extend past the body width: fields and
        // captions wrap the capped width instead of pushing the dialog
        // wider than it was. The content writes fields in
        // [origin, origin+width] (mark-placed in the scroll body), so the
        // walk accumulates from the content group and bounds by that span.
        Fl_Group *content = nullptr;
        for (int i = 0; i < window.children() && !content; ++i)
          if (auto *scroll = dynamic_cast<Fl_Scroll *>(window.child(i)))
            for (int j = 0; j < scroll->children(); ++j)
              if (auto *group = dynamic_cast<Fl_Group *>(scroll->child(j))) content = group;
        const auto inside_body = [&content](Fl_Group &group, int origin_x, int origin_y,
                                            const auto &self) -> bool {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            const int child_x = origin_x + child->x();
            const int child_y = origin_y + child->y();
            if (child_x < content->x() || child_y < content->y() ||
                child_x + child->w() > content->x() + content->w() ||
                child_y + child->h() > content->y() + content->h())
              return false;
            if (auto *nested = dynamic_cast<Fl_Group *>(child))
              if (!self(*nested, child_x, child_y, self)) return false;
          }
          return true;
        };
        expect(window.w() <= 1060 && content &&
                   inside_body(*content, 0, 0, inside_body),
               "the calibration dialog stays within the old fixed footprint with nothing clipped");
        const std::function<editor::EditorStatusMark *(Fl_Group &)> find_mark =
            [&find_mark](Fl_Group &group) -> editor::EditorStatusMark * {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(child)) return mark;
            if (auto *nested = dynamic_cast<Fl_Group *>(child))
              if (auto *mark = find_mark(*nested)) return mark;
          }
          return nullptr;
        };
        auto *mark = find_mark(window);
        expect(mark && mark->kind() == editor::StatusKind::none,
               "the calibration dialog starts without a failure mark");
        const std::function<editor::CalibrationPreview *(Fl_Group &)> find_preview =
            [&find_preview](Fl_Group &group) -> editor::CalibrationPreview * {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            if (auto *preview = dynamic_cast<editor::CalibrationPreview *>(child)) return preview;
            if (auto *nested = dynamic_cast<Fl_Group *>(child))
              if (auto *found = find_preview(*nested)) return found;
          }
          return nullptr;
        };
        if (auto *preview = find_preview(window)) {
          const int preview_h = preview->h();
          window.resize(window.x(), window.y(), window.w(), window.h() + kit::scaled(120));
          Fl::check();
          expect(preview->h() == preview_h + kit::scaled(120),
                 "the calibration preview takes the full resize delta");
        }
        if (apply) apply->do_callback();
        Fl::check();
        auto *status = control<Fl_Multiline_Output>(window, "Capture / live match status");
        expect(window.shown() && mark && mark->kind() == editor::StatusKind::failure && status &&
                   std::string(status->value()) == core::calibration_sampling_required,
               "an unsampled Apply is refused in place under the failure mark");
      });
      (void)editor::run_x11_calibration({}, std::move(*seed), [](const auto &) { return std::string("Not used"); });
    }
  }
  kit::set_body(calibration_body);
#endif
  app.main_window()->hide();
}
#endif
