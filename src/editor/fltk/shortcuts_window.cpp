#include "shortcuts_window.hpp"

#include "appearance_window.hpp"
#include "editor_commands.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/key_chip.hpp"
#include "kit/layout.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace layerc::editor {
namespace {
using kit::Metric;
using kit::metric;

constexpr auto title = "Keyboard shortcuts — LayerE";
constexpr auto wheel_hint = "The mouse wheel steps a focused number like Up and Down.";
constexpr std::array headings{"Main window", "Text size", "In a list", "In a field or the preview"};

std::vector<kit::KeyChip> chips(std::string_view keys) {
  using Separator = kit::KeyChipSeparator;
  std::vector<kit::KeyChip> result;
  auto before = Separator::none;
  while (!keys.empty()) {
    // A spaced slash separates alternatives; a terminal + or / is a key.
    const auto split = keys.find_first_of("+ ");
    if (split != std::string_view::npos && split != 0 && split + 1 < keys.size() &&
        keys[split] == '+') {
      result.push_back({keys.substr(0, split), before});
      keys.remove_prefix(split + 1);
      before = Separator::plus;
    } else if (const auto slash = keys.find(" / "); slash != std::string_view::npos) {
      result.push_back({keys.substr(0, slash), before});
      keys.remove_prefix(slash + 3);
      before = Separator::slash;
    } else {
      result.push_back({keys, before});
      break;
    }
  }
  return result;
}

class ShortcutLine final : public Fl_Box {
public:
  explicit ShortcutLine(ShortcutHelpRow row)
      : Fl_Box(0, 0, 0, 0), keys_(std::move(row.keys)), action_(std::move(row.action)),
        chips_(chips(keys_)) {
    copy_label((keys_ + ", " + action_).c_str());
    align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  }

  [[nodiscard]] int keys_width() const { return kit::measure_key_chip(chips_); }
  [[nodiscard]] int action_width() const { return kit::text_width(action_.c_str()); }
  [[nodiscard]] int height_for(int width, int keys_width) const {
    return std::max(
        metric(Metric::control_height),
        kit::wrapped_height(action_.c_str(), width - keys_width - metric(Metric::margin)));
  }

  void layout(int x, int y, int w, int h, int keys_width) {
    keys_width_ = keys_width;
    resize(x, y, w, h);
  }

private:
  void draw() override {
    kit::paint_key_chip(x(), y() + (h() - metric(Metric::key_chip)) / 2, chips_);
    fl_font(FL_HELVETICA, kit::body());
    fl_color(labelcolor());
    const int left = keys_width_ + metric(Metric::margin);
    fl_draw(action_.c_str(), x() + left, y(), w() - left, h(),
            FL_ALIGN_LEFT | FL_ALIGN_WRAP | FL_ALIGN_CLIP, nullptr, 0);
  }

  std::string keys_, action_;
  std::vector<kit::KeyChip> chips_;
  int keys_width_{};
};

class WheelHint final : public kit::WrappedText {
public:
  WheelHint() : kit::WrappedText(0, 0, 0, 0, wheel_hint) {
    align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
  }

private:
  void draw() override {
    labelcolor(kit::fl_of(current_editor_tokens().subtext));
    draw_box();
    draw_label(x(), y(), w(), h());
  }
};

class ShortcutsDialog final : public kit::DialogWindow {
public:
  explicit ShortcutsDialog(Fl_Window &owner) : DialogWindow(1, 1, title) {
    scroll_ = new EditorScroll(0, 0, 0, 0, "Keyboard shortcuts");
    scroll_->labeltype(FL_NO_LABEL); // the viewport has a spoken name, not a caption
    scroll_->scrollbar.hide();
    scroll_->hscrollbar.hide();
    rows_ = new Fl_Group(0, 0, 0, 0);
    auto group = static_cast<ShortcutGroup>(headings.size());
    for (auto &row : shortcut_help()) {
      if (group != row.group) {
        group = row.group;
        if (group == ShortcutGroup::list) second_column_ = rows_->children();
        auto *heading = new Fl_Box(0, 0, 0, 0, headings[static_cast<std::size_t>(group)]);
        heading->labelfont(FL_HELVETICA_BOLD);
        heading->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      }
      new ShortcutLine(std::move(row));
    }
    hint_ = new WheelHint;
    rows_->end();
    scroll_->end();

    buttons_ = new kit::ButtonRow;
    auto &ok = *new Fl_Button(0, 0, 0, metric(Metric::control_height), "OK");
    buttons_->action(ok);
    primary_button(ok);
    ok.callback([](Fl_Widget *w, void *) { w->window()->hide(); });
    dialog_actions(ok, ok);
    buttons_->end();
    end();
    resizable(scroll_);
    set_modal();
    screen_num(owner.screen_num());
    apply_editor_window_appearance(*this);

    const auto work = work_area();
    fit(work, {owner.x() + owner.w() / 2, owner.y() + owner.h() / 2, kit::scaled(920), work.height},
        true);
    show();
    refit();
    subscription_ = kit::subscribe_metrics_changed([this] {
      if (shown()) refit();
    });
    Fl::add_check(check_area, this);
    ok.take_focus();
  }

