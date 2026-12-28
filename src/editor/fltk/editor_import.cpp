#include "import_review.hpp"

#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "editor_app.hpp"
#include "editor_file_chooser.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "export_selection_window.hpp"
#include "layerc/platform/text.hpp"
#include "literal_text.hpp"
#include "kit/check_box.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"

#include <FL/Fl.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>
#include <variant>

namespace layerc::editor {
namespace {

using bundle::ImportAction;
using kit::metric;
using kit::Metric;
constexpr auto wrapped = FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP | FL_ALIGN_CLIP;
constexpr auto choices_hint =
    "Choose profiles to include. Copy keeps the existing profile; Replace overwrites it.";
constexpr auto review_hint = "Review the destinations before importing.";
constexpr auto reviewed_hint =
    "Destinations reviewed. Check the filenames below, then choose Import.";
constexpr auto empty_hint = "Select at least one profile to review.";
constexpr int preferred_width = 440;

Fl_Box &review_line(const char *text = nullptr) {
  auto &line = *new kit::WrappedText(0, 0, 0, 0, text);
  line.align(wrapped);
  return line;
}

class ImportRows final : public Fl_Group, public kit::DialogContent {
public:
  ImportRows(const ImportPlan &plan, Fl_Callback *changed, void *data)
      : Fl_Group(0, 0, 0, 0), changed_(changed), data_(data) {
    const int control = metric(Metric::control_height);
    intro_ = &review_line(choices_hint);
    bulk_ = new kit::ButtonRow;
    const auto bulk_action = [&](const char *label, Fl_Callback *callback) {
      auto &button = *new Fl_Button(0, 0, 0, control, label);
      button.callback(callback, this);
      bulk_->leading(button);
    };
    bulk_action("Select &all",
                [](Fl_Widget *, void *self) { static_cast<ImportRows *>(self)->select(true); });
    bulk_action("Select &none",
                [](Fl_Widget *, void *self) { static_cast<ImportRows *>(self)->select(false); });
    bulk_->end();
    mark_ = new EditorStatusMark(0, 0, 0, 0);
    mark_->hide();
    status_ = &review_line(review_hint);
    rows_.reserve(plan.rows.size());
    for (const auto &candidate : plan.rows) {
      auto &row = rows_.emplace_back();
      row.name = review_text(candidate.name);
      row.include = new kit::CheckBox(0, 0, 0, control);
      row.include->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_WRAP);
      literal_label(*row.include, row.name);
      row.include->value(1);
      row.include->callback(changed, data);
      if (candidate.collides) {
        row.action = new EditorChoice(0, 0, 0, metric(Metric::combo_height));
        row.action_label = new kit::RowLabel("Action", *row.action);
        insert(*row.action_label, row.action);
        row.action->add("Copy");
        row.action->add("Replace");
        row.action->value(0);
        row.action->callback(changed, data);
        accessibility::set_accessible_name(*row.action, "Action for " + row.name);
        accessibility::set_accessible_description(*row.action, "Existing profile collision.");
      }
      if (!candidate.notice.empty()) {
        row.notice_text = review_text(candidate.notice);
        row.notice_mark = new EditorStatusMark(0, 0, 0, 0);
        row.notice_mark->kind(StatusKind::warning);
        row.notice = &review_line();
        literal_label(*row.notice, row.notice_text);
      }
      row.destination = &review_line();
      row.destination->hide();
      describe(row, row.action ? "Existing profile collision." : "");
    }
    end();
  }

  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override {
    int width = std::max(bulk_->width(), action_inset() + action_width());
    // FLTK wraps between words but not inside them. A long filename may
    // scroll horizontally rather than hiding any of the reviewed path.
    fl_font(FL_HELVETICA, kit::body());
    for (const auto &row : rows_) {
      width = std::max(width, check_inset() + longest_word(row.name) + kit::check_ring_margin());
      width = std::max(width, check_inset() + longest_word(row.display));
    }
    return width;
  }
  [[nodiscard]] int height_for(int width) const override { return place(0, 0, width, false); }
  [[nodiscard]] bool grows_vertically() const override { return true; }
  void resize(int x, int y, int w, int h) override {
    Fl_Widget::resize(x, y, w, h);
    (void)place(x, y, w, true);
  }

