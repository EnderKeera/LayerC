#pragma once

#include "editor_geometry.hpp"
#include "kit/disabled_ink.hpp"
#include "kit/metrics.hpp"
#include "kit/painters.hpp"
#include "platform/contrast.hpp"
#include "status_kind.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Input_.H>
#include <FL/Fl_Multiline_Output.H>

#include <cstdint>
#include <functional>
#include <string_view>
#include <type_traits>

class Fl_Window;

namespace layerc::editor {

// LayerE's flat, square look on every FLTK surface, matching the Windows
// editor: each up/down/thin/engraved box is a solid fill inside a 1 px
// outline (control_border), and the menu bar keeps only a bottom divider.
// Also adopts the desktop's interface font (XSETTINGS Gtk/FontName, else
// fontconfig's sans) for FLTK's sans faces, at a size the fixed form geometry
// fits. Call once after the display opens and before any widget is built.
void install_editor_style();

// FLTK retains the last paint target even after it is destroyed. Only
// resolve it through the live window list; an offscreen widget can have none.
[[nodiscard]] const Fl_Window *live_paint_window() noexcept;

// The menu bar's box once the style is installed, else FL_UP_BOX.
[[nodiscard]] Fl_Boxtype editor_menu_bar_box() noexcept;

// A text field's box: the same flat outline, with the text starting 6 px
// inside it (DesignSystem.md, Edit). FL_DOWN_BOX until the style is installed.
[[nodiscard]] Fl_Boxtype editor_field_box() noexcept;

// The appearance the authored drawing resolves its tokens from.
void set_editor_style_appearance(const EditorAppearance &appearance);
[[nodiscard]] const EditorAppearance &current_editor_style_appearance() noexcept;
[[nodiscard]] const std::optional<ContrastPalette> &editor_style_contrast_palette() noexcept;
[[nodiscard]] RoleColors current_editor_toolbar_colors();

// The palette authored drawing resolves for the applied appearance.
[[nodiscard]] EditorTokens current_editor_tokens();
[[nodiscard]] EditorTokens editor_style_tokens(const EditorAppearance &appearance,
                                               const std::optional<ContrastPalette> &contrast);

void draw_editor_focus(int x, int y, int width, int height, bool primary = false);
void primary_button(Fl_Button &button);
[[nodiscard]] bool is_primary_button(const Fl_Widget &widget) noexcept;
void refresh_primary_button(Fl_Button &button);

// Redraw the whole field without changing its native editing behavior.
template <class Base>
class EditorField : public Base {
public:
  using Base::Base;
  EditorField(int x, int y, int width, int height, const char *label = nullptr)
      : Base(x, y, width, height, label) {
    if constexpr (std::is_base_of_v<Fl_Input_, Base>) this->box(editor_field_box());
  }
  int handle(int event) override {
    const int result = Base::handle(event);
    if (event == FL_FOCUS || event == FL_UNFOCUS) this->redraw();
    return result;
  }

protected:
  void draw() override {
    if constexpr (std::is_base_of_v<Fl_Input_, Base>) {
      if (this->input_type() == FL_HIDDEN_INPUT) return;
      if (!this->active_r()) {
        draw_disabled();
        return;
      }
    }
    Base::draw();
    if (Fl::focus() == this && this->active_r() && this->visible_focus() && Fl::visible_focus())
      draw_editor_focus(this->x(), this->y(), this->w(), this->h());
  }

private:
  void draw_disabled() {
    const auto ink = kit::control_ink(EditorRole::edit, kit::rgb_of(this->color()));
    const auto box = this->box();
    if (box == FL_FLAT_BOX) // read-only prose keeps its plain surface
      this->draw_box();
    else if (box != FL_NO_BOX)
      kit::paint_field({this->x(), this->y(), this->w(), this->h()}, {.enabled = false}, ink);
    kit::note_disabled_label_role(this, EditorRole::edit);

    struct DrawState {
      EditorField &field;
      Fl_Group *parent = field.parent();
      Fl_Color text = field.textcolor();
      uchar damage = field.damage();
      bool active = field.active() != 0;
      ~DrawState() {
        field.parent(parent);
        field.textcolor(text);
        field.clear_damage(damage);
        if (!active) field.set_flag(field.INACTIVE);
      }
    } old{*this};
    if (old.parent && !old.parent->active_r()) this->parent(nullptr);
    this->clear_flag(this->INACTIVE);
    this->textcolor(kit::fl_of(ink.disabled));
    this->clear_damage(FL_DAMAGE_ALL);
    this->drawtext(this->x() + Fl::box_dx(box), this->y() + Fl::box_dy(box),
                   this->w() - Fl::box_dw(box), this->h() - Fl::box_dh(box), false);
  }
};

// Keep native selection and copying without the chrome of an editable field.
class DialogProse final : public EditorField<Fl_Multiline_Output> {
public:
  explicit DialogProse(const char *title) : EditorField(0, 0, 0, 0, title) {
    box(FL_FLAT_BOX);
    wrap(1);
  }
};

// A text field that paints a hint while it is empty, as Windows cue banners do.
// The hint is never the field's value; its tooltip or description repeats it.
class HintedInput final : public EditorField<Fl_Input> {
public:
  using EditorField<Fl_Input>::EditorField;
  // `text` must outlive the field. `while_focused` keeps it beside the caret.
  void hint(const char *text, bool while_focused = false);
  std::function<void()> on_leave; // runs once the field has lost the focus
  int handle(int event) override;

protected:
  void draw() override;

private:
  const char *hint_{};
  bool while_focused_{}, painted_{};
};

class EditorChoice final : public Fl_Choice {
public:
  using Fl_Choice::Fl_Choice;
  int handle(int event) override;

protected:
  void draw() override;
};

// Decorative: the adjacent existing output owns the accessible message.
class EditorStatusMark final : public Fl_Box {
public:
  EditorStatusMark(int x, int y, int width, int height);
  void kind(StatusKind value);
  [[nodiscard]] StatusKind kind() const noexcept { return kind_; }

protected:
  void draw() override;

private:
  StatusKind kind_{StatusKind::none};
};

} // namespace layerc::editor
