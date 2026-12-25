#include "hid_binding_dialog.hpp"

#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "kit/keyed_list_browser.hpp"
#include "profile_mutations.hpp"
#include "steady_timeout.hpp"
#include "layerc/core/hid.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/fl_draw.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <string_view>

namespace layerc::editor {
namespace {

// Windows reports one plugged device several times.
constexpr auto device_refresh_delay = std::chrono::milliseconds(250);

constexpr char system_warning[] =
    "Keyboard and mouse devices require the advanced "
    "opt-in and are not listed.";
constexpr char replace_warning[] =
    "Replacing only changes the machine-local slot; "
    "the profile binding still has to validate.";
// The reserved status band holds the longest refusal the fields produce, so
// a refusal never grows the dialog around the action row.
constexpr char status_probe[] =
    "Axis threshold must be a whole percent from 0 to 100.";

[[nodiscard]] int longest_word(const char *text) {
  int widest{};
  std::string_view rest = text;
  while (!rest.empty()) {
    const auto space = rest.find(' ');
    std::string_view word = rest.substr(0, space);
    while (!word.empty() && static_cast<unsigned char>(word.front()) <= ' ') word.remove_prefix(1);
    while (!word.empty() && static_cast<unsigned char>(word.back()) <= ' ') word.remove_suffix(1);
    if (!word.empty()) {
      const std::string owned(word);
      int width{};
      int height{};
      fl_measure(owned.c_str(), width, height);
      widest = std::max(widest, width);
    }
    if (space == std::string_view::npos) break;
    rest.remove_prefix(space + 1);
  }
  return widest;
}

class HidBindingDialog final : public kit::DialogWindow {
  class Content final : public Fl_Group, public kit::DialogContent {
  public:
    Content(HidBindingCapture &capture, const AcceptHidBinding &accept,
            const HidBindingAnnouncement &announce)
        : Fl_Group(0, 0, 0, 0), capture_(capture), accept_(accept),
          announce_(announce) {
      const int control = kit::metric(kit::Metric::control_height);
      include_system_ = new kit::CheckBox(
          0, 0, 0, control, "Include keyboard and mouse devices (advanced)");
      include_system_->callback(
          [](Fl_Widget *, void *self) {
            static_cast<Content *>(self)->scan(true);
          },
          this);
      system_note_ = new kit::WrappedText(0, 0, 0, 0, system_warning);
      system_note_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
      include_system_->tooltip(system_warning);
      accessibility::describe_with(*include_system_, *system_note_);
      devices_ = new kit::KeyedListBrowser(0, 0, 0, 0, "Connected devices");
      devices_->align(FL_ALIGN_TOP_LEFT);
      // Device names are untrusted text: render them literally, never as
      // FLTK format sequences.
      devices_->format_char(0);
      devices_->callback(
          [](Fl_Widget *, void *self) {
            static_cast<Content *>(self)->select_device();
          },
          this);
      refresh_ = new Fl_Button(0, 0, 0, control, "Refresh devices");
      refresh_->callback(
          [](Fl_Widget *, void *self) {
            static_cast<Content *>(self)->scan(true);
          },
          this);
      listen_ = new Fl_Button(0, 0, 0, control, "Capture");
      listen_->callback(
          [](Fl_Widget *, void *self) {
            static_cast<Content *>(self)->listen();
          },
          this);
      status_mark_ = new EditorStatusMark(0, 0, 0, 0);
      status_ = new kit::WrappedText(0, 0, 0, 0);
      status_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
      accessibility::describe_with(*listen_, *status_);
      slot_ = new EditorField<Fl_Input>(0, 0, 0, control, "Stable slot (1–32)");
      slot_->align(FL_ALIGN_TOP_LEFT);
      slot_->value("1");
      threshold_ = new EditorField<Fl_Input>(0, 0, 0, control, "Axis threshold (%)");
      threshold_->align(FL_ALIGN_TOP_LEFT);
      hysteresis_ = new EditorField<Fl_Input>(0, 0, 0, control, "Axis hysteresis (%)");
      hysteresis_->align(FL_ALIGN_TOP_LEFT);
      replace_ = new kit::CheckBox(
          0, 0, 0, control, "Allow replacing another device in this slot");
      replace_->tooltip(replace_warning);
      replace_note_ = new kit::WrappedText(0, 0, 0, 0, replace_warning);
      replace_note_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
      accessibility::describe_with(*replace_, *replace_note_);
      end();
    }

