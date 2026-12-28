// Actual FLTK item controls in private fixtures, not physical-input evidence.
#include "linux_editor_test_access.hpp"
#include "accessible_widgets.hpp"
#include "editor_popup.hpp"
#include "a11y/fltk_semantics.hpp"
#include "layerc/platform/profile_store.hpp"
#include "layerc/platform/text.hpp"
#include "platform/services.hpp"
#include "profile_edit.hpp"
#include "editor_test_environment.hpp"
#include "editor_appearance.hpp"
#include "editor_style.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Tabs.H>
#include <FL/fl_draw.H>
#include <FL/platform.H>
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
namespace editor = layerc::editor;
namespace core = layerc::core;
namespace test = layerc::test;
using test::expect;

class Fixture final {
public:
  Fixture()
      : temp_("layerc-editor-items", layerc::test::EditorTestScope::widget,
              "item tests use a private control namespace") {}

private:
  layerc::test::EditorTestEnvironment temp_;
};

template <typename T>
T *field(Fl_Group &group, const std::string &label) {
  for (int index = 0; index < group.children(); ++index) {
    auto *child = group.child(index);
    if (auto *value = dynamic_cast<T *>(child); value && child->label()) {
      // Button labels carry a '&' access key; tests address controls by
      // their visible text.
      std::string text = child->label();
      text.erase(std::remove(text.begin(), text.end(), '&'), text.end());
      if (label == text) return value;
    }
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *value = field<T>(*nested, label)) return value;
  }
  return nullptr;
}
template <typename T>
T &required(Fl_Group &group, const std::string &label) {
  auto *value = field<T>(group, label);
  if (!expect(value != nullptr, "item control exists: " + label))
    throw std::runtime_error("Missing item control: " + label);
  return *value;
}
void choose(Fl_Group &group, const std::string &label, const int value) {
  auto &choice = required<Fl_Choice>(group, label);
  choice.value(value);
  choice.do_callback();
}
void click(Fl_Group &group, const std::string &label) {
  required<Fl_Button>(group, label).do_callback();
}

class ModalReply final {
public:
  using Step = std::function<void(Fl_Group &)>;
  explicit ModalReply(std::vector<Step> steps) : steps_(std::move(steps)) {
    Fl::add_timeout(.001, tick, this);
  }
  ~ModalReply() { Fl::remove_timeout(tick, this); }
  [[nodiscard]] bool delivered() const { return position_ == steps_.size(); }

private:
  static void tick(void *data) {
    auto &self = *static_cast<ModalReply *>(data);
    if (auto *modal = Fl::modal()) {
      self.steps_[self.position_++](*modal);
      if (self.position_ == self.steps_.size()) {
        if (modal->shown()) {
          expect(false, "last modal test step must dismiss the item dialog");
          modal->hide();
        }
        return;
      }
    } else if (++self.attempts_ >= 100)
      return;
    Fl::add_timeout(.001, tick, &self);
  }
  std::vector<Step> steps_;
  std::size_t position_{};
  int attempts_{};
};

void setup(editor::EditorApp &app) {
  app.build();
  editor::EditorAppTestAccess::window(app).show();
  app.command(editor::EditorCommand::new_profile);
  expect(!app.session.edit_items([](auto &profile, auto &automation) -> std::optional<std::string> {
    profile.game.executable_name = "items-fixture.exe";
    profile.cooldowns.front().active_duration = core::Milliseconds(2000);
    profile.panels.front().cooldown_ids = {profile.cooldowns.front().id};
    core::AutomationProfile graph;
    graph.profile_id = profile.id;
    graph.variables = {{.id = "count",
                        .type = core::AutomationValueType::integer,
                        .default_value = core::AutomationValue(std::int64_t{5}),
                        .persistent = false},
                       {.id = "flag",
                        .type = core::AutomationValueType::boolean,
                        .default_value = core::AutomationValue(true),
                        .persistent = false},
                       {.id = "ratio",
                        .type = core::AutomationValueType::number,
                        .default_value = core::AutomationValue(1.5),
                        .persistent = false},
                       {.id = "title",
                        .type = core::AutomationValueType::string,
                        .default_value = core::AutomationValue(std::string("ignored")),
                        .persistent = false}};
    core::AutomationAction action;
    action.kind = core::AutomationActionKind::create_timer;
    action.target = "cast";
    action.value =
        core::expr::literal(core::AutomationValue(core::DurationValue{core::Milliseconds(5000)}));
    core::AutomationRule rule;
    rule.id = "start";
    rule.event = core::AutomationEventKind::session_started;
    rule.actions.push_back(std::move(action));
    core::AutomationDefinition definition;
    definition.id = "startup";
    definition.name = "Startup";
    definition.rules.push_back(std::move(rule));
    graph.automations.push_back(std::move(definition));
    automation = std::move(graph);
    return std::nullopt;
  }),
         "item fixture installs one validated base/module transaction");
  app.refresh();
  editor::EditorAppTestAccess::show_page(app, editor::EditorAppTestAccess::panel_tab(app));
  Fl::check();
}
void add(editor::EditorApp &app, const int kind,
         const std::function<void(Fl_Group &)> &configure = {}) {
  ModalReply reply({[&](Fl_Group &dialog) {
    choose(dialog, "Item type", kind);
    if (configure) configure(dialog);
    click(dialog, "Add item");
  }});
  editor::EditorAppTestAccess::add_item(app)->do_callback();
  expect(reply.delivered(), "the real Add item dialog applied its field buffer");
}
void populate_opaque_rows(editor::EditorApp &app, const std::size_t count) {
  expect(!app.session.edit_items([&](auto &candidate, auto &) -> std::optional<std::string> {
    using Value = core::json::Value;
    auto &target = candidate.panels.front();
    core::OverlayItem row;
    row.content =
        core::OpaqueOverlayItem{Value(Value::Object{{"kind", Value(std::string("future"))}})};
    target.items.emplace(count, row);
    target.cooldown_ids.clear();
    return std::nullopt;
  }),
         "seed the opaque panel rows");
  app.refresh();
}
const core::Panel &panel(const editor::EditorApp &app) {
  return app.session.document().profile().panels.front();
}
} // namespace

