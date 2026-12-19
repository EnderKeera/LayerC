#pragma once

#include "kit/list_browser.hpp"
#include "editor_appearance.hpp"
#include "editor_commands.hpp"
#include "editor_geometry.hpp"

#include <FL/Fl_Double_Window.H>
#include <array>
#include <string>
#include <vector>

class Fl_Menu_Bar;
class Fl_Menu_Button;

namespace layerc::editor {
class EditorApp;
class EditorMenuBar;

// Linux frontend menus use the same accepted-edit commands as its buttons.
// Menu widgets are owned by the window; their callback data is owned here.
// Empty list copy: what the list says before anything exists, drawn inside the
// list itself (DesignSystem.md, EmptyState).
struct EditorEmptyState {
  const char *title;
  const char *hint;
};
[[nodiscard]] EditorEmptyState editor_empty_state(EditorMenuContext context) noexcept;
void draw_editor_empty_state(const EditorBounds &bounds, EditorEmptyState copy,
                             Fl_Font face, Fl_Fontsize size);
[[nodiscard]] std::span<const PaintedText> editor_empty_list_text() noexcept;

// Context-menu keyboard detection and anchor shared by the list browsers:
// the focused row's list shortcut for `context`, if the current key event
// matches one, and the row's on-screen anchor (displaying the row first
// when it has no bounds yet, falling back to the list's own origin).
[[nodiscard]] const EditorListShortcut *focused_context_shortcut(EditorMenuContext context);
[[nodiscard]] EditorBounds context_anchor(kit::ListBrowser &browser, int row);

class EditorMenus final {
public:
  // Height of the menu strip: the body-scaled status strip metric.
  [[nodiscard]] static int bar_height() noexcept;
  EditorMenus(EditorApp &app, Fl_Window &window);
  [[nodiscard]] Fl_Menu_Bar &bar() const { return *bar_; }
  void update();
  [[nodiscard]] bool shortcut(int key, int modifiers);
  void configure_context(Fl_Menu_Button &menu, EditorMenuContext context, bool has_target);
  void popup(EditorMenuContext context, bool has_target,
             std::optional<EditorBounds> anchor = std::nullopt,
             kit::ListBrowser *source = nullptr);
private:
  struct Action { EditorApp *app{}; EditorCommand command{}; };
  std::array<Action, static_cast<std::size_t>(EditorCommand::count)> actions_{};
  EditorApp &app_;
  Fl_Window &window_;
  Fl_Menu_Bar *bar_{};
  static void invoke(Fl_Widget *widget, void *data);
};

// Document shortcuts precede a focused text field's local undo, while
// ordinary text editing and other windows' modal input remain native.
class EditorWindow final : public Fl_Double_Window {
public:
  EditorWindow(EditorApp &app, int width, int height, const char *title);
  ~EditorWindow() override;
  EditorWindow(const EditorWindow &) = delete;
  EditorWindow &operator=(const EditorWindow &) = delete;
  int handle(int event) override;
  void resize(int x, int y, int w, int h) override;
private:
  EditorApp &app_;
  static void check_viewport(void *data);
  int fitted_screen_{-1};
  float fitted_scale_{};
  int alt_down_{};
  bool alt_tap_{};
  [[nodiscard]] EditorMenuBar *menu_bar() const;
  [[nodiscard]] bool menu_key(int event);
  [[nodiscard]] bool document_shortcut();
  static int dispatch(int event, Fl_Window *window);
};

// Hit-testing uses FLTK's actual row geometry, including scroll position;
// right-clicking empty space never silently targets the previous selection.
class ContextBrowser final : public kit::ListBrowser, public PaintedTextSource {
public:
  ContextBrowser(int x, int y, int width, int height, const char *label,
                 EditorApp &app, EditorMenuContext context);
  [[nodiscard]] std::string row_key(int row) const override;
  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override;
  int handle(int event) override;
protected:
  void draw() override;
private:
  EditorApp &app_;
  EditorMenuContext context_;
};
} // namespace layerc::editor
