#include "diagnostic_text.hpp"
#include "tasks_window.hpp"
#include "appearance_window.hpp"
#include "daemon_link.hpp"
#include "accessible_widgets.hpp"
#include "editor_accessibility.hpp"
#include "editor_pages.hpp"
#include "editor_scroll.hpp"
#include "platform/services.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "kit/list_browser.hpp"
#include "literal_text.hpp"

#include <FL/Fl.H>
#include <FL/platform.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <string_view>
#include <utility>

namespace layerc::editor {
namespace {

using kit::metric;
using kit::Metric;
constexpr auto wrapped = FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP | FL_ALIGN_CLIP;
constexpr auto match_folder_label = "Match its &folder";
constexpr auto attach_label = "&Attach for this session", detach_label = "&Detach";
constexpr auto attach_hint =
    "Runs this profile only on the selected window until it closes, LayerD "
    "exits or you detach. The profile is not changed.";
constexpr std::size_t minimum_rows = 4, maximum_rows = 10;

int longest_word(std::string_view remaining) {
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

int text_start() { return metric(Metric::accent_rail) + metric(Metric::list_text_inset); }

// The measured head of each column: the row painter starts text after the
// rail and inset, so a column must hold that plus its longest cell.
int column_width(const std::vector<std::string> &cells, const std::size_t index) {
  fl_font(FL_HELVETICA, kit::body());
  int width = 0;
  for (const auto &cell : cells) {
    std::size_t at = 0;
    for (std::size_t column = 0; column < index; ++column) {
      at = cell.find('\t', at);
      if (at == std::string::npos) break;
      ++at;
    }
    if (at == std::string::npos) continue;
    const auto end = cell.find('\t', at);
    const auto part = cell.substr(at, end == std::string::npos ? std::string::npos : end - at);
    width = std::max(
        width, static_cast<int>(std::ceil(fl_width(part.data(), static_cast<int>(part.size())))));
  }
  return width == 0 ? 0 : text_start() + width + metric(Metric::gap_dialog);
}

} // namespace

PickOutcome decide_pick(const std::optional<TaskCandidate> &task, const std::uint32_t own_pid,
                        const TaskRequest request, const bool global, const bool matches) noexcept {
  if (!task || task->pid == own_pid) return PickOutcome::ineligible;
  if (request == TaskRequest::none) return PickOutcome::use;
  if (!global && !matches) return PickOutcome::mismatch;
  return request == TaskRequest::calibrate ? PickOutcome::calibrate : PickOutcome::position;
}

class TasksWindow::Browser final : public kit::ListBrowser {
public:
  explicit Browser(TasksWindow &owner)
      : kit::ListBrowser(0, 0, 0, 0, "Detected tasks"), owner_(owner) {}

  [[nodiscard]] std::string row_key(int row) const override {
    if (row < 1 || static_cast<std::size_t>(row) > owner_.tasks_.size()) return {};
    const auto &task = owner_.tasks_[static_cast<std::size_t>(row - 1)];
    return std::to_string(task.window) + ':' + std::to_string(task.pid.value_or(0));
  }

  int handle(const int event) override {
    if (event == FL_KEYDOWN && (Fl::event_key() == FL_Enter || Fl::event_key() == FL_KP_Enter)) {
      owner_.activate_selected(owner_.request_);
      return 1;
    }
    return kit::ListBrowser::handle(event);
  }

