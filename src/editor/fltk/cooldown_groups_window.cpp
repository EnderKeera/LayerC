#include "diagnostic_text.hpp"
#include "cooldown_groups_window.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"

#include "appearance_window.hpp"
#include "accessible_widgets.hpp"
#include "editor_accessibility.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "empty_state_list.hpp"
#include "literal_text.hpp"
#include "kit/check_box.hpp"
#include "kit/layout.hpp"
#include "kit/list_browser.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <string_view>
#include <utility>

namespace layerc::editor {
namespace {

using kit::metric;
using kit::Metric;
constexpr auto wrapped = FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP | FL_ALIGN_CLIP;
constexpr auto shared_hint =
    "Shared pools own timing and charges. Propagation groups use each member's settings.";
constexpr EditorEmptyState no_groups{"No groups", "Press Add group to create one."};
constexpr int preferred_width = 640;
constexpr std::size_t visible_member_rows = 4;

} // namespace

struct CooldownGroupsDialog::GroupsContent final : Fl_Group, kit::DialogContent {
  explicit GroupsContent(const std::vector<core::CooldownDefinition> &cooldowns)
      : Fl_Group(0, 0, 0, 0) {
    const int control = metric(Metric::control_height), combo = metric(Metric::combo_height);
    groups_ = new EmptyStateList<kit::ListBrowser>(0, 0, 0, 0, "Groups");
    groups_->align(FL_ALIGN_TOP_LEFT);
    groups_->format_char(0);
    add_ = new Fl_Button(0, 0, 0, control, "&Add group");
    remove_ = new Fl_Button(0, 0, 0, control, "&Remove group");
    form_ = new kit::Form;
    const auto field = [&] {
      auto *input = new EditorField<Fl_Input>(0, 0, 0, control);
      return input;
    };
    const auto choice = [&] { return new EditorChoice(0, 0, 0, combo); };
    id_ = field();
    form_->field_row("Group ID", *id_);
    name_ = field();
    form_->field_row("Group name", *name_);
    mode_ = choice();
    mode_->add("Trigger propagation|Shared pool");
    form_->field_row("Group mode", *mode_);
    form_->hint(*mode_, shared_hint);
    duration_ = field();
    form_->field_row("Group seconds", *duration_);
    charges_ = field();
    form_->field_row("Group charges", *charges_);
    recovery_ = choice();
    recovery_->add("Single|Sequential|Parallel");
    form_->field_row("Group recovery", *recovery_);
    retrigger_ = choice();
    retrigger_->add("Ignore|Restart");
    form_->field_row("Group retrigger", *retrigger_);
    form_->end();
    members_scroll_ = new EditorScroll(0, 0, 0, 0, "Group members");
    members_scroll_->align(FL_ALIGN_TOP_LEFT);
    members_group_ = new Fl_Group(0, 0, 0, 0);
    labels_.reserve(cooldowns.size());
    checks_.reserve(cooldowns.size());
    for (const auto &cooldown : cooldowns) {
      auto &text = labels_.emplace_back(review_text(cooldown.name + " (" + cooldown.id + ")"));
      auto *check = new kit::CheckBox(0, 0, 0, control);
      check->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_WRAP);
      literal_label(*check, text);
      checks_.push_back(check);
    }
    members_group_->end();
    members_scroll_->end();
    mark_ = new EditorStatusMark(0, 0, 0, 0);
    mark_->hide();
    status_ = new kit::WrappedText(0, 0, 0, 0);
    status_->align(wrapped);
    end();
  }

  [[nodiscard]] Fl_Group &group() override { return *this; }
  void finish() override { form_->finish(); }
  [[nodiscard]] int minimum_width() const override {
    const int right =
        std::max(form_->label_column() + metric(Metric::field_cap), members_minimum());
    int width = left_width() + metric(Metric::section_gap) + right;
    if (refused())
      width = std::max(width, metric(Metric::status_glyph) + metric(Metric::gap_dialog) +
                                  longest_word(status_text_));
    return width;
  }
  [[nodiscard]] int height_for(int width) const override { return place(0, 0, width, 0, false); }
  [[nodiscard]] bool grows_vertically() const override { return true; }
  void resize(int x, int y, int w, int h) override {
    Fl_Widget::resize(x, y, w, h);
    (void)place(x, y, w, h, true);
  }

