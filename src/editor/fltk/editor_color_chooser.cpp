#include "editor_color_chooser.hpp"

#include "accessible_widgets.hpp"
#include "appearance_floor.hpp"
#include "appearance_window.hpp"
#include "editor_color.hpp"
#include "editor_palette.hpp"
#include "editor_style.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "kit/number_field.hpp"
#include "kit/status.hpp"
#include "overlay_contrast.hpp"
#include "profile_mutations.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace layerc::editor {
namespace {
using kit::Metric;
using kit::metric;
constexpr int columns = 8;
constexpr int count = static_cast<int>(color_palette.size());
constexpr int rows = count / columns;
static_assert(count % columns == 0);
constexpr std::array field_names{"&Red", "&Green", "&Blue", "He&x"};
constexpr char custom_hint[] = "0 to 255 each, or #RRGGBB. Up and Down step a value.";
constexpr Fl_Align wrapped_left =
    FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_WRAP | FL_ALIGN_CLIP;

struct CheckLine {
  StatusKind kind;
  std::string text;
};

std::vector<CheckLine> check_lines(std::vector<ColorCheck> checks) {
  std::stable_sort(checks.begin(), checks.end(),
                   [](const ColorCheck &left, const ColorCheck &right) {
                     return left.ratio / left.minimum < right.ratio / right.minimum;
                   });
  std::vector<CheckLine> lines;
  for (const auto &check : checks) {
    const bool below = check.ratio < check.minimum;
    auto line = check.partner + " " + contrast_ratio_label(check.ratio) + " needs " +
                contrast_floor_label(check.minimum);
    if (below && check.required) line += ". Appearance won't save it.";
    lines.push_back({below ? StatusKind::warning : StatusKind::success, std::move(line)});
  }
  return lines;
}

void append_description(std::string &description, std::string_view text) {
  if (!description.empty()) {
    if (description.back() != '.') description += '.';
    description += ' ';
  }
  description += text;
}

class Palette final : public Fl_Group {
  class Swatch final : public Fl_Button {
  public:
    Swatch(Palette &group, int index)
        : Fl_Button(0, 0, 0, metric(Metric::palette_swatch_height)), group_(group), index_(index) {
      type(FL_RADIO_BUTTON);
      const auto &color = color_palette[static_cast<std::size_t>(index_)];
      accessibility::set_accessible_name(
          *this, std::string(color.name) + " " + format_rgb(color.value) + ", " +
                     std::to_string(index_ + 1) + " of " + std::to_string(count));
      callback([](Fl_Widget *widget, void *) {
        auto &self = *static_cast<Swatch *>(widget);
        self.group_.choose(self.index_);
      });
    }

    int handle(int event) override {
      if (event == FL_KEYDOWN && Fl::focus() == this &&
          !Fl::event_state(FL_SHIFT | FL_CTRL | FL_ALT | FL_META)) {
        int next = index_;
        switch (Fl::event_key()) {
        case FL_Left:
          --next;
          break;
        case FL_Right:
          ++next;
          break;
        case FL_Up:
          next -= columns;
          break;
        case FL_Down:
          next += columns;
          break;
        case FL_Home:
          next = 0;
          break;
        case FL_End:
          next = count - 1;
          break;
        default:
          return Fl_Button::handle(event);
        }
        if (next >= 0 && next < count && next != index_) group_.choose(next);
        return 1;
      }
      return Fl_Button::handle(event);
    }

  private:
    void draw() override {
      const auto ink = current_editor_tokens();
      const EditorBounds chip{x(), y(), w(), h()};
      const auto rgb = color_palette[static_cast<std::size_t>(index_)].value;
      kit::paint_control_box(chip, rgb, ink.border);
      const int edge = metric(Metric::outline);
      if (value()) {
        const int outer = edge + metric(Metric::focus_width);
        kit::paint_focus_ring({x() - outer, y() - outer, w() + 2 * outer, h() + 2 * outer},
                              ink.accent);
      }
      if (Fl::focus() == this && visible_focus() && Fl::visible_focus()) {
        // On an authored chip the ring is surrounded by the sample color,
        // not chrome. Switch to the sample's contrasting ink when needed.
        const auto focus = rgb_contrast_ratio(ink.accent, rgb) >= overlay_mark_minimum
                               ? ink.accent
                               : rgb_on_accent(rgb);
        kit::paint_focus_ring({x() + edge, y() + edge, w() - 2 * edge, h() - 2 * edge}, focus);
      }
    }