  [[nodiscard]] bool double_clicked_row() const {
    return Fl::event() == FL_RELEASE && Fl::event_button() == FL_LEFT_MOUSE &&
           Fl::event_is_click() && Fl::event_clicks() && row_at(Fl::event_x(), Fl::event_y()) > 0;
  }

private:
  TasksWindow &owner_;
};

namespace {

// The selected task's path: set in from its border like the text of the list
// above it, and on one line as tall as a control.
class PathText : public kit::WrappedText {
public:
  using kit::WrappedText::WrappedText;
  static int inset_x() { return text_start(); }
  static int inset_y() {
    fl_font(FL_HELVETICA, kit::body());
    return std::max(1, (metric(Metric::control_height) - fl_height()) / 2);
  }

protected:
  void draw() override {
    const int left = inset_x(), top = inset_y();
    draw_box();
    draw_label(x() + left, y() + top, w() - 2 * left, h() - 2 * top);
  }
};

} // namespace

struct TasksWindow::Content final : Fl_Group, kit::DialogContent {
  explicit Content(TasksWindow &owner) : Fl_Group(0, 0, 0, 0), owner_(owner) {
    const int control = metric(Metric::control_height);
    list_ = new Browser(owner_);
    list_->align(FL_ALIGN_TOP_LEFT);
    list_->format_char(0);
    detail_ = new EditorField<PathText>(0, 0, 0, 0);
    detail_->box(FL_THIN_DOWN_BOX);
    detail_->align(wrapped);
    show_all_ = new kit::CheckBox(0, 0, 0, control, "Show all windows");
    match_folder_ = new kit::CheckBox(0, 0, 0, control, match_folder_label);
    attach_ = new Fl_Button(0, 0, 0, control, attach_label);
    detach_ = new Fl_Button(0, 0, 0, control, detach_label);
    attach_note_ = make_disabled_reason(0, 0, 0, 0);
    attach_note_->show();
    for (Fl_Button *button : {attach_, detach_}) button->labelsize(kit::body());
    mark_ = new EditorStatusMark(0, 0, 0, 0);
    mark_->hide();
    status_ = new kit::WrappedText(0, 0, 0, 0);
    status_->align(wrapped);
    end();
  }

  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override {
    fl_font(FL_HELVETICA, kit::body());
    const int checks = check_width("Show all windows") + metric(Metric::gap_dialog) +
                       check_width(match_folder_label);
    const int attach = kit::button_width(attach_label) + metric(Metric::gap_dialog) +
                       kit::button_width(detach_label);
    fl_font(FL_HELVETICA, kit::body());
    int width = std::max({columns_total_, checks, attach, longest_word(attach_text_)});
    width = std::max(width, 2 * PathText::inset_x() + longest_word(detail_text_));
    if (!message_text_.empty())
      width = std::max(width, metric(Metric::status_glyph) + metric(Metric::gap_dialog) +
                                  longest_word(message_text_));
    return std::max(width, longest_word("Detected tasks"));
  }
  [[nodiscard]] int height_for(int width) const override { return place(0, 0, width, 0, false); }
  [[nodiscard]] bool grows_vertically() const override { return true; }
  void resize(int x, int y, int w, int h) override {
    Fl_Widget::resize(x, y, w, h);
    (void)place(x, y, w, h, true);
  }

  void set_tasks(std::size_t count, std::array<int, 3> columns) {
    task_count_ = count;
    columns_ = columns;
    columns_total_ = columns[0] + columns[1];
  }
  void set_detail(const std::string &text) {
    detail_text_ = review_text(text);
    literal_label(*detail_, detail_text_);
  }
  void message(const std::string &text, bool failed) {
    message_text_ = review_text(text);
    literal_label(*status_, message_text_);
    if (failed) {
      mark_->kind(StatusKind::failure);
      mark_->show();
    } else {
      mark_->hide();
    }
  }
  // `attach` and `detach` say what holds each button, or nothing. True when
  // the line under them changed.
  bool set_attach(const std::string &attach, const std::string &detach) {
    const auto apply = [](Fl_Button &button, const std::string &reason, const char *hint) {
      if (reason.empty())
        button.activate();
      else
        button.deactivate();
      accessibility::describe_with_tooltip(button, reason.empty() ? hint : reason);
    };
    const bool detach_focused = Fl::focus() == detach_;
    apply(*attach_, attach, attach_hint);
    apply(*detach_, detach, "Lets the profile find its own windows again.");
    // Detach goes with its attachment; the keyboard must not go with it.
    if (detach_focused && !detach.empty()) list_->take_focus();
    std::string text = attach.empty() ? attach_hint : attach;
    if (!detach.empty() && detach != attach) text += " " + detach;
    if (text == attach_text_) return false;
    attach_text_ = text;
    literal_label(*attach_note_, text);
    return true;
  }
  [[nodiscard]] Fl_Box &status() const { return *status_; }
  [[nodiscard]] const std::string &status_text() const { return message_text_; }

  Browser *list_{};
  Fl_Box *detail_{};
  kit::CheckBox *show_all_{}, *match_folder_{};
  Fl_Button *attach_{}, *detach_{};
  Fl_Box *attach_note_{};
  EditorStatusMark *mark_{};
  Fl_Box *status_{};

private:
  static int check_width(const char *label) {
    return kit::check_label_offset() + kit::text_width(label) + kit::check_ring_margin();
  }