    [[nodiscard]] Fl_Group &group() override { return *this; }

    [[nodiscard]] int minimum_width() const override {
      fl_font(FL_HELVETICA, kit::body());
      const int gap = kit::metric(kit::Metric::gap_dialog);
      const int control = kit::metric(kit::Metric::control_height);
      const int indent = kit::metric(kit::Metric::status_glyph) + gap;
      const auto checkbox_width = [control](const char *label) {
        int width{};
        int height{};
        fl_measure(label, width, height);
        return width + control;
      };
      int widest = checkbox_width("Include keyboard and mouse devices (advanced)");
      widest = std::max(widest, checkbox_width("Allow replacing another device in this slot"));
      widest = std::max(widest, longest_word(system_warning));
      widest = std::max(widest, indent + longest_word(replace_warning));
      widest = std::max(widest, longest_word(status_probe));
      widest = std::max(widest, kit::scaled(200));
      widest = std::max(widest, kit::button_width("Refresh devices") + gap +
                                     kit::button_width("Listening..."));
      widest = std::max(widest, longest_word("Stable slot (1–32)") +
                                     longest_word("Axis threshold (%)") +
                                     longest_word("Axis hysteresis (%)") + 2 * gap);
      return widest;
    }

    [[nodiscard]] int height_for(const int width) const override {
      return place(0, 0, width, false);
    }

    void resize(const int x, const int y, const int w, const int h) override {
      Fl_Group::resize(x, y, w, h);
      (void)place(x, y, w, true);
    }

    void scan(const bool speak) {
      refresh_timer_.cancel();
      devices_stale_ = false;
      forget_control();
      list(capture_.scan(include_system_->value() != 0), 0);
      update_controls();
      prompt("Choose a device and press Capture.", speak);
    }

    void devices_changed() { refresh_timer_.start(device_refresh_delay); }

    void forget_control() {
      capture_.stop();
      listening_ = false;
      control_.reset();
      replace_->value(0);
      threshold_->value("");
      hysteresis_->value("");
    }

    void stop_capture() {
      capture_.stop();
      listening_ = false;
    }

    [[nodiscard]] bool accepted() const noexcept { return accepted_; }

    [[nodiscard]] Fl_Box &status_line() { return *status_; }

    void apply() {
      if (!control_ || listening_) return;
      const auto fail = [this](Fl_Widget &field, const char *message) {
        field.take_focus();
        status(StatusKind::failure, message, true);
      };
      core::HidControlBinding binding = *control_;
      const auto slot = parse_count(slot_->value(), 1, 32);
      if (!slot) {
        fail(*slot_, "Stable slot must be a whole number from 1 to 32.");
        return;
      }
      binding.device.stable_slot = static_cast<std::uint16_t>(*slot);
      if (axis()) {
        const auto threshold = parse_count(threshold_->value(), 0, 100);
        const auto hysteresis = parse_count(hysteresis_->value(), 0, 49);
        if (!threshold) {
          fail(*threshold_, "Axis threshold must be a whole percent from 0 to 100.");
          return;
        }
        if (!hysteresis) {
          fail(*hysteresis_, "Axis hysteresis must be a whole percent from 0 to 49.");
          return;
        }
        // Compare whole percentages, then use the profile's normalized values.
        if (*hysteresis > std::min(*threshold, 100U - *threshold)) {
          fail(*hysteresis_, "Axis hysteresis crosses the threshold.");
          return;
        }
        binding.threshold = static_cast<double>(*threshold) / 100.0;
        // Keep an exactly equal percentage boundary valid after conversion.
        binding.hysteresis =
            std::min(static_cast<double>(*hysteresis) / 100.0,
                     std::min(binding.threshold, 1.0 - binding.threshold));
      }
      binding.allow_system_class =
          include_system_->value() != 0 && core::is_system_keyboard_or_mouse(binding.device);
      if (core::is_system_keyboard_or_mouse(binding.device) && !binding.allow_system_class) {
        status(StatusKind::failure,
               "Keyboard and mouse devices require the advanced opt-in.", true);
        include_system_->take_focus();
        return;
      }
      if (auto error = accept_(binding, replace_->value() != 0)) {
        status(StatusKind::failure, *error, true);
        slot_->take_focus();
        return;
      }
      accepted_ = true;
      window()->hide();
    }