    Palette &group_;
    int index_;
  };

public:
  explicit Palette(const ColorChoice &choice, std::function<void(std::uint32_t)> chosen)
      : Fl_Group(0, 0, 0, 0), chosen_(std::move(chosen)) {
    accessibility::set_accessible_name(*this, "Palette");
    for (int i = 0; i < count; ++i) {
      const auto index = static_cast<std::size_t>(i);
      auto *swatch = swatches_[index] = new Swatch(*this, i);
      std::string description;
      for (const auto &line : check_lines(choice.preview(color_palette[index].value).checks))
        append_description(description, line.text);
      accessibility::set_accessible_description(*swatch, std::move(description));
    }
    end();
  }

  void select(std::uint32_t color) {
    for (int i = 0; i < count; ++i) {
      const auto index = static_cast<std::size_t>(i);
      const bool selected = color_palette[index].value == color;
      if (selected) active_ = i;
      swatches_[index]->value(selected);
      swatches_[index]->redraw();
    }
    // Clear the old selection ring, which lies outside the button's box.
    if (auto *owner = window()) owner->redraw();
  }

  int handle(int event) override {
    if (event == FL_FOCUS) return swatches_[static_cast<std::size_t>(active_)]->take_focus();
    if (event == FL_KEYDOWN && Fl::event_key() == FL_Tab) return 0;
    return Fl_Group::handle(event);
  }

  static int width() {
    return columns * metric(Metric::palette_swatch_width) +
           (columns - 1) * metric(Metric::palette_swatch_gap) + 2 * padding();
  }

  static int height() {
    return rows * metric(Metric::palette_swatch_height) +
           (rows - 1) * metric(Metric::palette_swatch_gap) + 2 * padding();
  }

  void resize(int x, int y, int w, int h) override {
    Fl_Widget::resize(x, y, w, h);
    const int chip_w = metric(Metric::palette_swatch_width);
    const int chip_h = metric(Metric::palette_swatch_height);
    const int gap = metric(Metric::palette_swatch_gap);
    const int edge = padding();
    for (int i = 0; i < count; ++i)
      swatches_[static_cast<std::size_t>(i)]->resize(x + edge + i % columns * (chip_w + gap),
                                                     y + edge + i / columns * (chip_h + gap),
                                                     chip_w, chip_h);
  }

private:
  static int padding() { return metric(Metric::outline) + metric(Metric::focus_width); }

  void choose(int index) {
    active_ = index;
    chosen_(color_palette[static_cast<std::size_t>(index)].value);
    auto &swatch = *swatches_[static_cast<std::size_t>(index)];
    swatch.take_focus();
    redraw();
  }

  std::function<void(std::uint32_t)> chosen_;
  std::array<Swatch *, color_palette.size()> swatches_{};
  int active_{};
};

class InkLabel final : public Fl_Box {
public:
  InkLabel(const char *label, FixedInk ink) : Fl_Box(0, 0, 0, 0, label), ink_(ink) {
    align(wrapped_left);
  }

private:
  void draw() override {
    fl_font(labelfont(), kit::body());
    fl_color(kit::fl_of(fixed_ink(current_editor_tokens(), ink_)));
    fl_draw(label(), x(), y(), w(), h(), wrapped_left, nullptr, 0);
  }
  FixedInk ink_;
};

class Sample final : public Fl_Box {
public:
  explicit Sample(std::string name) : Fl_Box(0, 0, 0, 0), name_(std::move(name)) {}

  void set(ColorSample sample) {
    sample_ = std::move(sample);
    copy_label(name_.c_str());
    std::string description =
        sample_.text_label.empty() ? sample_.note : "Text " + format_rgb(sample_.text);
    if (!description.empty()) description += ", ";
    description += "fill " + format_rgb(sample_.fill);
    if (sample_.border) description += ", border " + format_rgb(*sample_.border);
    accessibility::set_accessible_description(*this, std::move(description));
    redraw();
  }

private:
  void draw() override {
    kit::paint_control_box({x(), y(), w(), h()}, sample_.fill,
                           sample_.border.value_or(current_editor_tokens().border));
    fl_color(kit::fl_of(sample_.text));
    fl_font(FL_HELVETICA, kit::body());
    const int pad = metric(Metric::gap_dialog);
    fl_draw(sample_.text_label.c_str(), x() + pad, y(), w() - 2 * pad, h(),
            FL_ALIGN_INSIDE | FL_ALIGN_CLIP, nullptr, 0);
  }

  std::string name_;
  ColorSample sample_{};
};

class ContrastLine final : public Fl_Box {
public:
  ContrastLine() : Fl_Box(0, 0, 0, 0) { align(wrapped_left); }