void profile_identity_and_browse() {
  Fixture fixture;
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "fixture.exe";
  const auto path = layerc::platform::profile_directory() / "identity.json";
  expect(layerc::platform::write_profile_file(path, core::serialize_profile_json(profile)).ok(),
         "seed the private profile store");
  editor::EditorApp app;
  app.build();
  using Access = editor::EditorAppTestAccess;
  auto *id = Access::profile_id(app);
  auto *browse = Access::browse_application(app);
  auto *status = Access::status(app);
  if (!expect(id && status && app.session.has_document(), "profile controls and document exist"))
    return;
  const auto accepted = [&]() -> const core::GameProfile & {
    return app.session.document().profile();
  };
  if constexpr (!editor::windows_editor_keys) {
    expect(id->readonly() && std::string_view(id->label()) == "Profile ID (read-only)" && !browse,
           "Linux keeps read-only Profile ID and no Browse button");
    id->value("local-only");
    app.field_changed(id);
    expect(accepted().id == profile.id && !app.session.can_undo(),
           "Linux's displayed ID cannot edit the profile");
    return;
  }
  expect(!id->readonly() && std::string_view(id->label()) == "Profile ID",
         "Windows shows an editable Profile ID");
  id->value("new");
  id->do_callback();
  id->value("new-id");
  id->do_callback();
  expect(accepted().id == "new-id" && app.session.can_undo(),
         "accepted ID typing edits the document");
  app.command(editor::EditorCommand::undo);
  expect(accepted().id == profile.id && id->value() == std::string_view(profile.id) &&
             !app.session.can_undo(),
         "one Undo restores the ID and field");
  app.command(editor::EditorCommand::redo);
  expect(accepted().id == "new-id" && id->value() == std::string_view("new-id"),
         "Redo restores the ID and field");
  id->value("");
  id->do_callback();
  expect(accepted().id == "new-id" &&
             std::string_view(status->value()).starts_with("Invalid input: $.id:"),
         "empty ID is refused with the ID validation status");
  id->value("new-id");
  id->do_callback();
  expect(app.save() && app.session.document().path() == path && !app.session.open_path(path) &&
             accepted().id == "new-id",
         "Save and reopen preserve the new ID using the same file");
  app.refresh();

  constexpr std::string_view tip = "Choose the game's .exe file";
  expect(browse && browse->tooltip() && browse->tooltip() == tip &&
             editor::a11y::description({browse, editor::a11y::TargetKind::widget}) == tip,
         "Browse tooltip and accessible description match Win32");
  auto *application_field = Access::application(app);
  auto *path_field = Access::exact_path(app);
  if (!expect(browse && application_field && path_field, "application controls exist")) return;
  std::optional<std::string> chosen;
  Access::set_application_chooser(app, [&] { return chosen; });
  browse->do_callback();
  expect(accepted().game == profile.game && !app.session.has_unsaved_changes(),
         "Cancel changes nothing");
  const auto application = path.parent_path() / "another.exe";
  chosen = layerc::platform::path_to_utf8(application);
  if (!expect(chosen.has_value(), "the private fixture path is representable as UTF-8")) return;
  browse->do_callback();
  expect(accepted().game == profile.game && !app.session.has_unsaved_changes(),
         "a nonexistent selection changes nothing");
  expect(std::ofstream(application).good(), "create a disposable application file");
  browse->do_callback();
  expect(accepted().game.executable_name == "another.exe" &&
             accepted().game.executable_path.empty() &&
             std::string_view(application_field->value()) == "another.exe" &&
             std::string_view(status->value()) == "Application set to another.exe.",
         "Browse without exact matching sets only the executable name and reports it");
  app.command(editor::EditorCommand::undo);
  expect(accepted().game == profile.game, "one Undo restores the original executable");
  if (!expect(!app.session.edit([](auto &value) {
        value.game.executable_name = "fixture.exe";
        value.game.executable_path = "C:\\Games\\fixture.exe";
      }),
              "seed a stored exact path"))
    return;
  app.refresh();
  expect(path_field->visible() && std::string_view(application_field->value()) == "fixture.exe" &&
             application_field->tooltip() &&
             std::string_view(application_field->tooltip()) ==
                 "Matches exactly C:\\Games\\fixture.exe",
         "a stored exact path shows beside the application's name");
  const auto before_browse = accepted().game;
  browse->do_callback();
  expect(accepted().game.executable_name == "another.exe" &&
             accepted().game.executable_path.empty() && !path_field->visible() &&
             std::string_view(application_field->value()) == "another.exe" &&
             application_field->tooltip() &&
             std::string_view(application_field->tooltip()) ==
                 "Matches any another.exe regardless of folder" &&
             std::string_view(status->value()) ==
                 "Application set to another.exe. The stored exact path was removed.",
         "Browse to another program removes the stored exact path and says so");
  app.command(editor::EditorCommand::undo);
  expect(accepted().game == before_browse, "one Undo restores both application fields");
  app.command(editor::EditorCommand::undo);
  app.command(editor::EditorCommand::new_profile);
  expect(app.session.is_draft() && accepted().game.executable_name.empty(),
         "a newly created draft has no application yet");
  browse->do_callback();
  expect(accepted().game.executable_name == "another.exe" &&
             accepted().game.executable_path.empty(),
         "Browse can supply the first application on a new draft");
  if (!expect(!app.session.edit([](auto &value) { value.game.global = true; }),
              "set global matching on the draft"))
    return;
  app.refresh();
  browse->do_callback();
  expect(!accepted().game.global, "Browse changes a global profile to application matching");
  if (!expect(!app.session.edit([&](auto &value) {
        value.game.global = true;
        value.game.executable_path = *chosen;
      }),
              "seed a global profile with an exact path"))
    return;
  app.refresh();
  browse->do_callback();
  expect(!accepted().game.global && accepted().game.executable_path == *chosen,
         "explicitly choosing the displayed path still replaces global matching");
  app.command(editor::EditorCommand::undo);
  expect(accepted().game.global && accepted().game.executable_path == *chosen,
         "Undo restores global matching even if the displayed path did not change");
}

