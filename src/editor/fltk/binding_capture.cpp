#include "binding_capture.hpp"

#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "automation_simple.hpp"
#include "editor_accessibility.hpp"
#include "editor_scroll.hpp"
#include "editor_style.hpp"
#include "kit/layout.hpp"
#include "literal_text.hpp"
#include "platform/services.hpp"
#include "profile_mutations.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <cmath>
#include <span>
#include <string_view>

namespace layerc::editor {
namespace {
namespace core = layerc::core;

constexpr auto wrapped = FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP | FL_ALIGN_CLIP;
constexpr const char *instruction =
    "Focus this dialog and press the chord, click in the area below, or press gamepad "
    "buttons. Escape cancels. Use chord replaces this cooldown's bindings from the same "
    "kind of device (keyboard and mouse, or gamepad) and keeps the others.";
constexpr const char *rule_instruction =
    "Focus this dialog and press a key, click in the area below, or press a gamepad button. "
    "Escape cancels. Use input replaces the input this rule waits for. A rule takes one input, "
    "so only the last one you press is kept.";
constexpr const char *key_refusal =
    "This key's physical position is unavailable; no token was guessed. Press a key "
    "LayerC can identify, or press Escape to cancel.";
constexpr const char *pointer_refusal =
    "That pointer button has no LayerC mouse code; nothing was recorded. Click a mouse "
    "button in the capture area, or press Escape to cancel.";
constexpr const char *wheel_refusal =
    "Horizontal scrolling has no LayerC mouse code; nothing was recorded. Turn the wheel "
    "vertically in the capture area, or press Escape to cancel.";
constexpr int preferred_width = 560;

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

// The gamepad and HID notes in the form subtext ink, like Form::hint lines.
class CaptureNote final : public Fl_Box, public PaintedTextSource {
public:
  using Fl_Box::Fl_Box;
  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    return kit::form_hint_painted_text;
  }

private:
  void draw() override {
    const auto ink = fixed_ink(current_editor_tokens(), painted_text().front().ink);
    labelcolor(fl_rgb_color(static_cast<uchar>(ink >> 16U), static_cast<uchar>(ink >> 8U),
                            static_cast<uchar>(ink)));
    draw_box();
    draw_label(x(), y(), w(), h());
  }
};

// A platform can suppress FLTK's translated text events, even when they
// would otherwise activate a button before reaching the dialog.
class CaptureButton final : public Fl_Button {
public:
  CaptureButton(int w, const char *label, FocusedBindingEvents &capture)
      : Fl_Button(0, 0, w, kit::metric(kit::Metric::control_height), label), capture_(capture) {}
  int handle(int event) override {
    if ((event == FL_KEYDOWN || event == FL_SHORTCUT) &&
        capture_.keyboard_token().kind == FocusedKeyResult::Kind::ignore)
      return 1;
    return Fl_Button::handle(event);
  }

private:
  FocusedBindingEvents &capture_;
};

class CaptureWindow;

// Mouse buttons and the vertical wheel are read only from presses on this
// pad, so the dialog's own buttons stay usable.
class CaptureMousePad final : public EditorField<Fl_Box> {
public:
  CaptureMousePad(int w, int h, CaptureWindow &owner);
  int handle(int event) override;

private:
  CaptureWindow &owner_;
};

// Measured kit dialog for focused binding capture. Every key stays
// capturable, Enter included, so this dialog deliberately has no default
// button and no '&' access keys: "Use chord" carries only the visual primary
// styling, and Escape reaches FocusedBindingEvents like every other key.
class CaptureWindow final : public Fl_Double_Window {
public:
  CaptureWindow(Fl_Window *owner, EditorAccessibility *a11y, BindingCapturePurpose purpose);
  int handle(int event) override;
  void open();
  void record(const core::InputToken &token);
  void show_status(const std::string &text);
  void refuse(const std::string &text);
  void show_gamepad(const std::string &text);
  void reset();

  Fl_Button *use_chord{};
  core::InputChord chord;
  bool accepted{};

private:
  void keep_last(const core::InputToken &token);