  void set(const CheckLine &line) {
    kind_ = line.kind;
    copy_label(line.text.c_str());
    show();
  }
  static int inset() { return metric(Metric::status_glyph) + metric(Metric::gap_dialog); }

private:
  void draw() override {
    kit::paint_status_glyph(kind_, x(),
                            y() + (fl_height_for_body() - metric(Metric::status_glyph)) / 2);
    fl_color(kit::fl_of(kit::control_ink(EditorRole::window, kit::rgb_of(window()->color())).text));
    fl_draw(label(), x() + inset(), y(), w() - inset(), h(), wrapped_left, nullptr, 0);
  }
  static int fl_height_for_body() {
    fl_font(FL_HELVETICA, kit::body());
    return fl_height();
  }

  StatusKind kind_{StatusKind::none};
};

class ColorFields final : public Fl_Group, public kit::DialogContent {
public:
  ColorFields(const ColorChoice &choice, std::function<void()> refresh)
      : Fl_Group(0, 0, 0, 0), choice_(choice), refresh_(std::move(refresh)),
        candidate_(choice.initial) {
    target_ = heading(choice_.target.c_str());
    location_ = new InkLabel(nullptr, FixedInk::secondary);
    location_->copy_label(choice_.location.c_str());
    palette_ = new Palette(choice_, [this](std::uint32_t color) { update(color, nullptr); });
    auto *fields = new Fl_Group(0, 0, 0, 0);
    field_group_ = fields;
    for (std::size_t i = 0; i < channels_.size(); ++i)
      channels_[i] = new kit::NumberField(0, 0, 0, nullptr, {0, 255, 1, 0}, custom_hint);
    hex_ = new HintedInput(0, 0, 0, metric(Metric::control_height));
    hex_->hint("#RRGGBB");
    hex_->textfont(FL_COURIER);
    for (std::size_t i = 0; i < labels_.size(); ++i) {
      auto &field = input(i);
      labels_[i] = new kit::RowLabel(field_names[i], field);
      fields->insert(*labels_[i], &field);
      field.when(FL_WHEN_CHANGED);
      field.callback(
          [](Fl_Widget *widget, void *data) {
            static_cast<ColorFields *>(data)->edit(*static_cast<Fl_Input *>(widget));
          },
          this);
    }
    fields->end();
    hint_ = new InkLabel(custom_hint, FixedInk::subtext);
    current_title_ = heading("Current");
    next_title_ = heading("New");
    current_ = new Sample("Current");
    current_->set(choice_.preview(candidate_).sample);
    next_ = new Sample("New");
    messages_ = new Fl_Group(0, 0, 0, 0);
    messages_->end();
    end();
    update(candidate_, nullptr, false);
  }

  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override {
    const int samples = 2 * metric(Metric::color_sample_width) + metric(Metric::gap_main);
    return std::max(
        {Palette::width(), samples, column_width(0) + metric(Metric::gap_main) + column_width(1)});
  }
  [[nodiscard]] int height_for(int width) const override { return layout(x(), y(), width, false); }
  void resize(int x, int y, int w, int h) override {
    Fl_Widget::resize(x, y, w, h);
    (void)layout(x, y, w, true);
  }

  [[nodiscard]] bool valid() const noexcept { return error_.empty(); }
  [[nodiscard]] std::uint32_t candidate() const noexcept { return candidate_; }
  void focus_palette() { palette_->take_focus(); }

private:
  static Fl_Box *heading(const char *text) {
    auto *label = new Fl_Box(0, 0, 0, 0);
    label->copy_label(text);
    label->align(FL_ALIGN_INSIDE | FL_ALIGN_LEFT | FL_ALIGN_CLIP);
    label->labelfont(FL_HELVETICA_BOLD);
    return label;
  }
  Fl_Input &input(std::size_t i) const {
    return i < channels_.size() ? static_cast<Fl_Input &>(*channels_[i]) : *hex_;
  }

  int label_width(std::size_t column) const {
    return std::max(kit::text_width(field_names[column]),
                    kit::text_width(field_names[column + 2])) +
           metric(Metric::gap_dialog);
  }

  int column_width(std::size_t column) const {
    return label_width(column) +
           metric(column ? Metric::color_hex_width : Metric::color_channel_width);
  }