  [[nodiscard]] bool has_selection() const {
    return std::ranges::any_of(rows_, [](const Row &row) { return row.include->value() != 0; });
  }
  void read_choices(ImportPlan &plan) const {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      const auto &row = rows_[i];
      plan.rows[i].action = !row.include->value()                    ? ImportAction::skip
                            : row.action && row.action->value() == 1 ? ImportAction::replace
                                                                     : ImportAction::copy;
    }
  }
  void reset_preview() {
    for (auto &row : rows_) {
      row.filename.clear();
      row.display.clear();
      literal_label(*row.destination, {});
      row.destination->hide();
      describe(row, row.action ? "Existing profile collision." : "");
      if (!row.action) continue;
      if (row.include->value())
        row.action->activate();
      else
        row.action->deactivate();
    }
    message(has_selection() ? review_hint : empty_hint, false);
  }
  void show_preview(const ImportPlan &plan) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      const auto &choice = plan.rows[i];
      if (choice.action == ImportAction::skip) continue;
      auto &row = rows_[i];
      row.filename = review_text(choice.filename);
      row.display =
          row.filename + (choice.action == ImportAction::replace ? " — replace" : " — copy");
      literal_label(*row.destination, row.display);
      row.destination->show();
      describe(row, row.display);
    }
    message(reviewed_hint, false);
  }
  void message(const std::string &text, bool failed) {
    status_text_ = text;
    literal_label(*status_, text);
    if (failed) {
      mark_->kind(StatusKind::failure);
      mark_->show();
    } else {
      mark_->hide();
    }
  }
  [[nodiscard]] Fl_Box &status() const { return *status_; }
  [[nodiscard]] const std::string &status_text() const { return status_text_; }
  void focus_first() {
    if (!rows_.empty()) rows_.front().include->take_focus();
  }

private:
  struct Row {
    std::string name, filename, display;
    kit::CheckBox *include{};
    EditorChoice *action{};
    Fl_Box *action_label{}, *destination{};
    // What to know before importing the profile; null when there is nothing.
    std::string notice_text;
    EditorStatusMark *notice_mark{};
    Fl_Box *notice{};
  };

  // A screen reader hears the notice with the check box that accepts it.
  static void describe(const Row &row, const std::string &state) {
    accessibility::set_accessible_description(*row.include, state.empty() || row.notice_text.empty()
                                                                ? state + row.notice_text
                                                                : state + " " + row.notice_text);
  }

  static int longest_word(std::string_view remaining) {
    int width = 0;
    while (!remaining.empty()) {
      const auto space = remaining.find(' ');
      const auto word = remaining.substr(0, space);
      width = std::max(
          width, static_cast<int>(std::ceil(fl_width(word.data(), static_cast<int>(word.size())))));
      if (space == std::string_view::npos) break;
      remaining.remove_prefix(space + 1);
    }
    return width;
  }

  static int check_inset() { return kit::check_label_offset(); }
  static int action_inset() {
    return check_inset() + kit::text_width("Action") + metric(Metric::gap_dialog);
  }
  static int action_width() { return kit::button_width("Replace") + metric(Metric::chevron_zone); }

  int place(int x, int y, int w, bool layout) const {
    const int gap = metric(Metric::gap_dialog), control = metric(Metric::control_height);
    int top = y;
    const auto size = [&](Fl_Widget &widget, int left, int width, int height) {
      if (!layout) return;
      widget.labelsize(kit::body());
      widget.resize(x + left, top, width, height);
    };
    const int intro_height = kit::wrapped_height(choices_hint, w);
    size(*intro_, 0, w, intro_height);
    top += intro_height + gap;
    size(*bulk_, 0, w, control);
    top += control + gap;
    const int status_left = mark_->visible() ? metric(Metric::status_glyph) + gap : 0;
    const int status_height = std::max(mark_->visible() ? metric(Metric::status_glyph) : 0,
                                       kit::wrapped_height(status_text_.c_str(), w - status_left));
    if (mark_->visible()) size(*mark_, 0, metric(Metric::status_glyph), status_height);
    size(*status_, status_left, w - status_left, status_height);
    top += status_height;
    for (const auto &row : rows_) {
      top += gap;
      const int label_width = w - check_inset() - kit::check_ring_margin();
      const int check_height =
          std::max(control, kit::wrapped_height(row.name.c_str(), label_width));
      size(*row.include, 0, w, check_height);
      top += check_height;
      if (row.action) {
        const int height = metric(Metric::combo_height);
        if (layout) row.action->textsize(kit::body());
        size(*row.action_label, check_inset(), action_inset() - check_inset() - gap, height);
        size(*row.action, action_inset(), action_width(), height);
        top += height;
      }
      if (row.notice) {
        const int glyph = metric(Metric::status_glyph);
        const int left = check_inset() + glyph + gap;
        const int height = std::max(glyph, kit::wrapped_height(row.notice_text.c_str(), w - left));
        size(*row.notice_mark, check_inset(), glyph, glyph);
        size(*row.notice, left, w - left, height);
        top += height;
      }
      if (row.destination->visible()) {
        const int width = w - check_inset();
        const int height = kit::wrapped_height(row.display.c_str(), width);
        top += gap;
        size(*row.destination, check_inset(), width, height);
        top += height;
      }
    }
    return top - y;
  }
  void select(bool included) {
    for (const auto &row : rows_) row.include->value(included);
    changed_(this, data_);
  }

  Fl_Box *intro_{}, *status_{};
  EditorStatusMark *mark_{};
  kit::ButtonRow *bulk_{};
  std::vector<Row> rows_;
  std::string status_text_{review_hint};
  Fl_Callback *changed_{};
  void *data_{};
};