// layer56 L56-02: the section heading, the list, the action captions and the
// wrapped disabled reason fit the sidebar's item group without overlapping,
// whichever reason shows. Measured on an unmapped window, as production applies
// desktop text: FLTK's size is capped at 14 px and larger text scales the
// screens (desktop_text_metrics).
void panel_items_fit_their_fields() {
  using Access = editor::EditorAppTestAccess;
  editor::install_editor_style();
  fl_open_display();
  const int base = FL_NORMAL_SIZE;
  const editor::DesktopTextMetrics passes[] = {
      editor::desktop_text_metrics(11), {base, 1.0F}, editor::desktop_text_metrics(20)};
  // The two longest reason lines the panel can show (a full panel has more
  // than one item, so "full" and "last item" never show together).
  const std::string reasons[] = {
      "A panel holds at most " + std::to_string(core::max_overlay_items_per_panel) +
          " items. This item kind is kept as it is and can't be edited here.",
      "This item kind is kept as it is and can't be edited here. A panel needs at least one item."};
  // Restores every screen's scale however the pass ends.
  struct Scales {
    std::vector<float> saved;
    void apply(const float ratio) const {
      for (std::size_t i = 0; i < saved.size(); ++i) {
        const auto screen = static_cast<int>(i);
        const float target = saved[i] * ratio;
        if (Fl::screen_scale(screen) != target) Fl::screen_scale(screen, target);
      }
    }
    [[nodiscard]] bool matches(const float ratio) const {
      for (std::size_t i = 0; i < saved.size(); ++i)
        if (Fl::screen_scale(static_cast<int>(i)) != saved[i] * ratio) return false;
      return true;
    }
    ~Scales() {
      apply(1.0F);
      expect(matches(1.0F), "the original scale is restored on every screen");
    }
  };
  constexpr std::array action_labels{"Add...",  "Edit...",   "Remove",
                                     "Move up", "Move down", "Automate..."};
  for (const auto &metrics : passes) {
    const std::string at = " at text size " + std::to_string(metrics.normal_size) + " and scale " +
                           std::to_string(metrics.scale);
    Scales scales;
    const int count = Fl::screen_count();
    for (int screen = 0; screen < count; ++screen) scales.saved.push_back(Fl::screen_scale(screen));
    scales.apply(metrics.scale);
    expect(count > 0 && scales.matches(metrics.scale),
           "the requested scale is applied on every screen" + at);

    Fixture fixture;
    editor::EditorApp app;
    FL_NORMAL_SIZE = metrics.normal_size;
    app.build();
    FL_NORMAL_SIZE = base;
    auto *list = Access::items(app);
    if (!expect(list && list->parent() && list->parent()->parent(),
                "the item list sits in its group" + at))
      return;
    Fl_Group &group = *list->parent();
    auto *profiles = Access::profiles(app);
    const auto *heading = group.child(0);
    int heading_width = 0, heading_height = 0;
    heading->measure_label(heading_width, heading_height);
    expect(heading->label() && std::string_view(heading->label()) == "Panel items" &&
               heading_width <= heading->w() && heading_height <= heading->h() &&
               heading->y() == group.y() &&
               list->y() == group.y() + editor::kit::metric(editor::kit::Metric::heading_pitch) &&
               profiles != nullptr && group.x() == profiles->x() && group.w() == profiles->w() &&
               group.y() >= profiles->y() + profiles->h() +
                                editor::kit::metric(editor::kit::Metric::section_gap),
           "the item list sits under its heading, in the sidebar under Profiles" + at);
    const auto spoken = [](const Fl_Button *button) {
      return button ? editor::accessibility::accessible_name(*button).value_or("") : std::string();
    };
    expect(spoken(Access::add_item(app)) == "Add item..." &&
               spoken(Access::edit_item(app)) == "Edit item..." &&
               spoken(Access::remove_item(app)) == "Remove item...",
           "the short action captions keep their full spoken names" + at);
    const auto inside = [](const Fl_Widget &outer, const Fl_Widget &inner) {
      return inner.x() >= outer.x() && inner.y() >= outer.y() &&
             inner.x() + inner.w() <= outer.x() + outer.w() &&
             inner.y() + inner.h() <= outer.y() + outer.h();
    };
    auto *content = Access::content(app);
    int laid_bottom = 0;
    if (content != nullptr)
      for (int index = 0; index < content->children(); ++index) {
        const Fl_Widget *child = content->child(index);
        laid_bottom =
            std::max(laid_bottom, child->y() + child->h() - (content->y() - content->yposition()));
      }
    const bool scrolls = content != nullptr && laid_bottom > content->h();
    const int group_rel_x =
        content != nullptr ? group.x() - (content->x() - content->xposition()) : group.x();
    const int group_rel_bottom = content != nullptr
                                     ? group.y() + group.h() - (content->y() - content->yposition())
                                     : group.y() + group.h();
    const bool inside_window = group.window() != nullptr && inside(*group.window(), group);
    const bool in_scroll_range = content != nullptr && group_rel_x >= content->x() &&
                                 group_rel_x + group.w() <= content->x() + content->w() &&
                                 group_rel_bottom <= laid_bottom;
    expect(scrolls ? in_scroll_range : inside_window,
           scrolls ? "the item group lies in the content scroll range (horizontally "
                     "inside the viewport) when the content scrolls" +
                         at
                   : "the item group stays in the window" + at);
    struct Box {
      int x, y, w, h;
    };
    const auto arranged = [&](const std::string &when) {
      std::vector<Box> boxes;
      bool contained = true;
      for (int index = 0; index < group.children(); ++index) {
        const Fl_Widget &child = *group.child(index);
        if (!child.visible()) continue;
        contained = contained && inside(group, child);
        boxes.push_back({child.x(), child.y(), child.w(), child.h()});
      }
      expect(contained, "every item control stays in its group" + when);
      bool apart = true;
      for (std::size_t first = 0; first < boxes.size(); ++first)
        for (std::size_t second = first + 1; second < boxes.size(); ++second) {
          const auto &a = boxes[first];
          const auto &b = boxes[second];
          const bool clear =
              a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
          apart = apart && clear;
          if (!clear)
            std::fprintf(stderr, "items overlap: %d,%d %dx%d vs %d,%d %dx%d\n", a.x, a.y, a.w, a.h,
                         b.x, b.y, b.w, b.h);
        }
      expect(apart, "the heading, list, actions and reason line never overlap" + when);
    };
    arranged(at);
    std::size_t actions = 0;
    bool captions_fit = true;
    for (const auto *label : action_labels) {
      if (const auto *button = field<Fl_Button>(group, label)) {
        ++actions;
        int width = 0, height = 0;
        button->measure_label(width, height);
        captions_fit = captions_fit && width + Fl::box_dw(button->box()) <= button->w() &&
                       height + Fl::box_dh(button->box()) <= button->h();
      }
    }
    expect(actions == action_labels.size(), "all five item actions exist" + at);
    expect(captions_fit, "every action caption fits inside its button" + at);
    Fl_Box *reason = Access::item_reason(app);
    if (!expect(reason != nullptr, "the disabled reason line exists" + at)) return;
    const std::string shown_reason = reason->label() ? reason->label() : "";
    for (const auto &line : reasons) {
      reason->copy_label(line.c_str());
      reason->show();
      app.relayout_main();
      arranged(" while a reason shows" + at);
      // Fl_Widget::draw_label insets a left-aligned inside label by 3 px a side.
      int width = reason->w() - Fl::box_dw(reason->box()), height = 0;
      if (width > 11) width -= 6;
      fl_font(reason->labelfont(), reason->labelsize());
      fl_measure(line.c_str(), width, height, 0);
      expect(height <= reason->h() - Fl::box_dh(reason->box()),
             "the longest disabled reasons fit their line, wrapped" + at);
    }
    reason->copy_label(shown_reason.c_str());
    if (shown_reason.empty()) reason->hide();
    app.relayout_main();
    // A long authored item shows the horizontal scrollbar, so a full row must
    // fit inside the browser's frame with it shown (Fl_Browser_::bbox).
    const Fl_Boxtype frame = list->box() ? list->box() : FL_DOWN_BOX;
    const int scrollbar = list->scrollbar_size() ? list->scrollbar_size() : Fl::scrollbar_size();
    fl_font(list->textfont(), list->textsize());
    expect(list->h() - Fl::box_dh(frame) - scrollbar >= fl_height(),
           "the list shows a full row above a horizontal scrollbar" + at);
  }
}