    [[nodiscard]] bool axis() const noexcept {
      return control_ &&
             (control_->activation == core::HidActivationMode::axis_positive ||
              control_->activation == core::HidActivationMode::axis_negative);
    }

    Fl_Button *apply_{};

  private:
    void list(std::vector<std::string> names, const std::size_t selected) {
      // Device names need not be unique. Only a rescan replaces this snapshot.
      devices_->clear();
      const auto scan_key = std::to_string(++scan_revision_) + ':';
      for (const auto &name : names)
        devices_->add_row(name, scan_key + std::to_string(devices_->size()));
      if (devices_->size() != 0) devices_->value(static_cast<int>(selected) + 1);
      names_ = std::move(names);
    }

    void prompt(const char *text, const bool speak) {
      status(StatusKind::information,
             devices_->size() == 0
                 ? "No matching devices. Connect a device and press Refresh devices."
                 : text,
             speak);
    }

    // A device came or went. The selection and a finished capture stay while
    // their device does.
    void refresh_devices() {
      devices_stale_ = listening_;
      if (listening_) return;
      const auto selected = devices_->value() > 0
                                ? std::optional(static_cast<std::size_t>(devices_->value() - 1))
                                : std::nullopt;
      auto rows = capture_.rescan(include_system_->value() != 0, selected);
      if (rows.selected == selected && rows.names == names_) return;
      list(std::move(rows.names), rows.selected.value_or(0));
      const bool captured = control_.has_value();
      if (selected && !rows.selected) forget_control();
      update_controls();
      if (selected && rows.selected) return;
      prompt(!selected ? "Choose a device and press Capture."
             : captured ? "The captured device was disconnected. Capture again."
                        : "The selected device was disconnected. Choose a device and press Capture.",
             true);
    }

    void select_device() {
      forget_control();
      if (devices_stale_) devices_changed();
      update_controls();
      status(StatusKind::information, "Press Capture for the selected device.", false);
    }

    void listen() {
      if (listening_ || devices_->value() < 1) return;
      const auto index = static_cast<std::size_t>(devices_->value() - 1);
      forget_control();
      // A capture may report synchronously inside start(); remember that in a
      // member (never a local: later updates arrive after start() returns) so
      // the initial listening state does not overwrite it.
      updated_during_start_ = false;
      starting_ = true;
      const auto error = capture_.start(index, [this](const HidCaptureUpdate &update) {
        if (starting_) updated_during_start_ = true;
        listening_ = update.listening;
        control_ = update.control;
        if (!listening_ && devices_stale_) devices_changed();
        if (axis()) {
          threshold_->value(
              std::to_string(static_cast<int>(std::lround(control_->threshold * 100.0)))
                  .c_str());
          hysteresis_->value(
              std::to_string(static_cast<int>(std::lround(control_->hysteresis * 100.0)))
                  .c_str());
        }
        update_controls();
        const auto kind = control_ ? StatusKind::success
                                   : listening_ ? StatusKind::information : StatusKind::warning;
        status(kind, update.text, true);
      });
      starting_ = false;
      const bool updated = updated_during_start_;
      if (!updated) listening_ = !error;
      update_controls();
      if (error)
        status(StatusKind::failure, *error, true);
      else if (!updated)
        status(StatusKind::information,
               "Leave controls idle first, then move or press one control.", true);
    }