class ImportReview final : public kit::DialogWindow {
public:
  ImportReview(Fl_Window &owner, EditorSession &session, ImportPlan &plan,
               EditorAccessibility *a11y)
      : DialogWindow(1, 1, "Import profiles — LayerE"), session_(session), plan_(plan),
        a11y_(a11y) {
    rows_ = new ImportRows(
        plan, [](Fl_Widget *, void *self) { static_cast<ImportReview *>(self)->invalidate(); },
        this);
    auto &buttons = *new kit::ButtonRow;
    const int control = metric(Metric::control_height);
    review_ = new Fl_Button(0, 0, 0, control, "&Review");
    import_ = new Fl_Button(0, 0, 0, control, "&Import");
    auto &cancel = *new Fl_Button(0, 0, 0, control, "&Cancel");
    buttons.leading(*review_);
    buttons.action(*import_);
    buttons.action(cancel);
    buttons.end();
    end();
    review_->callback([](Fl_Widget *, void *self) { static_cast<ImportReview *>(self)->review(); },
                      this);
    import_->callback(
        [](Fl_Widget *, void *self) {
          auto &dialog = *static_cast<ImportReview *>(self);
          if (dialog.reviewed_) {
            dialog.accepted = true;
            dialog.hide();
          }
        },
        this);
    cancel.callback([](Fl_Widget *button, void *) { button->window()->hide(); });
    callback([](Fl_Widget *window, void *) { window->hide(); });
    primary_button(*import_);
    dialog_actions(*import_, cancel);
    set_modal();
    screen_num(owner.screen_num());
    position(owner.x(), owner.y());
    frame_.emplace(*this, *rows_, buttons, preferred_width, 0, kit::DialogSizing::resizable);
    invalidate();
    position(owner.x() + (owner.w() - w()) / 2, owner.y() + (owner.h() - h()) / 2);
    frame_->place();
    apply_editor_window_appearance(*this);
  }

  void run() {
    show();
    frame_->refit();
    rows_->focus_first();
    while (shown()) Fl::wait();
  }

  bool accepted{};

private:
  void invalidate() {
    reviewed_ = false;
    import_->deactivate();
    rows_->reset_preview();
    if (rows_->has_selection())
      review_->activate();
    else
      review_->deactivate();
    update_action_descriptions();
    frame_->refit();
    redraw();
  }

  void update_action_descriptions() {
    accessibility::set_accessible_description(*review_, rows_->status_text());
    accessibility::set_accessible_description(*import_, rows_->status_text());
  }

  void review() {
    if (!rows_->has_selection()) return;
    rows_->reset_preview();
    rows_->read_choices(plan_);
    const auto error = session_.review_import(plan_);
    reviewed_ = !error;
    if (error) {
      import_->deactivate();
      rows_->message(
          *error + ". No files changed. Change the selection or action and review again.", true);
    } else {
      rows_->show_preview(plan_);
      import_->activate();
    }
    update_action_descriptions();
    frame_->refit();
    static_cast<EditorScroll *>(rows_->parent())->reveal(rows_->status());
    redraw();
    if (a11y_) a11y_->announce(&rows_->status(), rows_->status_text());
  }

