#pragma once

#include "editor_geometry.hpp"
#include "a11y/fltk_hooks.hpp"
#include <FL/Fl.H>
#include <FL/Fl_Menu_Bar.H>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace layerc::editor {
enum class EditorRole : std::uint8_t;

// Tracking, drawing and accessibility share this one source of popup state.
// It owns transient windows and a presentation copy, never application commands.
void track_editor_popup(Fl_Menu_ &owner, int title = -1,
                        std::optional<EditorBounds> anchor = std::nullopt,
                        std::optional<EditorRole> role = std::nullopt);
[[nodiscard]] Fl_Menu_ *popup_owner();
[[nodiscard]] bool popup_current(const Fl_Menu_ &owner, int index);
[[nodiscard]] std::optional<EditorBounds> popup_item_bounds(const Fl_Menu_ &owner, int index);
[[nodiscard]] Fl_Window *popup_document_window(const Fl_Window *transient);
// An accessible action closes tracking before Fl_Menu_::picked runs callbacks.
[[nodiscard]] bool popup_pick(Fl_Menu_ &owner, int index);
// Structural edits must cancel an open session before FLTK can reuse its storage.
void clear_editor_menu(Fl_Menu_ &owner);

// Shared by the bar and temporary context buttons. Track identity tokens,
// not indices: a rebuilt or shifted row must not inherit a stale reason.
class EditorMenuReasons : public a11y::MenuItemDescriptions {
public:
  void set_item_description(const void *action, std::string_view reason);
  [[nodiscard]] std::string_view menu_item_description(int index) const override;

private:
  std::unordered_map<const void *, std::string> reasons_;
};

class EditorMenuBar final : public Fl_Menu_Bar, public EditorMenuReasons {
public:
  using Fl_Menu_Bar::Fl_Menu_Bar;
  [[nodiscard]] int keyboard_title() const noexcept { return keyboard_title_; }
  [[nodiscard]] bool enter_keyboard_mode();
  void leave_keyboard_mode(bool restore_focus);
  [[nodiscard]] bool handle_keyboard_mode(int key, int modifiers);
  int handle(int event) override;

protected:
  void draw() override;

private:
  int hot_title_{-1};
  int keyboard_title_{-1};
  std::optional<Fl_Widget_Tracker> previous_focus_;
};
} // namespace layerc::editor