  struct Content;
  BindingCapturePurpose purpose_;
  Content *content_{};
  CaptureMousePad *pad_{};
  EditorAccessibility *a11y_{};
  std::optional<kit::DialogFrame> frame_;

public:
  // Declared last so it is released before the widgets it updates.
  FocusedBindingEvents capture;
};

struct CaptureWindow::Content final : Fl_Group, kit::DialogContent {
  Content(CaptureWindow &owner, const char *text) : Fl_Group(0, 0, 0, 0), instruction_(text) {
    status_ = new kit::WrappedText(0, 0, 0, 0);
    status_->align(wrapped);
    mark_ = new EditorStatusMark(0, 0, 0, 0);
    mark_->hide();
    const int control = kit::metric(kit::Metric::control_height);
    pad_ = new CaptureMousePad(0, 2 * control, owner);
    gamepad_ = new CaptureNote(0, 0, 0, 0);
    gamepad_->align(wrapped);
    hid_ = new CaptureNote(0, 0, 0, 0);
    hid_->align(wrapped);
    hid_text_ = std::string(focused_binding_hid_note());
    literal_label(*hid_, review_text(hid_text_));
    end();
    set_status(instruction_, false);
  }

  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override {
    fl_font(FL_HELVETICA, kit::body());
    int width = longest_word(status_text_);
    if (mark_->visible())
      width += kit::metric(kit::Metric::status_glyph) + kit::metric(kit::Metric::gap_dialog);
    width =
        std::max(width, longest_word("Mouse capture area: click a button or turn the wheel here"));
    width = std::max(width, longest_word(gamepad_text_));
    width = std::max(width, longest_word(hid_text_));
    return width;
  }
  [[nodiscard]] int height_for(int width) const override { return place(0, 0, width, false); }
  void resize(int x, int y, int w, int h) override {
    Fl_Widget::resize(x, y, w, h);
    (void)place(x, y, w, true);
  }

  [[nodiscard]] CaptureMousePad &pad() const { return *pad_; }
  [[nodiscard]] Fl_Box &status() const { return *status_; }
  [[nodiscard]] const std::string &status_text() const { return status_text_; }
  void set_status(const std::string &text, bool failed) {
    status_text_ = text;
    literal_label(*status_, text);
    if (failed) {
      mark_->kind(StatusKind::failure);
      mark_->show();
    } else {
      mark_->hide();
    }
  }
  void set_gamepad(const std::string &text) {
    gamepad_text_ = text;
    literal_label(*gamepad_, review_text(gamepad_text_));
  }

private:
  int place(int x, int y, int w, bool layout) const {
    const int gap = kit::metric(kit::Metric::gap_dialog);
    const int control = kit::metric(kit::Metric::control_height);
    int top = y;
    const auto size = [&](Fl_Widget &widget, int left, int width, int height) {
      if (!layout) return;
      widget.labelsize(kit::body());
      widget.resize(x + left, top, width, height);
    };
    // The band never shrinks below the instruction height, measured with the
    // mark column reserved, so recording or clearing a chord cannot move the
    // pad and buttons under the pointer; it grows only for longer statuses.
    const int status_left = kit::metric(kit::Metric::status_glyph) + gap;
    const int band_height = std::max(kit::wrapped_height(instruction_, w - status_left),
                                     kit::wrapped_height(status_text_.c_str(), w - status_left));
    if (mark_->visible()) {
      size(*mark_, 0, kit::metric(kit::Metric::status_glyph), band_height);
      size(*status_, status_left, w - status_left, band_height);
    } else {
      size(*status_, 0, w, band_height);
    }
    top += band_height;
    top += gap;
    // At least two control rows, so a click or wheel turn has a real target.
    const int pad_height = 2 * control + gap;
    size(*pad_, 0, w, pad_height);
    top += pad_height + gap;
    const int gamepad_height =
        kit::wrapped_height(gamepad_text_.empty() ? " " : gamepad_text_.c_str(), w);
    size(*gamepad_, 0, w, gamepad_height);
    top += gamepad_height + gap;
    const int hid_height = kit::wrapped_height(hid_text_.c_str(), w);
    size(*hid_, 0, w, hid_height);
    top += hid_height;
    return top - y;
  }