    void update_controls() {
      const bool can_capture = devices_->value() > 0 && !listening_;
      const bool is_axis = axis();
      const auto set_active = [](Fl_Widget &widget, const bool on) {
        if (on)
          widget.activate();
        else
          widget.deactivate();
      };
      listen_->label(listening_ ? "Listening..." : "Capture");
      set_active(*listen_, can_capture);
      accessibility::set_tooltip(*listen_, can_capture ? ""
                                           : listening_ ? "Waiting for one control; cancel to stop."
                                                        : "Capture a control first.");
      set_active(*slot_, control_.has_value());
      set_active(*threshold_, is_axis);
      set_active(*hysteresis_, is_axis);
      set_active(*replace_, control_.has_value());
      if (apply_) {
        set_active(*apply_, control_.has_value());
        refresh_primary_button(*apply_);
        accessibility::set_tooltip(*apply_, control_ ? "" : "Capture a control first.");
      }
      slot_->redraw();
      threshold_->redraw();
      hysteresis_->redraw();
      replace_->redraw();
      listen_->redraw();
    }

    void status(const StatusKind kind, const std::string &message, const bool speak) {
      status_mark_->kind(kind);
      status_->copy_label(message.c_str());
      status_->redraw();
      status_mark_->redraw();
      if (speak && announce_) announce_(status_, message);
    }

    [[nodiscard]] int place(const int x, const int y, const int w, const bool apply) const {
      fl_font(FL_HELVETICA, kit::body());
      const int line = fl_height(), caption = kit::caption_height();
      if (apply)
        for (Fl_Widget *field : std::initializer_list<Fl_Widget *>{devices_, slot_, threshold_, hysteresis_})
          kit::caption_above(*field);
      const int gap = kit::metric(kit::Metric::gap_dialog);
      const int control = kit::metric(kit::Metric::control_height);
      const int glyph = kit::metric(kit::Metric::status_glyph);
      const int indent = glyph + gap;
      const int browser_h = kit::scaled(96);
      const auto put = [apply](Fl_Widget *widget, const int px, const int py, const int pw,
                               const int ph) {
        if (apply) widget->resize(px, py, pw, ph);
      };
      int cy = y;
      put(include_system_, x, cy, w, control);
      cy += control + gap;
      const int note_h = kit::wrapped_height(system_warning, w - indent);
      put(system_note_, x + indent, cy, w - indent, note_h);
      cy += note_h + gap;
      put(devices_, x, cy + caption, w, browser_h);
      cy += caption + browser_h + gap;
      const int refresh_w = kit::button_width("Refresh devices");
      const char *listen_label = listen_->label() ? listen_->label() : "Capture";
      put(refresh_, x, cy, refresh_w, control);
      put(listen_, x + refresh_w + gap, cy, kit::button_width(listen_label), control);
      cy += control + gap;
      const int status_w = w - indent;
      const int status_h = std::max(glyph, std::max(2 * line,
                                       kit::wrapped_height(status_probe, status_w)));
      put(status_mark_, x, cy, glyph, status_h);
      put(status_, x + indent, cy, status_w, status_h);
      cy += status_h + gap;
      const int field_w = (w - 2 * gap) / 3;
      put(slot_, x, cy + caption, field_w, control);
      put(threshold_, x + field_w + gap, cy + caption, field_w, control);
      put(hysteresis_, x + 2 * (field_w + gap), cy + caption, field_w, control);
      cy += caption + control + gap;
      put(replace_, x, cy, w, control);
      cy += control + gap;
      const int replace_h = kit::wrapped_height(replace_warning, w - indent);
      put(replace_note_, x + indent, cy, w - indent, replace_h);
      cy += replace_h;
      return cy - y;
    }

