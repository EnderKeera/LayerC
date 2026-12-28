#include "automation_editor.hpp"
#include "automation_editor_impl.hpp"
#include "appearance_window.hpp"
#include "editor_style.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Window.H>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace layerc::editor {
namespace core = layerc::core;

std::pair<StatusKind, std::string> automation_retry_report(const DaemonCommandResult &result) {
  if (result.state == DaemonCommandState::acknowledged)
    return {StatusKind::success, "Automation retry requested."};
  return {StatusKind::failure, "Automation retry failed: " + result.text};
}

namespace {
class AutomationContent final : public Fl_Group, public kit::DialogContent {
public:
  AutomationContent() : Fl_Group(0, 0, 0, 0) {
    end();
    resizable(nullptr); // place() positions the controls; never stretch them
  }
  void bind(std::function<int(int, int, int, bool)> place, std::function<int()> minimum) {
    place_ = std::move(place);
    minimum_ = std::move(minimum);
  }
  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override {
    return std::max(minimum_ ? minimum_() : kit::scaled(480),
                    kit::metric(kit::Metric::slot_min) * 2);
  }
  [[nodiscard]] int natural_width() const override {
    const int two_columns =
        kit::metric(kit::Metric::slot_min) * 2 + kit::metric(kit::Metric::gap_main);
    return std::max(minimum_width(), two_columns + kit::scaled(40));
  }
  [[nodiscard]] int height_for(const int width) const override {
    return place_ ? place_(0, 0, width, false) : kit::scaled(400);
  }
  [[nodiscard]] bool grows_vertically() const override { return true; }
  void resize(const int x, const int y, const int w, const int h) override {
    Fl_Group::resize(x, y, w, h);
    if (place_) place_(x, y, w, true);
  }

private:
  std::function<int(int, int, int, bool)> place_;
  std::function<int()> minimum_;
};
} // namespace

// Tools > Automation...: a modeless tool window with a primary Close.
class AutomationWindow final : public kit::DialogWindow {
public:
  explicit AutomationWindow(LinuxAutomationEditor &editor) : DialogWindow(1, 1, window_caption) {
    content_ = new AutomationContent;
    end();
    callback(close, &editor);
    set_non_modal();
  }
  [[nodiscard]] AutomationContent &content() { return *content_; }
  // Adds the action row after the editor has built its controls.
  void finish(LinuxAutomationEditor &editor) {
    begin();
    auto &buttons = *new kit::ButtonRow;
    close_ = new Fl_Button(0, 0, 0, kit::metric(kit::Metric::control_height), "Close");
    buttons.action(*close_);
    buttons.end();
    end();
    close_->callback(close, &editor);
    primary_button(*close_);
    dialog_actions(*close_, *close_);
    frame_.emplace(*this, *content_, buttons, 0, 0, kit::DialogSizing::resizable);
  }
  void present(Fl_Window *owner) {
    if (owner) {
      screen_num(owner->screen_num());
      position(owner->x() + (owner->w() - w()) / 2, owner->y() + (owner->h() - h()) / 2);
    }
    frame_->place();
  }
  void refit() { frame_->refit(); }
  [[nodiscard]] Fl_Button &close_button() { return *close_; }

private:
  static void close(Fl_Widget *, void *data) {
    static_cast<LinuxAutomationEditor *>(data)->close();
  }
  AutomationContent *content_{};
  Fl_Button *close_{};
  std::optional<kit::DialogFrame> frame_;
};

LinuxAutomationEditor::LinuxAutomationEditor(EditorApp &app) : app_(app) {}
LinuxAutomationEditor::~LinuxAutomationEditor() = default;
Fl_Group *LinuxAutomationEditor::group() const { return page_; }
void LinuxAutomationEditor::show() {
  if (!app_.session.has_document()) {
    app_.report(StatusKind::failure, "Create or select a profile first.");
    return;
  }
  if (!window_) {
    // No controls or graph copies exist until the window is first requested.
    auto *previous = Fl_Group::current();
    Fl_Group::current(nullptr);
    window_ = std::make_unique<AutomationWindow>(*this);
    page_ = &window_->content();
    impl_ = std::make_unique<Impl>(app_, *page_);
    auto *impl = impl_.get();
    window_->content().bind(
        [impl](const int x, const int y, const int w, const bool commit) {
          return impl->place(x, y, w, commit).height;
        },
        [impl] {
          const int floor = kit::metric(kit::Metric::slot_min) * 2;
          return impl->place(0, 0, floor, false).width;
        });
    impl_->relayout = [this] {
      if (window_) window_->refit();
    };
    window_->finish(*this);
    Fl_Group::current(previous);
  }
  impl_->refresh();
  apply_editor_window_appearance(*window_);
  if (!placed_) {
    window_->present(app_.main_window());
    placed_ = true;
  }
  window_->show();
  window_->refit(); // decorations can become measurable only after show
  if (!Fl::focus() || Fl::focus()->window() != window_.get()) window_->close_button().take_focus();
}
void LinuxAutomationEditor::automate(const ItemSentence &item) {
  show();
  if (impl_ && shown()) impl_->automate(item);
}
void LinuxAutomationEditor::close() {
  if (impl_) {
    if (!impl_->settle_pending()) return;
    if (impl_->adding()) impl_->drop_pending();
  }
  hide();
}
void LinuxAutomationEditor::hide() {
  if (impl_) impl_->suspend();
  if (window_) window_->hide();
  app_.redraw_preview(); // it shows the simulator only while this window does
}
bool LinuxAutomationEditor::shown() const { return window_ && window_->shown() != 0; }
Fl_Window *LinuxAutomationEditor::window() const { return window_.get(); }
void LinuxAutomationEditor::refresh() {
  if (!impl_) return;
  if (!app_.session.has_document()) {
    hide();
    return;
  }
  impl_->refresh();
}
void LinuxAutomationEditor::profile_changed() {
  if (impl_) impl_->profile_changed();
}
bool LinuxAutomationEditor::has_pending() const {
  return impl_ && impl_->pending != Impl::Pending::none;
}
void LinuxAutomationEditor::discard_pending() {
  if (impl_) impl_->drop_pending();
}
void LinuxAutomationEditor::accept_pending() {
  if (impl_) impl_->accept_pending();
}
void LinuxAutomationEditor::select_json_error() {
  if (impl_) (void)impl_->select_json_error();
}
void LinuxAutomationEditor::report_refusal(const std::string &reason) {
  // A JSON parse failure already shows the precise location and jump target.
  if (has_pending() && impl_->last_json_error.message.empty())
    impl_->validation->value(("Pending changes are not applied: " + reason).c_str());
}
std::optional<std::string>
LinuxAutomationEditor::read_pending(const core::GameProfile &profile,
                                    std::optional<core::AutomationProfile> &graph) {
  return impl_ ? impl_->read_pending(profile, graph) : std::nullopt;
}
void LinuxAutomationEditor::stop() {
  if (impl_) impl_->suspend();
}
std::optional<SimulatorPanelPreview>
LinuxAutomationEditor::panel_preview(const std::string_view panel_id) const {
  if (!shown() || !impl_ || impl_->current_view != 1 || !app_.session.has_document() ||
      !impl_->simulated_profile || *impl_->simulated_profile != app_.session.document().profile())
    return std::nullopt;
  return impl_->simulator.panel_preview(panel_id);
}
} // namespace layerc::editor