void disabled_action_reasons() {
  Fixture fixture;
  editor::EditorApp app;
  setup(app);
  using Access = editor::EditorAppTestAccess;
  const auto reason = [](Fl_Button &button, const std::string_view text) {
    return !button.active() && button.tooltip() && button.tooltip() == text &&
           editor::a11y::description({&button, editor::a11y::TargetKind::widget}) == text;
  };
  const auto shows = [](Fl_Box &line, const std::string_view text) {
    return line.visible() && line.label() && line.label() == text;
  };
  auto *cooldown_remove = Access::remove_cooldown(app);
  auto *cooldown_reason = Access::remove_cooldown_reason(app);
  if (!expect(cooldown_remove && cooldown_reason, "cooldown action and reason exist")) return;
  constexpr std::string_view cooldown = "A profile needs at least one cooldown.";
  expect(reason(*cooldown_remove, cooldown) && shows(*cooldown_reason, cooldown),
         "last cooldown has the visible, tooltip and accessible reason");
  app.command(editor::EditorCommand::add_cooldown);
  expect(cooldown_remove->active() && !cooldown_remove->tooltip() && !cooldown_reason->visible() &&
             editor::a11y::description({cooldown_remove, editor::a11y::TargetKind::widget}).empty(),
         "second cooldown clears every reason and enables Remove");
  constexpr std::string_view last = "A panel needs at least one item.";
  const std::string opaque = "This item kind is kept as it is and can't be edited here.";
  const std::string full =
      "A panel holds at most " + std::to_string(core::max_overlay_items_per_panel) + " items.";
  auto *line = Access::item_reason(app);
  auto *remove = Access::remove_item(app);
  auto *edit = Access::edit_item(app);
  auto *add = Access::add_item(app);
  if (!expect(line && remove && edit && add, "panel item actions and reason exist")) return;
  expect(reason(*remove, last) && shows(*line, last), "last panel item cannot be removed");
  const auto populate = [&](const std::size_t count) { populate_opaque_rows(app, count); };
  // Adding the cooldown selected its own panel; the rows go to the first one.
  Access::panels(app)->value(1);
  Access::panels(app)->do_callback();
  populate(1);
  expect(reason(*edit, opaque) && reason(*remove, last) &&
             shows(*line, opaque + " " + std::string(last)),
         "opaque last item shows Edit and Remove reasons side by side in one line");
  populate(core::max_overlay_items_per_panel);
  expect(reason(*add, full) && reason(*edit, opaque) && remove->active() &&
             shows(*line, full + " " + opaque),
         "full panel shows Add and Edit reasons in order and permits Remove");
  Access::window(app).hide();
}