  int layout(int x, int y, int width, bool place) const {
    int top = y;
    const int line = kit::wrapped_height("Ag", width);
    const int gap = metric(Metric::gap_dialog), section = metric(Metric::section_gap);
    const auto row = [&](Fl_Widget &widget, int height, int inset = 0) {
      if (place) {
        widget.labelsize(kit::body());
        widget.resize(x + inset, top, width - inset, height);
      }
      top += height;
    };
    row(*target_, line);
    if (!choice_.location.empty()) row(*location_, kit::wrapped_height(location_->label(), width));
    top += section;
    row(*palette_, Palette::height());
    top += section;
    const int h = metric(Metric::control_height), pitch = metric(Metric::row_pitch);
    const int second = column_width(0) + metric(Metric::gap_main);
    if (place) {
      field_group_->resize(x, top, width, pitch + h);
      for (std::size_t i = 0; i < labels_.size(); ++i) {
        const auto column = i % 2;
        const int left = x + (column ? second : 0);
        const int label = label_width(column);
        const int field_top = top + (i >= 2 ? pitch : 0);
        labels_[i]->labelsize(kit::body());
        labels_[i]->resize(left, field_top, label, h);
        auto &field = input(i);
        field.textsize(kit::body());
        field.resize(left + label, field_top,
                     metric(i == 3 ? Metric::color_hex_width : Metric::color_channel_width), h);
      }
    }
    top += pitch + h + gap;
    row(*hint_, kit::wrapped_height(custom_hint, width - label_width(0)), label_width(0));
    top += section;
    const int sample_w = metric(Metric::color_sample_width);
    const int sample_h = metric(Metric::color_sample_height);
    if (place) {
      const int right = x + sample_w + metric(Metric::gap_main);
      current_title_->labelsize(kit::body());
      next_title_->labelsize(kit::body());
      current_title_->resize(x, top, sample_w, line);
      next_title_->resize(right, top, sample_w, line);
      current_->resize(x, top + line, sample_w, sample_h);
      next_->resize(right, top + line, sample_w, sample_h);
    }
    top += line + sample_h;
    const int status_top = top;
    for (auto *status : status_) {
      if (!status->visible()) continue;
      top += gap;
      row(*status, kit::wrapped_height(status->label(), width - ContrastLine::inset()));
    }
    if (place) messages_->Fl_Widget::resize(x, status_top, width, top - status_top);
    return top - y;
  }

  void edit(Fl_Input &field) {
    const bool hex = &field == hex_;
    if (hex) {
      if (const auto color = parse_rgb(field.value())) {
        update(*color, &field);
        return;
      }
    } else {
      std::uint32_t color{};
      bool valid = true;
      for (auto *channel : channels_) {
        const auto value = parse_count(channel->value(), 0, 255);
        valid = valid && value.has_value();
        color = (color << 8U) | value.value_or(0);
      }
      if (valid) {
        update(color, &field);
        return;
      }
    }
    const std::string_view message =
        hex ? "Hex must be #RRGGBB." : "Red, Green and Blue must each be from 0 to 255.";
    if (message == error_) return;
    error_ = message;
    show_lines(true);
  }

  void update(std::uint32_t color, Fl_Input *source, bool notify = true) {
    candidate_ = color;
    error_.clear();
    for (std::size_t i = 0; i < channels_.size(); ++i)
      if (channels_[i] != source)
        channels_[i]->value(std::to_string((color >> (8U * (2U - i))) & 255U).c_str());
    if (hex_ != source) hex_->value(format_rgb(color).c_str());
    palette_->select(color);
    auto preview = choice_.preview(color);
    next_->set(std::move(preview.sample));
    checks_ = check_lines(std::move(preview.checks));
    show_lines(notify);
  }

  void show_lines(bool notify) {
    const auto size = checks_.size() + (valid() ? 0U : 1U);
    while (status_.size() < size) {
      auto *saved = Fl_Group::current();
      messages_->begin();
      status_.push_back(new ContrastLine);
      Fl_Group::current(saved);
    }
    std::string description(custom_hint);
    std::size_t i = 0;
    if (!valid()) {
      status_[i++]->set({StatusKind::failure, error_});
      append_description(description, error_);
    }
    for (const auto &line : checks_) {
      status_[i++]->set(line);
      append_description(description, line.text);
    }
    while (i < status_.size()) status_[i++]->hide();
    for (i = 0; i < labels_.size(); ++i)
      accessibility::set_accessible_description(input(i), description);
    if (notify) refresh_();
  }