  ~ShortcutsDialog() override {
    Fl::remove_check(check_area, this);
    kit::unsubscribe_metrics_changed(subscription_);
  }

  void resize(int x, int y, int w, int h) override {
    if (!shown() || fitting_ || (w == this->w() && h == this->h())) {
      Fl_Double_Window::resize(x, y, w, h);
      return;
    }
    // Dragging one edge keeps what the other direction still wants.
    fit(work_area(),
        {x, y, w == this->w() ? wanted_width_ : w, h == this->h() ? wanted_height_ : h});
  }

  int handle(int event) override {
    if (event != FL_KEYDOWN || Fl::grab() || Fl::event_state(FL_SHIFT | FL_CTRL | FL_ALT | FL_META))
      return DialogWindow::handle(event);
    const int current = scroll_->yposition();
    const int view = scroll_->viewport().height;
    const int end = std::max(0, rows_->h() - view);
    int next = current;
    switch (Fl::event_key()) {
    case FL_Down:
      next += metric(Metric::control_height);
      break;
    case FL_Up:
      next -= metric(Metric::control_height);
      break;
    case FL_Page_Down:
      next += view;
      break;
    case FL_Page_Up:
      next -= view;
      break;
    case FL_Home:
      next = 0;
      break;
    case FL_End:
      next = end;
      break;
    default:
      return DialogWindow::handle(event);
    }
    scroll_->scroll_to(scroll_->xposition(), std::clamp(next, 0, end));
    return 1;
  }

private:
  struct WorkArea {
    int x{}, y{}, width{}, height{}, side{}, top{};
    float scale{};
    bool operator==(const WorkArea &) const = default;
  };

  [[nodiscard]] WorkArea work_area() {
    WorkArea work;
    const int screen = screen_num();
    Fl::screen_work_area(work.x, work.y, work.width, work.height, screen);
    work.side = (decorated_w() - w()) / 2;
    work.top = decorated_h() - h() - work.side;
    work.scale = Fl::screen_scale(screen);
    return work;
  }

  static void check_area(void *data) {
    auto &self = *static_cast<ShortcutsDialog *>(data);
    if (self.shown() && self.fitted_area_ != self.work_area()) self.refit();
  }

  void refit() { fit(work_area(), {x(), y(), wanted_width_, wanted_height_}); }

  [[nodiscard]] int layout_rows(int width, int keys_width, bool place) {
    const int gutter = 2 * metric(Metric::margin);
    const bool split =
        width >= 2 * (keys_width + metric(Metric::margin) + metric(Metric::timing_label)) + gutter;
    if (split) width = (width - gutter) / 2;
    int x = rows_->x(), y = rows_->y(), bottom = y;
    for (int i = 0; i < rows_->children(); ++i) {
      if (split && i == second_column_) {
        bottom = y;
        x += width + gutter;
        y = rows_->y();
      }
      auto *child = rows_->child(i);
      if (auto *line = dynamic_cast<ShortcutLine *>(child)) {
        const int height = line->height_for(width, keys_width);
        if (place) line->layout(x, y, width, height, keys_width);
        y += height;
      } else {
        if (y != rows_->y()) y += metric(Metric::gap_dialog);
        const int height =
            child == hint_ ? kit::wrapped_height(wheel_hint, width) : metric(Metric::heading_pitch);
        if (place) {
          child->labelsize(kit::body());
          child->resize(x, y, width, height);
        }
        y += height;
      }
    }
    return std::max(bottom, y) - rows_->y();
  }