void linux_editor_typed_item_controls() {
  Fixture fixture;
  editor::EditorApp app;
  setup(app);
  const auto original = core::serialize_profile_json(app.session.document().profile());
  expect(!panel(app).items && editor::EditorAppTestAccess::items(app)->size() == 1,
         "viewing legacy rows neither promotes nor allocates IDs");
  app.refresh();
  expect(core::serialize_profile_json(app.session.document().profile()) == original,
         "an unchanged item-list refresh is byte stable");

  add(app, 3, [](Fl_Group &dialog) {
    required<Fl_Input>(dialog, "Counter maximum (optional)").value("8");
    choose(dialog, "Counter display", 1);
    auto &custom = required<Fl_Check_Button>(dialog, "Custom label");
    custom.value(1);
    custom.do_callback();
    required<Fl_Input>(dialog, "Item label").value("Charges / Δ & pips");
  });
  expect(panel(app).items && panel(app).items->size() == 2 &&
             std::holds_alternative<core::CounterItem>(panel(app).items->back().content),
         "adding a counter promotes the legacy row exactly once");
  const auto legacy_id = panel(app).items->front().id;
  const auto counter_id = panel(app).items->back().id;
  expect(legacy_id != core::legacy_item_id(0) && !counter_id.empty(),
         "persisted typed rows use stable explicit IDs");
  const auto counter = std::get<core::CounterItem>(panel(app).items->back().content);
  expect(counter.variable == "count" && counter.max == 8 &&
             counter.display == core::CounterDisplay::pips &&
             panel(app).items->back().label == "Charges / Δ & pips",
         "counter source, maximum, display and authored label reach the document");
  add(app, 4,
      [](Fl_Group &dialog) { required<Fl_Input>(dialog, "Flash Hz (0 = off)").value("2"); });
  add(app, 2);
  add(app, 1);
  expect(
      panel(app).items->size() == 5 &&
          std::get<core::IndicatorItem>((*panel(app).items)[2].content).flash_hz == 2.0 &&
          std::holds_alternative<core::CooldownActiveTimerItem>((*panel(app).items)[3].content) &&
          std::get<core::AutomationTimerItem>((*panel(app).items)[4].content).timer_id == "cast",
      "indicator and both timer sources are editable from the real controls");

  editor::EditorAppTestAccess::items(app)->value(2);
  editor::EditorAppTestAccess::items(app)->do_callback();
  editor::EditorAppTestAccess::item_up(app)->do_callback();
  expect(panel(app).items->front().id == counter_id && (*panel(app).items)[1].id == legacy_id,
         "moving a row preserves all item identities");
  app.command(editor::EditorCommand::undo);
  expect(panel(app).items->front().id == legacy_id && (*panel(app).items)[1].id == counter_id,
         "one Undo restores the row order");
  app.command(editor::EditorCommand::redo);
  expect(panel(app).items->front().id == counter_id, "one Redo reapplies row order");

  const auto before = *panel(app).items;
  editor::EditorAppTestAccess::items(app)->value(1);
  editor::EditorAppTestAccess::items(app)->do_callback();
  {
    ModalReply cancel({[](Fl_Group &dialog) {
      required<Fl_Input>(dialog, "Counter maximum (optional)").value("7");
      click(dialog, "Cancel");
    }});
    editor::EditorAppTestAccess::edit_item(app)->do_callback();
    expect(cancel.delivered() && *panel(app).items == before,
           "Cancel preserves accepted data and IDs");
  }
  bool refused = false;
  {
    ModalReply invalid(
        {[](Fl_Group &dialog) {
           choose(dialog, "Item type", 4);
           required<Fl_Input>(dialog, "Flash Hz (0 = off)").value("5");
           click(dialog, "Add item");
         },
         [&](Fl_Group &dialog) {
           refused =
               field<Fl_Box>(dialog, "Flash Hz must be 0 (off), or between 0.5 and 3.") != nullptr;
           click(dialog, "Cancel");
         }});
    editor::EditorAppTestAccess::add_item(app)->do_callback();
    expect(invalid.delivered() && refused && *panel(app).items == before,
           "out-of-range flash leaves the modal open and changes no document data");
  }
  {
    (void)app.session.edit_items([&](auto &profile, auto &) -> std::optional<std::string> {
      std::get<core::IndicatorItem>((*profile.panels[0].items)[2].content).flash_hz = 3.5;
      return std::nullopt;
    });
    app.refresh();
    editor::EditorAppTestAccess::items(app)->value(3);
    editor::EditorAppTestAccess::items(app)->do_callback();
    bool warned = false;
    ModalReply high_flash({[&](Fl_Group &dialog) {
      warned = field<Fl_Box>(dialog, "Flashes at 3 Hz; faster flashing is capped.") != nullptr;
      click(dialog, "Save item");
    }});
    editor::EditorAppTestAccess::edit_item(app)->do_callback();
    expect(high_flash.delivered() && warned &&
               std::get<core::IndicatorItem>((*panel(app).items)[2].content).flash_hz == 3.5,
           "loaded indicator above 3 Hz shows the cap warning and stays in the profile");
    (void)app.session.edit_items([&](auto &profile, auto &) -> std::optional<std::string> {
      std::get<core::IndicatorItem>((*profile.panels[0].items)[2].content).flash_hz = 2.0;
      return std::nullopt;
    });
    app.refresh();
  }

  const auto automation_before = app.session.document().automation();
  add(app, 6, [](Fl_Group &dialog) {
    required<Fl_Input>(dialog, "Preset seconds").value("1.25");
    auto &inherit = required<Fl_Check_Button>(dialog, "Use panel fill");
    expect(inherit.value(), "new items follow the panel by default");
    inherit.value(0);
    inherit.do_callback();
  });
  expect(panel(app).items->size() == before.size() + 1 &&
             panel(app).items->back().color == panel(app).bar.fill_color &&
             app.session.document().automation()->automations.size() ==
                 automation_before->automations.size() + 1,
         "timer preset adds its item and automation in the same edit");
  app.command(editor::EditorCommand::undo);
  expect(*panel(app).items == before && app.session.document().automation() == automation_before,
         "one Undo atomically removes the preset item and its complete automation");
  app.command(editor::EditorCommand::redo);
  expect(panel(app).items->size() == before.size() + 1, "one Redo atomically restores the preset");

  {
    const auto last = editor::EditorAppTestAccess::items(app)->size();
    editor::EditorAppTestAccess::items(app)->value(last);
    editor::EditorAppTestAccess::items(app)->do_callback();
    ModalReply reply({[](Fl_Group &dialog) {
      auto &inherit = required<Fl_Check_Button>(dialog, "Use panel fill");
      expect(!inherit.value(), "a deliberately equal RGB remains pinned on reopen");
      inherit.value(1);
      inherit.do_callback();
      click(dialog, "Save item");
    }});
    editor::EditorAppTestAccess::edit_item(app)->do_callback();
    expect(reply.delivered() && !panel(app).items->back().color,
           "Use panel fill removes the override");
    const auto changed = panel(app).bar.fill_color ^ 0xFFFFFFU;
    expect(!app.session.edit_items([&](auto &profile, auto &) -> std::optional<std::string> {
      profile.panels.front().bar.fill_color = changed;
      return std::nullopt;
    }),
           "change the panel fill");
    const auto preview = editor::EditorAppTestAccess::preview_panel(app, panel(app));
    expect(!preview.presentation.items.empty() &&
               preview.presentation.items.back().color == changed,
           "an inherited timer follows the new fill");
    app.command(editor::EditorCommand::undo);
    app.command(editor::EditorCommand::undo);
  }

  const auto profile_before_remove = app.session.document().profile();
  const auto generation_before_remove = app.session.edit_generation();
  editor::EditorAppTestAccess::items(app)->value(1);
  editor::EditorAppTestAccess::items(app)->do_callback();
  {
    ModalReply cancel({[](Fl_Group &dialog) { click(dialog, "Cancel"); }});
    editor::EditorAppTestAccess::remove_item(app)->do_callback();
    expect(cancel.delivered() && panel(app).items->size() == before.size() + 1 &&
               app.session.document().profile() == profile_before_remove &&
               app.session.edit_generation() == generation_before_remove && app.session.can_undo(),
           "cancelling the removal confirmation mutates nothing and adds no history");
  }
  {
    ModalReply confirm({[](Fl_Group &dialog) { click(dialog, "Remove"); }});
    editor::EditorAppTestAccess::remove_item(app)->do_callback();
    expect(confirm.delivered(), "the real removal confirmation accepted");
  }
  expect(panel(app).items->size() == before.size(), "Remove item removes exactly one row");
  app.command(editor::EditorCommand::undo);
  expect(app.session.document().profile() == profile_before_remove,
         "Undo restores removed content and its stable ID");
  // Indicator sources: Boolean, integer and number variables. A new indicator
  // still defaults to the first Boolean source, not the first numeric one.
  // The dialog prefixes each choice with its ordinal ("[1] count").
  const auto source_label = [](Fl_Choice &choice, const int index) {
    const char *text = choice.text(index);
    const std::string label = text == nullptr ? std::string{} : std::string(text);
    const auto bracket = label.find("] ");
    return bracket == std::string::npos ? label : label.substr(bracket + 2);
  };
  const auto find_source = [&](Fl_Choice &choice, const std::string &id) {
    for (int index = 0; index < choice.size(); ++index)
      if (id == source_label(choice, index)) return index;
    return -1;
  };
  {
    const auto items_before = *panel(app).items;
    std::vector<std::string> sources;
    std::string default_source;
    ModalReply inspect({[&](Fl_Group &dialog) {
      choose(dialog, "Item type", 4);
      auto &source = required<Fl_Choice>(dialog, "Source");
      for (int index = 0; index < source.size(); ++index)
        sources.push_back(source_label(source, index));
      if (source.value() >= 0) default_source = source_label(source, source.value());
      click(dialog, "Cancel");
    }});
    editor::EditorAppTestAccess::add_item(app)->do_callback();
    expect(inspect.delivered() && *panel(app).items == items_before,
           "inspecting indicator sources cancels without changing the document");
    expect(std::ranges::find(sources, std::string("count")) != sources.end() &&
               std::ranges::find(sources, std::string("ratio")) != sources.end() &&
               std::ranges::find(sources, std::string("flag")) != sources.end() &&
               std::ranges::find(sources, std::string("title")) == sources.end(),
           "indicator sources include Boolean, integer and number variables, not strings");
    expect(default_source == "flag", "a new indicator still defaults to the first Boolean source");
  }
  const auto base_size = panel(app).items->size();
  const auto add_indicator = [&](const std::string &variable) {
    ModalReply reply({[&](Fl_Group &dialog) {
      choose(dialog, "Item type", 4);
      auto &source = required<Fl_Choice>(dialog, "Source");
      const int index = find_source(source, variable);
      expect(index >= 0, "the indicator source is offered by the real dialog");
      source.value(index);
      source.do_callback();
      click(dialog, "Add item");
    }});
    editor::EditorAppTestAccess::add_item(app)->do_callback();
    expect(reply.delivered(), "the real Add item dialog applied the indicator source");
  };
  add_indicator("count");
  add_indicator("ratio");
  if (!expect(panel(app).items->size() == base_size + 2,
              "two indicator items are appended by the real dialog"))
    return;
  const auto count_item = (*panel(app).items)[base_size];
  const auto ratio_item = (*panel(app).items)[base_size + 1];
  expect(std::holds_alternative<core::IndicatorItem>(count_item.content) &&
             std::get<core::IndicatorItem>(count_item.content).variable == "count" &&
             std::holds_alternative<core::IndicatorItem>(ratio_item.content) &&
             std::get<core::IndicatorItem>(ratio_item.content).variable == "ratio",
         "integer and number variables are accepted indicator sources");
  const auto indicator_preview = editor::EditorAppTestAccess::preview_panel(app, panel(app));
  expect(indicator_preview.presentation.items.size() == base_size + 2 &&
             indicator_preview.presentation.items[base_size].active &&
             indicator_preview.presentation.items[base_size + 1].active,
         "count and ratio indicator previews are active from their defaults");
  // Fl_Hold_Browser values are 1-based: row n is the n-1 item.
  editor::EditorAppTestAccess::items(app)->value(static_cast<int>(base_size) + 2);
  editor::EditorAppTestAccess::items(app)->do_callback();
  std::string retained;
  {
    ModalReply cancel({[&](Fl_Group &dialog) {
      auto &source = required<Fl_Choice>(dialog, "Source");
      if (source.value() >= 0) retained = source_label(source, source.value());
      const int index = find_source(source, "count");
      expect(index >= 0, "an existing indicator can switch to another numeric source");
      source.value(index);
      source.do_callback();
      click(dialog, "Cancel");
    }});
    editor::EditorAppTestAccess::edit_item(app)->do_callback();
    expect(cancel.delivered(), "the real Edit item dialog responded to Cancel");
  }
  expect(retained == "ratio", "editing an indicator preserves its selected source: " + retained);
  expect((*panel(app).items)[base_size + 1] == ratio_item,
         "Cancel discards an indicator source change");
  editor::EditorAppTestAccess::window(app).hide();
}