  const ColorChoice &choice_;
  std::function<void()> refresh_;
  std::uint32_t candidate_;
  std::string error_;
  std::vector<CheckLine> checks_;
  Fl_Box *target_{}, *location_{}, *hint_{}, *current_title_{}, *next_title_{};
  Palette *palette_{};
  Fl_Group *field_group_{}, *messages_{};
  std::array<kit::RowLabel *, 4> labels_{};
  std::array<kit::NumberField *, 3> channels_{};
  HintedInput *hex_{};
  Sample *current_{}, *next_{};
  std::vector<ContrastLine *> status_;
};

class ColorDialog final : public kit::DialogWindow {
public:
  ColorDialog(Fl_Window &owner, const ColorChoice &choice)
      : DialogWindow(1, 1, "Choose color — LayerE") {
    accessibility::set_accessible_role(*this, a11y::Role::dialog);
    fields_ = new ColorFields(choice, [this] {
      if (fields_->valid())
        ok_->activate();
      else
        ok_->deactivate();
      frame_->refit();
      redraw();
    });
    auto &buttons = *new kit::ButtonRow;
    const int height = metric(Metric::control_height);
    ok_ = new Fl_Button(0, 0, 0, height, "OK");
    auto &cancel = *new Fl_Button(0, 0, 0, height, "Cancel");
    buttons.action(*ok_);
    buttons.action(cancel);
    buttons.end();
    end();
    primary_button(*ok_);
    dialog_actions(*ok_, cancel);
    ok_->callback([](Fl_Widget *w, void *) {
      auto &self = *static_cast<ColorDialog *>(w->window());
      if (!self.fields_->valid()) return;
      self.accepted_ = self.fields_->candidate();
      self.hide();
    });
    cancel.callback([](Fl_Widget *w, void *) { w->window()->hide(); });
    callback([](Fl_Widget *w, void *) { w->hide(); });
    set_modal();
    screen_num(owner.screen_num());
    position(owner.x(), owner.y());
    frame_.emplace(*this, *fields_, buttons, 0, 0, kit::DialogSizing::fixed);
    position(owner.x() + (owner.w() - w()) / 2, owner.y() + (owner.h() - h()) / 2);
    frame_->place();
    apply_editor_window_appearance(*this);
    show();
    frame_->refit();
    fields_->focus_palette();
  }

  [[nodiscard]] std::optional<std::uint32_t> result() const { return accepted_; }

private:
  ColorFields *fields_{};
  Fl_Button *ok_{};
  std::optional<kit::DialogFrame> frame_;
  std::optional<std::uint32_t> accepted_;
};

} // namespace

std::optional<std::uint32_t> choose_color(Fl_Widget &opener, const ColorChoice &choice) {
  Fl_Window *owner = opener.as_window();
  if (!owner) owner = opener.window();
  if (!owner || !choice.preview) return std::nullopt;
  Fl_Widget_Tracker tracked(&opener);
  std::optional<std::uint32_t> chosen;
  {
    ColorDialog dialog(*owner, choice);
    while (dialog.shown()) Fl::wait();
    chosen = dialog.result();
  }
  if (auto *widget = tracked.widget()) (void)widget->take_focus();
  return chosen;
}

ColorChoice overlay_color_choice(const OverlayColorChoice colors, const OverlayColorPart part,
                                 std::string location) {
  constexpr std::array names{"Fill", "Background", "Border", "Text"};
  constexpr std::array values{&OverlayColorChoice::fill, &OverlayColorChoice::background,
                              &OverlayColorChoice::border, &OverlayColorChoice::text};
  const auto index = static_cast<std::size_t>(part);
  return {names[index], std::move(location), colors.*values[index],
          [colors, part, member = values[index]](std::uint32_t candidate) {
            auto next = colors;
            next.*member = candidate;
            ColorPreview view{
                {part == OverlayColorPart::background || part == OverlayColorPart::border
                     ? next.background
                     : next.fill,
                 next.text, next.border},
                {}};
            const auto add = [&](const char *name, std::uint32_t partner, double minimum) {
              view.checks.push_back({name, rgb_contrast_ratio(candidate, partner), minimum, false});
            };
            switch (part) {
            case OverlayColorPart::fill:
              if (next.show_text) add("Text", next.text, overlay_text_minimum);
              break;
            case OverlayColorPart::background:
              if (next.show_text) add("Text", next.text, overlay_text_minimum);
              add("Border", next.border, overlay_mark_minimum);
              break;
            case OverlayColorPart::border:
              add("Background", next.background, overlay_mark_minimum);
              break;
            case OverlayColorPart::text:
              if (next.show_text) {
                add("Fill", next.fill, overlay_text_minimum);
                add("Background", next.background, overlay_text_minimum);
              }
              break;
            }
            if (!next.show_text) {
              view.sample.text_label.clear();
              view.sample.note = "Text is off";
            }
            return view;
          }};
}

} // namespace layerc::editor