  int place(int x, int y, int w, int h, bool layout) const {
    const int gap = metric(Metric::gap_dialog), control = metric(Metric::control_height);
    fl_font(FL_HELVETICA, kit::body());
    const int caption = kit::caption_height();
    const int visible = static_cast<int>(std::clamp(task_count_, minimum_rows, maximum_rows));
    const int list_natural = visible * metric(Metric::list_row);
    const int detail_h =
        2 * PathText::inset_y() +
        kit::wrapped_height(detail_text_.c_str(), std::max(1, w - 2 * PathText::inset_x()));
    const int status_left = metric(Metric::status_glyph) + gap;
    const int status_h =
        std::max(metric(Metric::status_glyph),
                 kit::wrapped_height(message_text_.c_str(), std::max(1, w - status_left)));
    const int note_gap = kit::scaled(4);
    const int note_h = kit::wrapped_height(attach_text_.c_str(), std::max(1, w));
    const int attach_h = control + note_gap + note_h;
    const int natural =
        caption + list_natural + gap + detail_h + gap + control + gap + attach_h + gap + status_h;
    const int extra = layout ? std::max(0, h - natural) : 0;
    if (layout) {
      list_->labelsize(kit::body());
      kit::caption_above(*list_);
      list_->column_widths(columns_.data());
      list_->resize(x, y + caption, w, list_natural + extra);
      detail_->labelsize(kit::body());
      detail_->resize(x, y + caption + list_natural + extra + gap, w, detail_h);
      const int checks_y = y + caption + list_natural + extra + gap + detail_h + gap;
      show_all_->labelsize(kit::body());
      show_all_->resize(x, checks_y, check_width("Show all windows"), control);
      match_folder_->labelsize(kit::body());
      match_folder_->resize(x + check_width("Show all windows") + gap, checks_y,
                            check_width(match_folder_label), control);
      const int attach_y = checks_y + control + gap;
      const int attach_w = kit::button_width(attach_label);
      for (Fl_Button *button : {attach_, detach_}) button->labelsize(kit::body());
      attach_->resize(x, attach_y, attach_w, control);
      detach_->resize(x + attach_w + gap, attach_y, kit::button_width(detach_label), control);
      attach_note_->labelsize(kit::body());
      attach_note_->resize(x, attach_y + control + note_gap, w, note_h);
      const int status_y = attach_y + attach_h + gap;
      mark_->resize(x, status_y, metric(Metric::status_glyph), status_h);
      status_->labelsize(kit::body());
      status_->resize(x + status_left, status_y, std::max(1, w - status_left), status_h);
    }
    return natural + extra;
  }