    HidBindingCapture &capture_;
    AcceptHidBinding accept_;
    HidBindingAnnouncement announce_;
    kit::CheckBox *include_system_{};
    Fl_Box *system_note_{};
    kit::KeyedListBrowser *devices_{};
    std::size_t scan_revision_{};
    std::vector<std::string> names_;
    SteadyTimeout refresh_timer_{[this] { refresh_devices(); }};
    bool devices_stale_{};
    Fl_Button *refresh_{};
    Fl_Button *listen_{};
    EditorStatusMark *status_mark_{};
    Fl_Box *status_{};
    EditorField<Fl_Input> *slot_{};
    EditorField<Fl_Input> *threshold_{};
    EditorField<Fl_Input> *hysteresis_{};
    kit::CheckBox *replace_{};
    Fl_Box *replace_note_{};
    std::optional<core::HidControlBinding> control_;
    bool listening_{};
    bool starting_{};
    bool updated_during_start_{};
    bool accepted_{};
  };

public:
  HidBindingDialog(HidBindingCapture &capture, const AcceptHidBinding &accept,
                   const HidBindingAnnouncement &announce, Fl_Window *owner)
      : kit::DialogWindow(1, 1, "Capture HID binding"), capture_(capture) {
    begin();
    content_ = new Content(capture, accept, announce);
    auto &buttons = *new kit::ButtonRow;
    const int control = kit::metric(kit::Metric::control_height);
    save_ = new Fl_Button(0, 0, 0, control, "Use binding");
    auto *cancel = new Fl_Button(0, 0, 0, control, "Cancel");
    // The closing primary comes first, then Cancel (DesignSystem.md,
    // Dialogs: the same OK / Cancel order at the right in every dialog).
    buttons.action(*save_);
    buttons.action(*cancel);
    buttons.end();
    primary_button(*save_);
    dialog_actions(*save_, *cancel);
    accessibility::describe_with(*save_, content_->status_line());
    save_->callback(
        [](Fl_Widget *, void *self) {
          static_cast<HidBindingDialog *>(self)->content_->apply();
        },
        this);
    cancel->callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
    content_->apply_ = save_;
    callback(
        [](Fl_Widget *, void *self) {
          static_cast<HidBindingDialog *>(self)->hide();
        },
        this);
    end();
    set_modal();
    if (owner != nullptr) {
      screen_num(owner->screen_num());
      position(owner->x(), owner->y());
    }
    frame_ = std::make_unique<kit::DialogFrame>(*this, *content_, buttons, 620, 0,
                                                kit::DialogSizing::fixed);
    if (owner != nullptr)
      position(owner->x() + (owner->w() - w()) / 2, owner->y() + (owner->h() - h()) / 2);
    frame_->place();
    apply_editor_window_appearance(*this);
    content_->scan(false);
  }

  ~HidBindingDialog() override {
    capture_.stop();
    capture_.watch({});
  }

  void watch_devices() {
    capture_.watch([this] { content_->devices_changed(); });
  }

  void hide() override {
    content_->stop_capture();
    Fl_Double_Window::hide();
  }

  [[nodiscard]] bool accepted() const noexcept { return content_->accepted(); }

  void refit() { frame_->refit(); }

private:
  HidBindingCapture &capture_;
  Content *content_{};
  Fl_Button *save_{};
  std::unique_ptr<kit::DialogFrame> frame_;
};

} // namespace

} // namespace layerc::editor

namespace layerc::editor {

bool capture_hid_binding(HidBindingCapture &capture, const EditorAppearance &appearance,
                         Fl_Window *owner, const AcceptHidBinding &accept,
                         const HidBindingAnnouncement &announce) {
  HidBindingDialog dialog(capture, accept, announce, owner);
  apply_editor_appearance(appearance, dialog);
  dialog.show();
  dialog.refit();
  dialog.watch_devices();
  while (dialog.shown()) Fl::wait();
  return dialog.accepted();
}

} // namespace layerc::editor