  [[nodiscard]] bool refused() const { return mark_->visible(); }
  [[nodiscard]] Fl_Box &status() const { return *status_; }
  [[nodiscard]] const std::string &status_text() const { return status_text_; }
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
  void reveal_member(Fl_Widget &widget) { members_scroll_->reveal(widget); }

  EmptyStateList<kit::ListBrowser> *groups_{};
  Fl_Button *add_{}, *remove_{};
  kit::Form *form_{};
  EditorField<Fl_Input> *id_{}, *name_{}, *duration_{}, *charges_{};
  EditorChoice *mode_{}, *recovery_{}, *retrigger_{};
  std::vector<kit::CheckBox *> checks_;

private:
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
  static int row_gap() { return metric(Metric::row_pitch) - metric(Metric::control_height); }

  [[nodiscard]] int left_width() const {
    return kit::button_width("&Add group") + metric(Metric::gap_dialog) +
           kit::button_width("&Remove group");
  }
  [[nodiscard]] int members_minimum() const {
    fl_font(FL_HELVETICA, kit::body());
    int width = 1;
    for (const auto &label : labels_)
      width = std::max(width, check_inset() + longest_word(label) + kit::check_ring_margin());
    return width;
  }
  [[nodiscard]] int members_inner_width(int right_width) const {
    return std::max(right_width, members_minimum());
  }
  [[nodiscard]] int member_height(std::size_t i, int inner_width) const {
    const int label_width = inner_width - check_inset() - kit::check_ring_margin();
    return std::max(metric(Metric::control_height),
                    kit::wrapped_height(labels_[i].c_str(), std::max(1, label_width)));
  }
  [[nodiscard]] int members_height(int inner_width, std::size_t count) const {
    int height = 0;
    for (std::size_t i{}; i < count; ++i) {
      if (i) height += row_gap();
      height += member_height(i, inner_width);
    }
    return height;
  }

  int place(int x, int y, int w, int h, bool layout) const {
    const int gap = metric(Metric::gap_dialog), control = metric(Metric::control_height);
    const int section = metric(Metric::section_gap);
    const int left_w = left_width();
    const int right_x = x + left_w + section;
    const int right_w = std::max(1, w - left_w - section);
    const int inner_w = members_inner_width(right_w);
    const int form_h = form_->height_for(right_w);
    int members_view = labels_.empty()
                           ? 0
                           : members_height(inner_w, std::min(visible_member_rows, labels_.size()));
    fl_font(FL_HELVETICA, kit::body());
    const int caption = kit::caption_height();
    int right_h = form_h + gap + caption + members_view;
    int browser_h = std::max(4 * metric(Metric::list_row), right_h - caption - gap - control);
    int left_h = browser_h + caption + gap + control;
    const int status_left = metric(Metric::status_glyph) + gap;
    const int status_h = refused()
                             ? std::max(metric(Metric::status_glyph),
                                        kit::wrapped_height(status_text_.c_str(), w - status_left))
                             : 0;
    int body_h = std::max(left_h, right_h);
    if (layout) {
      // The extra body height goes to the groups list and the members
      // scroll, the two columns that can use it.
      const int extra = std::max(0, h - (body_h + (status_h ? gap + status_h : 0)));
      browser_h += extra;
      left_h += extra;
      members_view += extra;
      right_h += extra;
      body_h = std::max(left_h, right_h);
    }
    if (layout) {
      groups_->labelsize(kit::body());
      kit::caption_above(*groups_);
      kit::caption_above(*members_scroll_);
      groups_->resize(x, y + caption, left_w, browser_h);
      add_->labelsize(kit::body());
      remove_->labelsize(kit::body());
      add_->resize(x, y + browser_h + caption + gap, kit::button_width("&Add group"), control);
      remove_->resize(x + kit::button_width("&Add group") + gap, y + browser_h + caption + gap,
                      kit::button_width("&Remove group"), control);
      form_->resize(right_x, y, right_w, form_h);
      if (!labels_.empty()) {
        const int members_y = y + form_h + gap + caption;
        const int prior_x = members_scroll_->xposition(), prior_y = members_scroll_->yposition();
        // Children keep base coordinates at scroll (0, 0); restore after.
        members_scroll_->scroll_to(0, 0);
        members_scroll_->resize(right_x, members_y, right_w, members_view);
        const int all_h = members_height(inner_w, labels_.size());
        members_group_->resize(right_x, members_y, inner_w, all_h);
        int offset = 0;
        for (std::size_t i{}; i < checks_.size(); ++i) {
          const int height = member_height(i, inner_w);
          checks_[i]->labelsize(kit::body());
          checks_[i]->resize(right_x, members_y + offset, inner_w, height);
          offset += height + row_gap();
        }
        members_scroll_->scroll_to(std::clamp(prior_x, 0, std::max(0, inner_w - right_w)),
                                   std::clamp(prior_y, 0, std::max(0, all_h - members_view)));
      } else {
        members_scroll_->resize(right_x, y + form_h + gap + caption, right_w, 0);
      }
      if (status_h) {
        mark_->resize(x, y + body_h + gap, metric(Metric::status_glyph), status_h);
        status_->labelsize(kit::body());
        status_->resize(x + status_left, y + body_h + gap, w - status_left, status_h);
      }
    }
    return body_h + (status_h ? gap + status_h : 0);
  }