void linux_editor_item_preview_and_active_duration() {
  Fixture fixture;
  editor::EditorApp app;
  setup(app);
  editor::EditorAppTestAccess::show_page(app, editor::EditorAppTestAccess::cooldown_tab(app));
  auto *duration = editor::EditorAppTestAccess::active_duration(app);
  duration->value("1.25");
  app.field_changed(duration);
  expect(app.session.document().profile().cooldowns.front().active_duration ==
             core::Milliseconds(1250),
         "active duration edits milliseconds without automation");
  duration->value("-1");
  app.field_changed(duration);
  expect(app.session.document().profile().cooldowns.front().active_duration ==
             core::Milliseconds(1250),
         "invalid duration leaves accepted timing unchanged");
  app.command(editor::EditorCommand::undo); // explicitly discards the invalid field buffer
  editor::EditorAppTestAccess::show_page(app, editor::EditorAppTestAccess::panel_tab(app));
  add(app, 3, [](Fl_Group &dialog) {
    required<Fl_Input>(dialog, "Counter maximum (optional)").value("8");
    choose(dialog, "Counter display", 1);
  });
  add(app, 4,
      [](Fl_Group &dialog) { required<Fl_Input>(dialog, "Flash Hz (0 = off)").value("2"); });
  add(app, 1);
  const auto ready = editor::EditorAppTestAccess::preview_panel(app, panel(app));
  expect(ready.presentation.items.size() == 4 && ready.presentation.items[1].filled_pips == 5 &&
             ready.presentation.items[2].active && !ready.presentation.items[3].active,
         "local preview uses typed core defaults, including pips and the active indicator");

  app.command(editor::EditorCommand::automation);
  auto &automation_page = *editor::EditorAppTestAccess::automation(app)->group();
  choose(automation_page, "Automation view", 1);
  click(automation_page, "Step");
  const auto simulated = editor::EditorAppTestAccess::preview_panel(app, panel(app));
  expect(simulated.presentation.items.size() == 4 && simulated.presentation.items[3].active &&
             simulated.presentation.items[3].remaining_time == core::Milliseconds(5000),
         "the actual Linux simulator supplies the live timer presentation to preview");
  editor::EditorAppTestAccess::window(app).hide();
}