  TasksWindow &owner_;
  std::string detail_text_, message_text_, attach_text_;
  std::size_t task_count_{};
  std::array<int, 3> columns_{{0, 0, 0}};
  int columns_total_{};
};

TasksWindow *TasksWindow::picker_{};

TasksWindow::TasksWindow(Actions actions) : actions_(std::move(actions)), a11y_(actions_.a11y) {
  const bool picking = window_picking_supported();
  const int control = metric(Metric::control_height);
  window_ = std::make_unique<kit::DialogWindow>(1, 1, 1, 1, "Detected tasks — LayerE");
  window_->begin();
  content_ = new Content(*this);
  list_ = content_->list_;
  list_->when(FL_WHEN_CHANGED | FL_WHEN_RELEASE_ALWAYS);
  list_->callback(on_select, this);
  content_->show_all_->callback(on_refresh, this);
  content_->attach_->callback(on_attach, this);
  content_->detach_->callback(on_detach, this);
  auto &buttons = *new kit::ButtonRow;
  auto *refresh_button = new Fl_Button(0, 0, 0, control, "&Refresh");
  refresh_button->callback(on_refresh, this);
  buttons.leading(*refresh_button);
  if (picking) {
    auto *pick = new Fl_Button(0, 0, 0, control, "Pick &window");
    pick->callback(on_pick, this);
    buttons.leading(*pick);
  }
  auto *use = new Fl_Button(0, 0, 0, control, "&Use selected task");
  use->callback(on_use, this);
  buttons.action(*use);
  auto *position = new Fl_Button(0, 0, 0, control, "&Position on window");
  position->callback(on_position, this);
  buttons.action(*position);
  auto *calibrate = new Fl_Button(0, 0, 0, control, "&Calibrate...");
  calibrate->callback(on_calibrate, this);
  buttons.action(*calibrate);
  auto *close = new Fl_Button(0, 0, 0, control, "Close");
  close->callback(on_close, this);
  buttons.action(*close);
  buttons.end();
  window_->end();
  window_->callback(on_close, this);
  // Tool-window kind: Close is the primary, and Esc closes. Enter still
  // reaches the focused control first (the list activates its row).
  primary_button(*close);
  static_cast<kit::DialogWindow &>(*window_).dialog_actions(*close, *close);
  if (actions_.pick_owner) window_->screen_num(actions_.pick_owner->screen_num());
  frame_ = std::make_unique<kit::DialogFrame>(*window_, *content_, buttons, picking ? 830 : 710, 0,
                                              kit::DialogSizing::resizable);
  for (int index = 0; index < window_->children(); ++index)
    if (auto *scroll = dynamic_cast<EditorScroll *>(window_->child(index)))
      window_->resizable(*scroll);
  apply_editor_window_appearance(*window_);
}

TasksWindow::~TasksWindow() { end_pick(false); }

void TasksWindow::refit_frame() {
  if (frame_) frame_->refit(window_->w());
}

void TasksWindow::show(const std::string &reason, const TaskRequest request) {
  end_pick(false);
  request_ = request;
  const bool was_shown = shown();
  if (!was_shown) opener_focus_ = std::make_unique<Fl_Widget_Tracker>(Fl::focus());
  refresh();
  follow_folder(!was_shown);
  // An empty requested list already says why it is empty.
  if (!reason.empty() && (request == TaskRequest::none || !tasks_.empty())) set_message(reason);
  apply_editor_window_appearance(*window_);
  if (!was_shown) {
    // Centre and clamp before the first map: some window managers ignore a
    // move requested after show(), leaving the chooser at (0, 0).
    frame_->refit();
    if (actions_.pick_owner && actions_.pick_owner->shown()) {
      window_->screen_num(actions_.pick_owner->screen_num());
      window_->position(actions_.pick_owner->x() + (actions_.pick_owner->w() - window_->w()) / 2,
                        actions_.pick_owner->y() + (actions_.pick_owner->h() - window_->h()) / 2);
    }
    frame_->place();
  }
  window_->show();
  if (!was_shown) list_->take_focus();
}

void TasksWindow::hide() {
  end_pick(false);
  request_ = TaskRequest::none;
  window_->hide();
  if (opener_focus_) {
    if (auto *widget = opener_focus_->widget();
        widget && widget->window() && widget->window()->shown())
      (void)widget->take_focus();
    opener_focus_.reset();
  }
}

bool TasksWindow::shown() const { return window_->shown() != 0; }

void TasksWindow::set_message(const std::string &text) {
  selection_error_row_.reset();
  content_->message(text, false);
  refit_frame();
}

void TasksWindow::replace_message(const std::string &old, const std::string &text) {
  if (shown() && content_->status_text() == review_text(old)) set_message(text);
}

void TasksWindow::selection_error(const std::string &text) {
  const int row = list_ ? list_->value() : 0;
  set_status(text, true);
  // set_status resets transient state; this failure is the transient one.
  selection_error_row_ = row;
}

void TasksWindow::clear_selection_error() {
  if (!selection_error_row_) return;
  set_status(scan_message_, scan_failed_);
}

void TasksWindow::set_status(const std::string &text, const bool failed) {
  // An ordinary status (scan, Pick, no-selection) replaces any transient
  // selection error; selection_error() re-arms the row afterwards.
  selection_error_row_.reset();
  content_->message(text, failed);
  refit_frame();
  if (!failed) return;
  if (auto *scroll = dynamic_cast<EditorScroll *>(content_->group().parent()))
    scroll->reveal(content_->status());
  window_->redraw();
  if (a11y_) a11y_->announce(&content_->status(), content_->status_text());
}

void TasksWindow::refresh() {
  const auto previous = selected() ? selected()->window : 0;
  std::string error;
  auto scanned = actions_.scan ? actions_.scan(error) : scan_tasks(error);
  if (actions_.scanned && (error.empty() || !scanned.empty())) actions_.scanned(scanned);
  // A request can only use a window of this profile, so list no others.
  const auto game =
      request_ != TaskRequest::none && actions_.game_match ? actions_.game_match() : std::nullopt;
  const bool matching_only = game && !game->global;
  if (matching_only)
    std::erase_if(scanned, [&](const TaskCandidate &task) { return !task_matches(task, *game); });
  const bool none_match = matching_only && scanned.empty();
  tasks_ =
      visible_tasks(std::move(scanned), current_process_id(), content_->show_all_->value() != 0);
  std::vector<std::string> cells;
  cells.reserve(tasks_.size());
  for (const auto &task : tasks_) cells.push_back(task_row_text(task));
  content_->set_tasks(tasks_.size(), {column_width(cells, 0), column_width(cells, 1), 0});
  // Review each cell on its own: quoting the joined row would escape the
  // '	' separators into literal text and collapse the columns, while a
  // control character inside one cell quotes only that cell.
  const auto reviewed_row = [](const std::string &row) {
    std::string joined;
    std::size_t at = 0;
    while (true) {
      const auto tab = row.find('\t', at);
      joined +=
          review_text(row.substr(at, tab == std::string::npos ? std::string::npos : tab - at));
      if (tab == std::string::npos) break;
      joined += '\t';
      at = tab + 1;
    }
    return joined;
  };
  list_->clear();
  int select = 0;
  for (std::size_t index = 0; index < tasks_.size(); ++index) {
    list_->add(reviewed_row(cells[index]).c_str());
    if (tasks_[index].window == previous) select = static_cast<int>(index) + 1;
  }
  list_->value(select);
  std::string message;
  bool failed = false;
  if (!error.empty()) {
    message = "Window discovery: " + error;
    failed = true;
  } else if (none_match) {
    message = "No running window matches this profile. Start the game, or check the profile's "
              "Application, then press Refresh.";
  } else if (tasks_.empty()) {
    message = content_->show_all_->value()
                  ? "No windows detected."
                  : "No eligible windows detected. Show all windows includes "
                    "hidden and untitled windows.";
  } else {
    message = tasks_.size() == 1 ? "1 window detected."
                                 : std::to_string(tasks_.size()) + " windows detected.";
  }
  // On Wayland the scan sees XWayland clients only; say so, never imply all.
  if (!actions_.scan) {
    if (const auto note = wayland_scope_note(query_daemon_status(), wayland_environment());
        !note.empty())
      message = join_sentences(std::move(message), note);
  }
  scan_message_ = message;
  scan_failed_ = failed;
  set_status(message, failed);
  update_detail();
}

const TaskCandidate *TasksWindow::selected() const {
  const int row = list_ ? list_->value() : 0;
  return row > 0 && static_cast<std::size_t>(row) <= tasks_.size()
             ? &tasks_[static_cast<std::size_t>(row) - 1U]
             : nullptr;
}

void TasksWindow::follow_folder(const bool opening) {
  const auto game = actions_.game_match ? actions_.game_match() : std::nullopt;
  const bool narrowed =
      game && (!game->executable_path.empty() || !game->executable_path_contains.empty());
  if (opening || narrowed != profile_folder_) content_->match_folder_->value(narrowed ? 1 : 0);
  profile_folder_ = narrowed;
}

void TasksWindow::update_attach() {
  const auto profile = actions_.attach_reason ? actions_.attach_reason() : std::string{};
  const auto detach =
      profile.empty() && actions_.detach_reason ? actions_.detach_reason() : profile;
  const auto *task = selected();
  if (content_->set_attach(profile.empty() && task ? attach_task_reason(*task) : profile, detach))
    refit_frame();
}

void TasksWindow::profile_changed() {
  if (shown()) update_attach();
}

void TasksWindow::update_detail() {
  follow_folder(false);
  const auto *task = selected();
  if (selection_error_row_ && task && list_->value() != *selection_error_row_)
    clear_selection_error();
  content_->set_detail(task ? task_detail_text(*task)
                            : "Select a task to see its executable path.");
  // What the box would store for this program, before it is used.
  const auto folder = task ? suggested_folder(task_program_path(*task)) : std::nullopt;
  accessibility::describe_with_tooltip(
      *content_->match_folder_,
      folder ? "Matches the application only under " + *folder
             : std::string("Matches the application only under its own folder"));
  update_attach();
  refit_frame();
}

void TasksWindow::on_refresh(Fl_Widget *, void *data) {
  static_cast<TasksWindow *>(data)->refresh();
}

void TasksWindow::on_select(Fl_Widget *, void *data) {
  auto &self = *static_cast<TasksWindow *>(data);
  self.update_detail();
  if (self.list_->double_clicked_row()) self.activate_selected(self.request_);
}

void TasksWindow::on_use(Fl_Widget *, void *data) {
  static_cast<TasksWindow *>(data)->activate_selected(TaskRequest::none);
}

void TasksWindow::on_position(Fl_Widget *, void *data) {
  static_cast<TasksWindow *>(data)->activate_selected(TaskRequest::position);
}

void TasksWindow::on_calibrate(Fl_Widget *, void *data) {
  static_cast<TasksWindow *>(data)->activate_selected(TaskRequest::calibrate);
}

void TasksWindow::on_attach(Fl_Widget *, void *data) {
  auto &self = *static_cast<TasksWindow *>(data);
  const auto *selection = self.selected();
  if (!selection) {
    self.selection_error("Select a task first.");
    self.list_->take_focus();
    return;
  }
  const TaskCandidate task = *selection; // the action may refresh the list
  if (self.actions_.attach) self.actions_.attach(task);
}

void TasksWindow::on_detach(Fl_Widget *, void *data) {
  auto &self = *static_cast<TasksWindow *>(data);
  if (self.actions_.detach) self.actions_.detach();
}

void TasksWindow::on_pick(Fl_Widget *, void *data) {
  static_cast<TasksWindow *>(data)->begin_pick();
}
void TasksWindow::on_close(Fl_Widget *, void *data) { static_cast<TasksWindow *>(data)->hide(); }

void TasksWindow::activate_selected(const TaskRequest action) {
  const auto *selection = selected();
  if (!selection) {
    selection_error("Select a task first.");
    list_->take_focus();
    return;
  }
  const TaskCandidate task = *selection; // the action may refresh the list
  if (selection_error_row_ && list_->value() != *selection_error_row_) clear_selection_error();
  run_action(action, task);
}

void TasksWindow::run_action(const TaskRequest action, const TaskCandidate &task) {
  if (request_ == action) request_ = TaskRequest::none;
  switch (action) {
  case TaskRequest::none:
    follow_folder(false);
    if (actions_.use) actions_.use(task, content_->match_folder_->value() != 0);
    follow_folder(false);
    break;
  case TaskRequest::position:
    if (actions_.position) actions_.position(task);
    break;
  case TaskRequest::calibrate:
    if (actions_.calibrate) actions_.calibrate(task);
    break;
  }
}

void TasksWindow::begin_pick() {
  if (picker_ || !actions_.pick_owner || !actions_.pick_owner->shown()) return;
  // Release an older grab first: its capture loss is not this pick's.
  auto *const previous_grab = Fl::grab();
  if (previous_grab) Fl::grab(nullptr);
  // The watch exists before the grab, so no capture loss can go unseen, and
  // Pick never arms without it.
  const auto owner = std::bit_cast<std::uintptr_t>(fl_xid(actions_.pick_owner));
  auto lost = [this] { cancel_pick(); };
  auto watch =
      actions_.watch_capture
          ? actions_.watch_capture(owner, std::move(lost))
          : watch_pick_capture(owner, {Fl::add_timeout, Fl::remove_timeout}, std::move(lost));
  const auto refuse = [&](const StatusKind kind, const std::string &reason) {
    if (previous_grab && previous_grab->shown()) {
      Fl::first_window(previous_grab);
      Fl::grab(previous_grab);
    }
    set_status(reason, kind == StatusKind::failure);
    if (actions_.report) actions_.report(kind, reason);
  };
  if (!watch) {
    refuse(StatusKind::failure, "Pick window is unavailable: the editor could not watch its "
                                "pointer capture. Choose the window from the list instead.");
    return;
  }
  // The editor's other input mode ends first; Pick waits until it has.
  if (actions_.pick_starting) {
    if (const auto reason = actions_.pick_starting()) {
      refuse(StatusKind::information, *reason);
      return;
    }
  }
  pick_was_shown_ = shown();
  pick_request_ = std::exchange(request_, TaskRequest::none);
  previous_dispatch_ = Fl::event_dispatch();
  previous_grab_ = previous_grab;
  pick_owner_native_ = owner;
  capture_watch_ = std::move(watch);
  window_->hide();
  Fl::first_window(actions_.pick_owner);
  picker_ = this;
  Fl::event_dispatch(dispatch_pick);
  Fl::grab(actions_.pick_owner);
  if (!capture_watch_->owns_capture()) {
    end_pick(true);
    const std::string reason = "Pick window is unavailable: the editor could not take pointer "
                               "capture. Choose the window from the list instead.";
    set_status(reason, true);
    if (actions_.report) actions_.report(StatusKind::failure, reason);
    return;
  }
  if (actions_.report)
    actions_.report(StatusKind::information,
                    "Pick window active — click a game window, or press Esc to cancel.");
}

void TasksWindow::end_pick(const bool reshow) {
  if (picker_ != this) return;
  picker_ = nullptr;
  Fl::event_dispatch(previous_dispatch_);
  capture_watch_.reset();
  // A window which took capture after the pick keeps it, and supersedes the
  // grab the pick replaced.
  if (release_pick_grab(std::exchange(pick_owner_native_, 0)) && previous_grab_ &&
      previous_grab_->shown()) {
    Fl::first_window(previous_grab_);
    Fl::grab(previous_grab_);
  }
  previous_dispatch_ = nullptr;
  previous_grab_ = nullptr;
  if (reshow && pick_was_shown_) {
    request_ = pick_request_;
    window_->show();
  }
  pick_was_shown_ = false;
  pick_request_ = TaskRequest::none;
}

void TasksWindow::finish_pick() {
  const auto request = pick_request_;
  end_pick(false);
  const auto task = task_under_cursor();
  const auto game = actions_.game_match ? actions_.game_match() : std::nullopt;
  const auto outcome = decide_pick(task, current_process_id(), request, game && game->global,
                                   game && task && task_matches(*task, *game));
  switch (outcome) {
  case PickOutcome::ineligible:
    if (actions_.report) actions_.report(StatusKind::failure, "No eligible window was picked.");
    break;
  case PickOutcome::mismatch:
    if (actions_.report)
      actions_.report(StatusKind::failure, "The picked window does not match this profile.");
    break;
  case PickOutcome::use:
    run_action(TaskRequest::none, *task);
    break;
  case PickOutcome::position:
    run_action(TaskRequest::position, *task);
    break;
  case PickOutcome::calibrate:
    run_action(TaskRequest::calibrate, *task);
    break;
  }
}

void TasksWindow::cancel_pick() {
  end_pick(true);
  if (actions_.report) actions_.report(StatusKind::information, "Window picking cancelled.");
}

void TasksWindow::cancel_active_pick() {
  if (picker_ == this) cancel_pick();
}

namespace {
// Modifiers alone neither use nor end the pick.
bool modifier_key(const int key) noexcept {
  return (key >= FL_Shift_L && key <= FL_Alt_R) || key == FL_Alt_Gr || key == FL_Num_Lock ||
         key == FL_Scroll_Lock;
}
} // namespace

int TasksWindow::dispatch_pick(const int event, Fl_Window *window) {
  auto &picker = *picker_;
  const auto dispatch = picker.previous_dispatch_;
  switch (event) {
  case FL_PUSH:
    return 1;
  case FL_RELEASE:
    // A capture loss still waiting for its deferred notice ends the pick
    // here; it never selects a window.
    if (Fl::event_button() != FL_LEFT_MOUSE) return 1;
    if (picker.capture_watch_ && picker.capture_watch_->owns_capture())
      picker.finish_pick();
    else
      picker.cancel_pick();
    return 1;
  case FL_KEYDOWN:
  case FL_SHORTCUT:
    if (Fl::event_key() == FL_Escape) {
      picker.cancel_pick();
      return 1;
    }
    // Pick takes only the mouse: another key ends it, then reaches the editor.
    if (!modifier_key(Fl::event_key())) picker.cancel_pick();
    break;
  case FL_CLOSE:
  case FL_HIDE:
    if (window == picker.actions_.pick_owner) picker.end_pick(false);
    break;
  case FL_DRAG:
  case FL_MOVE:
  case FL_MOUSEWHEEL:
    return 1;
  default:
    break;
  }
  return dispatch ? dispatch(event, window) : Fl::handle_(event, window);
}

} // namespace layerc::editor