  EditorScroll *members_scroll_{};
  Fl_Group *members_group_{};
  EditorStatusMark *mark_{};
  Fl_Box *status_{};
  std::vector<std::string> labels_;
  std::string status_text_{};
};

CooldownGroupsDialog::CooldownGroupsDialog(EditorSession &session, Fl_Window *owner,
                                           EditorAccessibility *a11y)
    : DialogWindow(1, 1, "Cooldown groups — LayerE"), session_(session),
      source_(session.document().profile()), staged_(source_.cooldown_groups), a11y_(a11y) {
  content_ = new GroupsContent(source_.cooldowns);
  groups = content_->groups_;
  id = content_->id_;
  name = content_->name_;
  duration = content_->duration_;
  charges = content_->charges_;
  mode = content_->mode_;
  recovery = content_->recovery_;
  retrigger = content_->retrigger_;
  for (auto *check : content_->checks_) {
    members.push_back(check);
    check->callback(
        [](Fl_Widget *, void *self) { static_cast<CooldownGroupsDialog *>(self)->clear_error(); },
        this);
  }
  groups->callback(
      [](Fl_Widget *, void *self) { static_cast<CooldownGroupsDialog *>(self)->select(); }, this);
  content_->add_->callback(
      [](Fl_Widget *, void *self) { static_cast<CooldownGroupsDialog *>(self)->add(); }, this);
  content_->remove_->callback(
      [](Fl_Widget *, void *self) { static_cast<CooldownGroupsDialog *>(self)->remove(); }, this);
  mode->callback(
      [](Fl_Widget *, void *self) {
        auto &dialog = *static_cast<CooldownGroupsDialog *>(self);
        dialog.clear_error();
        const bool shared = dialog.mode->value() == 1;
        for (Fl_Widget *field : std::array<Fl_Widget *, 4>{dialog.duration, dialog.charges,
                                                           dialog.recovery, dialog.retrigger}) {
          if (shared)
            field->activate();
          else
            field->deactivate();
        }
      },
      this);
  auto &buttons = *new kit::ButtonRow;
  const int control = metric(Metric::control_height);
  auto *save = new Fl_Button(0, 0, 0, control, "&Save groups");
  auto &cancel = *new Fl_Button(0, 0, 0, control, "&Cancel");
  buttons.action(*save);
  buttons.action(cancel);
  buttons.end();
  end();
  save->callback(
      [](Fl_Widget *, void *self) { static_cast<CooldownGroupsDialog *>(self)->apply(); }, this);
  cancel.callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
  callback([](Fl_Widget *window, void *) { window->hide(); });
  primary_button(*save);
  dialog_actions(*save, cancel);
  set_modal();
  if (owner) {
    screen_num(owner->screen_num());
    position(owner->x(), owner->y());
  }
  frame_.emplace(*this, *content_, buttons, preferred_width, 0, kit::DialogSizing::resizable);
  if (owner) position(owner->x() + (owner->w() - w()) / 2, owner->y() + (owner->h() - h()) / 2);
  frame_->place();
  apply_editor_window_appearance(*this);
  if (!staged_.empty()) selected_ = 0;
  fill_list();
  load();
}