  EditorSession &session_;
  ImportPlan &plan_;
  EditorAccessibility *a11y_;
  ImportRows *rows_{};
  Fl_Button *review_{}, *import_{};
  std::optional<kit::DialogFrame> frame_;
  bool reviewed_{};
};

} // namespace

bool review_profile_import(Fl_Window &owner, EditorSession &session, ImportPlan &plan,
                           EditorAccessibility *accessibility) {
  Fl_Widget_Tracker focus(Fl::focus());
  bool accepted;
  {
    ImportReview dialog(owner, session, plan, accessibility);
    dialog.run();
    accepted = dialog.accepted;
  }
  if (auto *widget = focus.widget(); widget && owner.contains(widget)) (void)widget->take_focus();
  return accepted;
}

void EditorApp::import_profiles() {
  const auto source = choose_editor_file({*this,
                                          EditorFileRequest::Mode::open,
                                          "Import JSON or LayerC profile pack",
                                          "Import",
                                          "LayerC profiles",
                                          {"json", "layercprofile"},
                                          EditorFileRequest::DirectoryMemory::profiles});
  if (!source) return;
  auto result = session.plan_import(*source);
  auto *plan = std::get_if<ImportPlan>(&result);
  if (!plan) {
    report(StatusKind::failure, std::get<std::string>(result));
    return;
  }
  if (!review_profile_import(window, session, *plan, accessibility.get())) {
    report(StatusKind::information, "Import canceled. No files changed.");
    return;
  }
  // The reviewed transaction itself rejects replacement of an unsaved open
  // document; do not discard it implicitly or commit a silently rebound plan.
  const auto outcome = session.import_pack(*plan, unsaved_fields());
  if (outcome.ok) {
    if (!session.has_document() && !session.profiles().profiles.empty()) {
      if (const auto error = session.open(0)) {
        report(StatusKind::warning, *error);
        refresh();
        return;
      }
    }
    // An import into other files must not reset the open field buffers.
    if (pending_fields())
      fill_lists();
    else
      refresh();
  }
  report(outcome.kind, outcome.text);
  query_status();
}
void EditorApp::export_profile(const bool pack) {
  if (!may_leave(true)) return;
  const auto selected = session.current_row();
  if (!selected) {
    report(StatusKind::failure, "Select a saved profile before exporting.");
    return;
  }
  std::vector<std::size_t> rows{*selected};
  if (pack) {
    std::optional<std::vector<std::size_t>> chosen;
    {
      Fl_Widget_Tracker focus(Fl::focus());
      {
        ExportSelectionDialog dialog(session.profiles().profiles, *selected, &window,
                                     accessibility.get());
        dialog.run();
        chosen = std::move(dialog.selection);
      }
      if (auto *widget = focus.widget(); widget && window.contains(widget))
        (void)widget->take_focus();
    }
    if (!chosen) {
      report(StatusKind::information, "Export canceled. No files changed.");
      return;
    }
    rows = std::move(*chosen);
  }
  const auto stored_name =
      platform::path_to_utf8(session.profiles().profiles[*selected].path.filename());
  const auto destination = pack ? choose_editor_file({*this,
                                                      EditorFileRequest::Mode::save,
                                                      "Export complete profile pack",
                                                      "Export",
                                                      "LayerC profile pack",
                                                      {"layercprofile"},
                                                      EditorFileRequest::DirectoryMemory::profiles,
                                                      "LayerC profiles.layercprofile"})
                                : choose_editor_file({*this,
                                                      EditorFileRequest::Mode::save,
                                                      "Export base JSON only",
                                                      "Export",
                                                      "JSON",
                                                      {"json"},
                                                      EditorFileRequest::DirectoryMemory::profiles,
                                                      stored_name.value_or(std::string{})});
  if (!destination) return;
  const auto outcome =
      pack ? session.export_pack(*destination, rows) : session.export_json(*destination, *selected);
  report(outcome.kind, outcome.text);
}
} // namespace layerc::editor