  const char *instruction_;
  Fl_Box *status_{};
  EditorStatusMark *mark_{};
  CaptureMousePad *pad_{};
  CaptureNote *gamepad_{};
  CaptureNote *hid_{};
  std::string status_text_;
  std::string gamepad_text_;
  std::string hid_text_;
};

CaptureMousePad::CaptureMousePad(int w, int h, CaptureWindow &owner)
    : EditorField(FL_DOWN_BOX, 0, 0, w, h,
                  "Mouse capture area: click a button or turn the wheel here"),
      owner_(owner) {
  align(FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
}

int CaptureMousePad::handle(const int event) {
  // Let the capture area take initial focus instead of Clear, where a
  // physical Space would activate the button before reaching the dialog.
  if (event == FL_FOCUS) {
    redraw();
    return 1;
  }
  if ((event == FL_PUSH || event == FL_MOUSEWHEEL) &&
      !owner_.capture.mouse_input_inside(x(), y(), w(), h()))
    return 0;
  if (event == FL_PUSH) {
    take_focus();
    const auto token = owner_.capture.mouse_button_token();
    if (token)
      owner_.record(*token);
    else
      owner_.refuse(pointer_refusal);
    return 1;
  }
  if (event == FL_MOUSEWHEEL) {
    const auto token = owner_.capture.mouse_wheel_token();
    if (token)
      owner_.record(*token);
    else
      owner_.refuse(wheel_refusal);
    return 1;
  }
  return EditorField::handle(event);
}

CaptureWindow::CaptureWindow(Fl_Window *owner, EditorAccessibility *a11y,
                             const BindingCapturePurpose purpose)
    : Fl_Double_Window(1, 1,
                       purpose == BindingCapturePurpose::rule_input ? "Capture rule input"
                                                                    : "Capture focused binding"),
      purpose_(purpose), a11y_(a11y),
      capture({[this](const core::InputToken &token) { record(token); },
               [this](const std::string &text) { show_status(text); },
               [this](const std::string &text) { show_gamepad(text); },
               [this] { return shown() != 0; }}) {
  const bool for_rule = purpose_ == BindingCapturePurpose::rule_input;
  content_ = new Content(*this, for_rule ? rule_instruction : instruction);
  pad_ = &content_->pad();
  auto &buttons = *new kit::ButtonRow;
  auto *clear = new CaptureButton(0, "Clear", capture);
  use_chord = new CaptureButton(0, for_rule ? "Use input" : "Use chord", capture);
  auto *cancel = new CaptureButton(0, "Cancel", capture);
  buttons.leading(*clear);
  buttons.action(*use_chord);
  buttons.action(*cancel);
  buttons.end();
  end();
  clear->callback([](Fl_Widget *, void *self) { static_cast<CaptureWindow *>(self)->reset(); },
                  this);
  cancel->callback([](Fl_Widget *button, void *) { button->window()->hide(); });
  use_chord->callback(
      [](Fl_Widget *, void *self) {
        auto &window = *static_cast<CaptureWindow *>(self);
        window.accepted = true;
        window.hide();
      },
      this);
  use_chord->deactivate();
  // The kept input, or why there is none, is what the button would use.
  if (for_rule) accessibility::describe_with(*use_chord, content_->status());
  // Visual primary only: dialog_actions would bind Enter to this button and
  // steal keys the capture must see, so it is deliberately not used here.
  primary_button(*use_chord);
  callback([](Fl_Widget *window, void *) { window->hide(); });
  set_modal();
  if (owner) {
    screen_num(owner->screen_num());
    position(owner->x(), owner->y());
  }
  frame_.emplace(*this, *content_, buttons, preferred_width, 0, kit::DialogSizing::fixed);
  if (owner) position(owner->x() + (owner->w() - w()) / 2, owner->y() + (owner->h() - h()) / 2);
  frame_->place();
  apply_editor_window_appearance(*this);
}

void CaptureWindow::open() {
  show();
  frame_->refit();
  pad_->take_focus();
}

int CaptureWindow::handle(int event) {
  if (event == FL_KEYDOWN || event == FL_SHORTCUT) {
    const auto key = capture.keyboard_token();
    switch (key.kind) {
    case FocusedKeyResult::Kind::unhandled:
      return Fl_Double_Window::handle(event);
    case FocusedKeyResult::Kind::ignore:
      return 1;
    case FocusedKeyResult::Kind::cancel:
      hide();
      return 1;
    case FocusedKeyResult::Kind::key:
      if (key.token)
        record(*key.token);
      else
        refuse(key_refusal);
      return 1;
    }
  }
  return Fl_Double_Window::handle(event);
}

// Says which input stays and which do not before anything is confirmed.
void CaptureWindow::keep_last(const core::InputToken &token) {
  constexpr std::size_t shown = 3; // enough for a chord; the text stays short
  const auto name = token_label(token, {});
  if (!input_source_token(core::input_source_id(token))) {
    chord.tokens.clear();
    use_chord->deactivate();
    refuse("A rule cannot wait for " + name +
           ", because LayerC has no name for it in a rule. Press another input.");
    return;
  }
  std::erase(chord.tokens, token);
  if (chord.tokens.size() >= shown) chord.tokens.erase(chord.tokens.begin());
  std::string text = "Keeps " + name + ".";
  if (!chord.tokens.empty())
    text += " Not kept, because a rule takes one input: " + chord_label(chord, {}) + ".";
  chord.tokens.push_back(token);
  content_->set_status(review_text(text), false);
  frame_->refit();
  use_chord->activate();
  if (a11y_) a11y_->announce(&content_->status(), content_->status_text());
}

void CaptureWindow::record(const core::InputToken &token) {
  if (purpose_ == BindingCapturePurpose::rule_input) {
    // A held key repeats; it is the same press.
    if (chord.tokens.empty() || chord.tokens.back() != token) keep_last(token);
    return;
  }
  if (std::ranges::find(chord.tokens, token) == chord.tokens.end()) chord.tokens.push_back(token);
  content_->set_status(review_text("Captured: " + chord_label(chord, {})), false);
  frame_->refit();
  use_chord->activate();
}

void CaptureWindow::show_status(const std::string &text) {
  content_->set_status(review_text(text), false);
  frame_->refit();
}

void CaptureWindow::refuse(const std::string &text) {
  content_->set_status(review_text(text), true);
  frame_->refit();
  if (auto *scroll = dynamic_cast<EditorScroll *>(content_->group().parent()))
    scroll->reveal(content_->status());
  redraw();
  if (a11y_) a11y_->announce(&content_->status(), content_->status_text());
}

void CaptureWindow::reset() {
  chord.tokens.clear();
  use_chord->deactivate();
  content_->set_status(purpose_ == BindingCapturePurpose::rule_input
                           ? "Cleared. Press the input again."
                           : "Cleared. Press the chord again.",
                       false);
  frame_->refit();
}

void CaptureWindow::show_gamepad(const std::string &text) {
  content_->set_gamepad(text);
  frame_->refit();
}

} // namespace

void binding_capture_record_gallery_key(Fl_Window &window, const core::InputToken token) {
  if (auto *dialog = dynamic_cast<CaptureWindow *>(&window)) dialog->record(token);
}

void binding_capture_refuse_gallery_pointer(Fl_Window &window) {
  if (auto *dialog = dynamic_cast<CaptureWindow *>(&window)) dialog->refuse(pointer_refusal);
}

std::optional<core::InputChord> capture_focused_binding(Fl_Window *owner, EditorAccessibility *a11y,
                                                        const BindingCapturePurpose purpose) {
  CaptureWindow dialog(owner, a11y, purpose);
  dialog.open();
  dialog.capture.start();
  while (dialog.shown()) Fl::wait();
  dialog.capture.stop();
  if (!dialog.accepted || dialog.chord.tokens.empty()) return std::nullopt;
  if (purpose == BindingCapturePurpose::rule_input)
    return core::InputChord{{dialog.chord.tokens.back()}};
  return dialog.chord;
}
} // namespace layerc::editor