void CooldownGroupsDialog::run() {
  show();
  frame_->refit();
  groups->take_focus();
  while (shown()) Fl::wait();
}

void CooldownGroupsDialog::show_error(const std::string &text, Fl_Widget *field) {
  content_->message(text, true);
  frame_->refit();
  if (field && field->active_r()) {
    field->take_focus();
    content_->reveal_member(*field);
    if (auto *scroll = dynamic_cast<EditorScroll *>(content_->group().parent()))
      scroll->reveal(*field);
  } else if (auto *scroll = dynamic_cast<EditorScroll *>(content_->group().parent())) {
    scroll->reveal(content_->status());
  }
  redraw();
  if (a11y_) a11y_->announce(&content_->status(), content_->status_text());
}

void CooldownGroupsDialog::clear_error() {
  if (!content_->refused()) return;
  content_->message({}, false);
  frame_->refit();
  redraw();
}

Fl_Widget *CooldownGroupsDialog::field_for_error(const core::ProfileError &error) {
  constexpr std::string_view prefix = "$.cooldownGroups[";
  if (!error.path.starts_with(prefix)) return nullptr;
  const auto close = error.path.find(']', prefix.size());
  if (close == std::string::npos || close + 1 >= error.path.size() || error.path[close + 1] != '.')
    return nullptr;
  int index{-1};
  const char *first = error.path.data() + prefix.size(), *last = error.path.data() + close;
  if (const auto [end, ec] = std::from_chars(first, last, index);
      first == last || ec != std::errc{} || end != last || index < 0 || index != selected_)
    return nullptr;
  const auto start = close + 2;
  const auto end = error.path.find_first_of(".[", start);
  const auto key =
      error.path.substr(start, end == std::string::npos ? std::string::npos : end - start);
  if (key == "id") return id;
  if (key == "name") return name;
  if (key == "durationMs") return duration;
  if (key == "maxCharges") return charges;
  if (key == "mode") return mode;
  if (key == "recovery") return recovery;
  if (key == "retrigger") return retrigger;
  if (key == "cooldowns") return members.empty() ? nullptr : members.front();
  return nullptr;
}