void linux_editor_panel_item_menu_commands() {
  Fixture fixture;
  const auto bar_index = [](editor::EditorApp &app, const char *path) {
    auto *menus = editor::EditorAppTestAccess::menus(app);
    return menus ? menus->bar().find_index(path) : -1;
  };
  const auto bar_enabled = [](editor::EditorApp &app, const char *path) {
    auto *menus = editor::EditorAppTestAccess::menus(app);
    if (!menus) return false;
    auto &bar = menus->bar();
    const int index = bar.find_index(path);
    return index >= 0 && (bar.mode(index) & FL_MENU_INACTIVE) == 0;
  };
  constexpr const char *add_path = "&Edit/Add &item...";
  constexpr const char *edit_path = "&Edit/&Edit item...";
  constexpr const char *up_path = "&Edit/Move u&p";
  constexpr const char *down_path = "&Edit/Move &down";
  constexpr const char *remove_path = "&Edit/Remo&ve item...";
  {
    editor::EditorApp bare;
    bare.build();
    editor::EditorAppTestAccess::window(bare).show();
    bare.session.close_document();
    bare.refresh();
    expect(!bare.session.has_document(), "the bare app has no document");
    expect(bar_index(bare, add_path) >= 0 && bar_index(bare, edit_path) >= 0 &&
               bar_index(bare, up_path) >= 0 && bar_index(bare, down_path) >= 0 &&
               bar_index(bare, remove_path) >= 0,
           "every panel item menu path exists in the bar");
    expect(!bar_enabled(bare, add_path) && !bar_enabled(bare, edit_path) &&
               !bar_enabled(bare, up_path) && !bar_enabled(bare, down_path) &&
               !bar_enabled(bare, remove_path),
           "no document leaves every panel item menu command inactive in the bar");
    editor::EditorAppTestAccess::window(bare).hide();
  }
  editor::EditorApp app;
  setup(app);
  const auto select_row = [&](const int row) {
    editor::EditorAppTestAccess::items(app)->value(row);
    editor::EditorAppTestAccess::items(app)->do_callback();
  };
  select_row(1);
  expect(bar_index(app, add_path) >= 0 && bar_index(app, edit_path) >= 0 &&
             bar_index(app, up_path) >= 0 && bar_index(app, down_path) >= 0 &&
             bar_index(app, remove_path) >= 0,
         "every panel item menu path exists in the document bar");
  expect(bar_enabled(app, add_path) && bar_enabled(app, edit_path) &&
             !bar_enabled(app, remove_path) && !bar_enabled(app, up_path) &&
             !bar_enabled(app, down_path),
         "the single item enables Add and Edit only in the actual bar");
  add(app, 1);
  add(app, 2);
  if (!expect(panel(app).items && panel(app).items->size() == 3,
              "setup produced three panel items before indexing"))
    return;
  select_row(1);
  expect(bar_enabled(app, add_path) && bar_enabled(app, edit_path) &&
             bar_enabled(app, remove_path) && !bar_enabled(app, up_path) &&
             bar_enabled(app, down_path),
         "selection-only change updates the bar: first row cannot move up");
  select_row(3);
  expect(bar_enabled(app, up_path) && !bar_enabled(app, down_path) && bar_enabled(app, remove_path),
         "last row cannot move down in the actual bar");
  const auto ids_before = (*panel(app).items)[0].id;
  const auto last_before = panel(app).items->back().id;
  editor::run_command(app, editor::EditorCommand::move_item_up);
  if (!expect(panel(app).items && panel(app).items->size() == 3,
              "the menu move kept three panel items before indexing"))
    return;
  expect(panel(app).items->back().id != last_before && (*panel(app).items)[1].id == last_before,
         "menu Move up dispatches through the item handler");
  const auto moved_back = panel(app).items->back().id;
  app.command(editor::EditorCommand::undo);
  if (!expect(panel(app).items && panel(app).items->size() == 3,
              "undo kept three panel items before indexing"))
    return;
  expect((*panel(app).items)[0].id == ids_before && panel(app).items->back().id == last_before,
         "Undo restores the order after a menu move");
  app.command(editor::EditorCommand::redo);
  if (!expect(panel(app).items && panel(app).items->size() == 3,
              "redo kept three panel items before indexing"))
    return;
  expect(panel(app).items->back().id == moved_back, "Redo reapplies the menu move");
  app.command(editor::EditorCommand::undo);
  if (!expect(panel(app).items && panel(app).items->size() == 3,
              "second undo kept three panel items before indexing"))
    return;
  expect((*panel(app).items)[0].id == ids_before && panel(app).items->back().id == last_before,
         "Undo again restores the original order");
  {
    const auto before = *panel(app).items;
    const auto generation = app.session.edit_generation();
    ModalReply cancel({[](Fl_Group &dialog) { click(dialog, "Cancel"); }});
    editor::run_command(app, editor::EditorCommand::add_item);
    expect(cancel.delivered() && *panel(app).items == before &&
               app.session.edit_generation() == generation,
           "menu Add item opens the real dialog and Cancel mutates nothing");
  }
  {
    const auto before_items = *panel(app).items;
    select_row(2);
    ModalReply retarget({[&](Fl_Group &dialog) {
      select_row(1);
      click(dialog, "Remove");
    }});
    editor::run_command(app, editor::EditorCommand::remove_item);
    expect(retarget.delivered() && *panel(app).items == before_items,
           "retargeting the selection inside the prompt removes nothing");
  }
  populate_opaque_rows(app, 2);
  select_row(1);
  expect(bar_enabled(app, add_path) && !bar_enabled(app, edit_path) &&
             bar_enabled(app, remove_path) && !bar_enabled(app, up_path) &&
             bar_enabled(app, down_path),
         "opaque row disables Edit in the actual bar but keeps Remove");
  populate_opaque_rows(app, core::max_overlay_items_per_panel);
  select_row(1);
  expect(!bar_enabled(app, add_path) && !bar_enabled(app, edit_path) &&
             bar_enabled(app, remove_path),
         "full panel disables Add in the actual bar");
  populate_opaque_rows(app, 1);
  select_row(1);
  expect(!bar_enabled(app, edit_path) && !bar_enabled(app, remove_path),
         "single opaque row disables Edit and Remove in the actual bar");
  editor::EditorAppTestAccess::window(app).hide();
}

// The disabled command says so in both menus, as its button does. The context
// menu keeps the Delete hint in the place the reason would take.
void removing_the_last_item_says_why(editor::EditorApp &app,
                                     editor::kit::ListBrowser *const browser) {
  namespace a11y = editor::a11y;
  constexpr std::string_view reason = "A panel needs at least one item.";
  if (!expect(browser && browser->size() == 1 && browser->value() == 1,
              "a new profile has one panel item"))
    return;
  const auto described = [&](Fl_Menu_ &menu, const int index) {
    return index >= 0 && !menu.menu()[index].active() &&
           a11y::description({&menu, a11y::TargetKind::menu_item, index}) == reason;
  };
  auto &bar = editor::EditorAppTestAccess::menus(app)->bar();
  expect(described(bar, bar.find_index("&Edit/Remo&ve item...")),
         "Edit says why the last item stays");
  struct Probe {
    std::function<void(Fl_Menu_ &)> inspect;
    bool ran{};
  } probe{[&](Fl_Menu_ &menu) {
    const int remove = menu.size() - 2; // before the end marker
    expect(described(menu, remove) && menu.menu()[remove].shortcut() == FL_Delete,
           "the row's Remove... says why and keeps its Delete hint");
  }};
  const auto look = +[](void *data) {
    auto &self = *static_cast<Probe *>(data);
    auto *owner = editor::popup_owner();
    auto *popup = Fl::grab();
    if (!owner || !popup) return;
    self.ran = true;
    self.inspect(*owner);
    const int key = std::exchange(Fl::e_keysym, FL_Escape);
    popup->handle(FL_KEYBOARD);
    Fl::e_keysym = key;
  };
  browser->take_focus();
  Fl::add_timeout(0.0, look, &probe);
  const int key = std::exchange(Fl::e_keysym, FL_Menu);
  browser->handle(FL_KEYDOWN);
  Fl::e_keysym = key;
  Fl::remove_timeout(look, &probe);
  expect(probe.ran, "the item's context menu opened");
}