  void fit(WorkArea work, EditorBounds target, bool center = false) {
    fitting_ = true;
    fitted_area_ = work;
    const int margin = metric(Metric::margin);
    const int gap = metric(Metric::gap_dialog);
    const int action_height = metric(Metric::control_height);
    const int chrome = 2 * margin + gap + action_height;
    const int track = Fl::scrollbar_size();
    int keys_width = 0, action_width = 0;
    for (int i = 0; i < rows_->children(); ++i)
      if (const auto *line = dynamic_cast<const ShortcutLine *>(rows_->child(i))) {
        keys_width = std::max(keys_width, line->keys_width());
        action_width = std::max(action_width, line->action_width());
      }
    const int max_width = std::max(1, work.width - 2 * work.side);
    const int text_min = keys_width + margin + std::min(action_width, metric(Metric::timing_label));
    const int min_width =
        std::min(max_width, std::max(text_min + track, buttons_->width()) + 2 * margin);
    const int width = std::clamp(target.width, min_width, max_width);
    const int content = std::max(1, width - 2 * margin);
    int row_width = std::max(content, text_min);
    const int max_height = std::max(chrome + 1, work.height - work.top - work.side);
    const int min_height = std::min(max_height, chrome + 2 * metric(Metric::row_pitch));
    int row_height = layout_rows(row_width, keys_width, false);
    const int natural = chrome + row_height + (row_width > content ? track : 0);
    // What the screen cuts off now comes back with a text size it fits at.
    wanted_width_ = target.width;
    wanted_height_ = center ? natural : target.height;
    const int height = std::clamp(wanted_height_, min_height, max_height);
    const int view_height = height - chrome;
    const bool vertical = row_height + (row_width > content ? track : 0) > view_height;
    if (vertical) {
      row_width = std::max(content - track, text_min);
      row_height = layout_rows(row_width, keys_width, false);
    }
    const bool horizontal = row_width > content - (vertical ? track : 0);
    const int x = center ? target.x - width / 2 : target.x;
    const int y = center ? target.y - height / 2 : target.y;
    const int edge_x = work.x + work.side, edge_y = work.y + work.top;
    size_range(min_width, min_height);
    Fl_Double_Window::resize(
        std::clamp(x, edge_x, std::max(edge_x, work.x + work.width - work.side - width)),
        std::clamp(y, edge_y, std::max(edge_y, work.y + work.height - work.side - height)), width,
        height);

    const int scroll_x = scroll_->xposition(), scroll_y = scroll_->yposition();
    scroll_->scroll_to(0, 0);
    scroll_->resize(margin, margin, content, view_height);
    rows_->resize(margin, margin, row_width, row_height);
    (void)layout_rows(row_width, keys_width, true);
    scroll_->scroll_to(
        std::clamp(scroll_x, 0, std::max(0, row_width - content + (vertical ? track : 0))),
        std::clamp(scroll_y, 0, std::max(0, row_height - view_height + (horizontal ? track : 0))));
    buttons_->resize(margin, margin + view_height + gap, content, action_height);
    redraw();
    fitting_ = false;
  }

  EditorScroll *scroll_{};
  Fl_Group *rows_{};
  WheelHint *hint_{};
  kit::ButtonRow *buttons_{};
  WorkArea fitted_area_{};
  kit::MetricsSubscription subscription_{};
  bool fitting_{};
  int second_column_{};
  int wanted_width_{}, wanted_height_{};
};

} // namespace

void show_shortcuts_dialog(Fl_Window &owner) {
  ShortcutsDialog dialog(owner);
  while (dialog.shown()) Fl::wait();
}

} // namespace layerc::editor