void CooldownGroupsDialog::fill_list() {
  groups->clear();
  for (const auto &group : staged_) {
    const auto text = review_text(group.name + " (" + group.id + ")");
    groups->add(text.c_str());
  }
  groups->value(selected_ + 1);
  content_->groups_->set_empty_state(staged_.empty() ? &no_groups : nullptr);
}
void CooldownGroupsDialog::load() {
  const bool selected = selected_ >= 0 && static_cast<std::size_t>(selected_) < staged_.size();
  for (Fl_Widget *field :
       std::array<Fl_Widget *, 7>{id, name, mode, duration, charges, recovery, retrigger}) {
    if (selected)
      field->activate();
    else
      field->deactivate();
  }
  auto &remove_group = *content_->remove_;
  if (selected)
    remove_group.activate();
  else {
    // Removing the last group disables the button that has the focus.
    if (Fl::focus() == &remove_group) content_->add_->take_focus();
    remove_group.deactivate();
  }
  accessibility::describe_with_tooltip(remove_group, selected ? "" : "Add a group first.");
  for (auto *member : members) {
    member->value(0);
    if (selected)
      member->activate();
    else
      member->deactivate();
  }
  if (!selected) {
    id->value("");
    name->value("");
    duration->value("");
    charges->value("");
    return;
  }
  const auto &group = staged_[static_cast<std::size_t>(selected_)];
  id->value(group.id.c_str());
  name->value(group.name.c_str());
  mode->value(group.mode == core::CooldownGroupMode::shared_pool ? 1 : 0);
  duration->value(
      format_seconds(group.duration.count() > 0 ? group.duration : core::Milliseconds(5000))
          .c_str());
  charges->value(std::to_string(group.max_charges).c_str());
  recovery->value(static_cast<int>(group.recovery));
  retrigger->value(static_cast<int>(group.retrigger));
  for (std::size_t i{}; i < members.size(); ++i)
    members[i]->value(std::ranges::find(group.cooldown_ids, source_.cooldowns[i].id) !=
                      group.cooldown_ids.end());
  mode->do_callback();
}
bool CooldownGroupsDialog::read_fields() {
  if (selected_ < 0) return true;
  auto candidate = staged_[static_cast<std::size_t>(selected_)];
  candidate.id = id->value();
  candidate.name = name->value();
  candidate.mode = mode->value() == 1 ? core::CooldownGroupMode::shared_pool
                                      : core::CooldownGroupMode::trigger_propagation;
  candidate.cooldown_ids.clear();
  for (std::size_t i{}; i < members.size(); ++i)
    if (members[i]->value()) candidate.cooldown_ids.push_back(source_.cooldowns[i].id);
  if (candidate.mode == core::CooldownGroupMode::shared_pool) {
    const auto seconds = parse_duration_seconds(duration->value());
    const auto count =
        parse_count(charges->value(), core::min_cooldown_charges, core::max_cooldown_charges);
    if (!seconds || !count) {
      show_error("Group seconds and charges must be complete values within the profile limits.",
                 seconds ? charges : duration);
      return false;
    }
    candidate.duration = *seconds;
    candidate.max_charges = *count;
    candidate.recovery = static_cast<core::RecoveryMode>(recovery->value());
    candidate.retrigger = static_cast<core::RetriggerPolicy>(retrigger->value());
  }
  auto profile = source_;
  profile.cooldown_groups = staged_;
  profile.cooldown_groups[static_cast<std::size_t>(selected_)] = candidate;
  if (const auto error = core::validate_profile(profile)) {
    show_error(cooldown_group_error_text(*error, profile.cooldown_groups), field_for_error(*error));
    return false;
  }
  staged_[static_cast<std::size_t>(selected_)] = std::move(candidate);
  clear_error();
  return true;
}
void CooldownGroupsDialog::select() {
  const int next = groups->value() - 1;
  if (!read_fields()) {
    groups->value(selected_ + 1);
    return;
  }
  selected_ = next;
  fill_list();
  load();
}
void CooldownGroupsDialog::add() {
  if (!read_fields()) return;
  if (source_.cooldowns.empty() || staged_.size() >= core::max_cooldown_groups) {
    show_error("A group needs a cooldown; the profile permits at most 64 groups.");
    return;
  }
  std::size_t suffix{1};
  std::string fresh;
  do {
    fresh = "group-" + std::to_string(suffix++);
  } while (std::ranges::find(staged_, fresh, &core::CooldownGroup::id) != staged_.end());
  staged_.push_back({.id = fresh,
                     .name = "New group",
                     .cooldown_ids = {source_.cooldowns.front().id},
                     .duration = core::Milliseconds(5000)});
  selected_ = static_cast<int>(staged_.size()) - 1;
  fill_list();
  load();
}
void CooldownGroupsDialog::remove() {
  if (selected_ < 0) return;
  staged_.erase(staged_.begin() + selected_);
  selected_ = staged_.empty() ? -1 : std::min(selected_, static_cast<int>(staged_.size()) - 1);
  clear_error();
  fill_list();
  load();
}
void CooldownGroupsDialog::apply() {
  if (!read_fields()) return;
  if (!session_.has_document() || session_.document().profile().id != source_.id ||
      session_.document().profile().cooldowns != source_.cooldowns ||
      session_.document().profile().cooldown_groups != source_.cooldown_groups) {
    show_error("The profile changed while this dialog was open. Cancel and reopen it.");
    return;
  }
  session_.end_text_edit();
  auto candidate = session_.document().profile();
  candidate.cooldown_groups = staged_;
  if (const auto error = core::validate_profile(candidate)) {
    show_error(cooldown_group_error_text(*error, candidate.cooldown_groups),
               field_for_error(*error));
    return;
  }
  if (const auto error = session_.edit([&](auto &profile) { profile.cooldown_groups = staged_; })) {
    show_error(*error);
    return;
  }
  applied = true;
  hide();
}
} // namespace layerc::editor