// The panel items list opens the shared item commands in a real popup:
// right-click targets the clicked row, Shift+F10/Menu the focused row,
// blank space stays targetless, and a selection changed inside the open
// menu rejects its dispatch instead of acting on the new row.
void panel_item_context_menu_contracts() {
  Fixture fixture;
  editor::EditorApp app;
  setup(app);
  auto *browser = dynamic_cast<editor::kit::ListBrowser *>(editor::EditorAppTestAccess::items(app));
  removing_the_last_item_says_why(app, browser);
  add(app, 1);
  add(app, 2);
  if (!expect(panel(app).items && panel(app).items->size() == 3,
              "context fixture produced three panel items before opening menus"))
    return;
  const auto third_bounds = browser ? browser->row_bounds(3) : std::nullopt;
  if (!expect(browser && third_bounds, "the item list exposes its third row")) return;
  auto &window = editor::EditorAppTestAccess::window(app);
  struct Probe {
    Fl_Window &document;
    std::function<void(Fl_Menu_ &, Fl_Window &)> inspect{};
    bool ran{};
    static void run(void *context) {
      auto &probe = *static_cast<Probe *>(context);
      auto *owner = editor::popup_owner();
      auto *popup = Fl::grab();
      probe.ran = owner && popup;
      if (!probe.ran) {
        probe.document.hide();
        return;
      }
      probe.inspect(*owner, *popup);
      if (Fl::grab() == popup) {
        const int key = Fl::e_keysym;
        Fl::e_keysym = FL_Escape;
        popup->handle(FL_KEYBOARD);
        Fl::e_keysym = key;
      }
    }
    void track(const std::function<void()> &open) {
      ran = false;
      Fl::add_timeout(0.0, run, this);
      open();
      Fl::remove_timeout(run, this);
    }
  };
  const auto pick = [](Fl_Menu_ &owner, int index) {
    expect(editor::popup_item_bounds(owner, index) && editor::popup_pick(owner, index),
           "the tracked popup accepts the requested command before dispatch");
  };
  const auto rows_of = [](Fl_Menu_ &owner) {
    std::vector<std::pair<std::string, bool>> rows;
    // Each context is flat. The final entry is FLTK's null terminator.
    for (int i = 0; i + 1 < owner.size(); ++i)
      rows.emplace_back(owner.menu()[i].label() ? owner.menu()[i].label() : "",
                        owner.menu()[i].active());
    return rows;
  };
  const auto push_at = [&](const int x, const int y) {
    const int old_x = Fl::e_x, old_y = Fl::e_y, old_key = Fl::e_keysym;
    Fl::e_x = x;
    Fl::e_y = y;
    Fl::e_keysym = FL_Button + FL_RIGHT_MOUSE;
    browser->handle(FL_PUSH);
    Fl::e_x = old_x;
    Fl::e_y = old_y;
    Fl::e_keysym = old_key;
  };
  const auto keyboard = [&](const int key, const int state) {
    const int old_key = Fl::e_keysym, old_state = Fl::e_state;
    Fl::e_keysym = key;
    Fl::e_state = state;
    browser->handle(FL_KEYDOWN);
    Fl::e_keysym = old_key;
    Fl::e_state = old_state;
  };
  const auto select_row = [&](const int row) {
    browser->value(row);
    browser->do_callback();
  };
  Probe probe{window};
  const auto third_id = panel(app).items->back().id;
  select_row(1);
  browser->take_focus();
  {
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) {
      const auto rows = rows_of(owner);
      expect(rows.size() == 6 && rows[0] == std::pair<std::string, bool>{"&Add...", true} &&
                 rows[1] == std::pair<std::string, bool>{"&Edit...", true} &&
                 rows[2] == std::pair<std::string, bool>{"Au&tomate...", true} &&
                 rows[3] == std::pair<std::string, bool>{"Move u&p", true} &&
                 rows[4] == std::pair<std::string, bool>{"Move &down", false} &&
                 rows[5] == std::pair<std::string, bool>{"Remo&ve...", true},
             "right-click on the third row offers the six item commands for that row");
      expect(rows.size() == 6 && owner.menu()[0].shortcut() == 0 &&
                 owner.menu()[1].shortcut() == FL_F + 2 && owner.menu()[5].shortcut() == FL_Delete,
             "the item menu shows the keys the item list takes");
      pick(owner, 3);
    };
    probe.track([&] { push_at(browser->x() + 10, third_bounds->y + 2); });
    expect(probe.ran && panel(app).items->at(1).id == third_id,
           "context Move up moved the clicked row");
  }
  app.command(editor::EditorCommand::undo);
  expect(panel(app).items->back().id == third_id, "Undo restores the clicked row order");
  select_row(2);
  browser->take_focus();
  {
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) {
      const auto rows = rows_of(owner);
      expect(rows.size() == 6 && rows[3].second && rows[4].second,
             "Shift+F10 targets the focused middle row");
    };
    probe.track([&] { keyboard(FL_F + 10, FL_SHIFT); });
    expect(probe.ran && Fl::focus() == browser,
           "Shift+F10 opens the focused row menu and restores focus after Escape");
  }
  {
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) {
      expect(rows_of(owner).size() == 6, "Menu key opens the focused row menu");
    };
    probe.track([&] { keyboard(FL_Menu, 0); });
    expect(probe.ran && Fl::focus() == browser, "Menu key restores focus after Escape");
  }
  {
    select_row(1);
    auto *height = editor::EditorAppTestAccess::bar_height(app);
    const std::string height_before = height->value();
    height->value("0");
    height->do_callback();
    browser->take_focus();
    probe.inspect = [](Fl_Menu_ &, Fl_Window &) {
      expect(false, "a refused selection must not open the context menu");
    };
    probe.track([&] { keyboard(FL_F + 10, FL_SHIFT); });
    expect(!probe.ran && browser->value() == 1,
           "invalid pending fields refuse the same-row context menu");
    height->value(height_before.c_str());
    height->do_callback();
  }
  select_row(1);
  browser->take_focus();
  {
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) {
      const auto rows = rows_of(owner);
      expect(rows.size() == 6 && rows[0].second && !rows[1].second && !rows[2].second &&
                 !rows[3].second && !rows[4].second && !rows[5].second,
             "blank list space offers Add only");
    };
    probe.track([&] { push_at(browser->x() + 10, browser->y() + browser->h() - 2); });
    expect(probe.ran && browser->value() == 1,
           "blank right-click opens a targetless menu without retargeting");
  }
  {
    const auto before = *panel(app).items;
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) {
      select_row(1);
      pick(owner, 3);
    };
    probe.track([&] { push_at(browser->x() + 10, third_bounds->y + 2); });
    expect(probe.ran && *panel(app).items == before,
           "changing the selection inside the menu rejects its Move");
  }
  {
    const auto before = *panel(app).items;
    const auto generation = app.session.edit_generation();
    ModalReply reply({[](Fl_Group &dialog) { click(dialog, "Cancel"); }});
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) { pick(owner, 0); };
    probe.track([&] { push_at(browser->x() + 10, browser->y() + browser->h() - 2); });
    expect(probe.ran && reply.delivered() && *panel(app).items == before &&
               app.session.edit_generation() == generation,
           "unchanged selection lets blank Add open its dialog; Cancel leaves items untouched");
  }
  {
    const auto before = *panel(app).items;
    const auto generation = app.session.edit_generation();
    ModalReply guard({[](Fl_Group &dialog) { click(dialog, "Cancel"); }});
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) {
      select_row(2);
      pick(owner, 0);
    };
    probe.track([&] { push_at(browser->x() + 10, browser->y() + browser->h() - 2); });
    expect(probe.ran && !guard.delivered() && *panel(app).items == before &&
               app.session.edit_generation() == generation,
           "changing the selection inside a blank menu rejects its Add");
  }
  {
    const auto before = *panel(app).items;
    const auto generation = app.session.edit_generation();
    probe.inspect = [&](Fl_Menu_ &owner, Fl_Window &) {
      expect(!app.session.edit([](auto &profile) { profile.name += " changed"; }),
             "edit the document without changing the targeted row");
      pick(owner, 3);
    };
    probe.track([&] { push_at(browser->x() + 10, third_bounds->y + 2); });
    expect(probe.ran && app.session.edit_generation() != generation && browser->value() == 3 &&
               *panel(app).items == before,
           "a document change alone invalidates the open menu");
  }
  editor::EditorAppTestAccess::window(app).hide();
}
