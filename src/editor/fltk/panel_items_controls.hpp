#pragma once

#include "layerc/core/profile.hpp"

#include <cstddef>
#include <optional>

class Fl_Box;
class Fl_Button;
class Fl_Group;

class Fl_Widget;

namespace layerc::editor {
class EditorApp;
namespace kit { class KeyedListBrowser; }

// Ordered per-panel rows. FLTK owns these widgets; this object owns callbacks.
// Viewing a legacy panel never promotes it or allocates item IDs.
class PanelItemsControls final {
public:
  explicit PanelItemsControls(EditorApp &app) noexcept : app_(app) {}
  [[nodiscard]] Fl_Group *group() const { return group_; }
  // Lays the list out between the row above (`top`) and the parent's `bottom`.
  void build(int top, int bottom);
  void show(const core::GameProfile &profile, std::optional<std::size_t> panel);
  void clear_reason();
  void place(int x, int y, int width, int height);
  [[nodiscard]] int minimum_height(int width) const;
  [[nodiscard]] bool owns(const Fl_Widget *widget) const;
private:
  friend struct EditorAppTestAccess;
  void edit(bool adding);
  void remove();
  void move(int direction);
  void select();
  [[nodiscard]] std::optional<std::size_t> selected() const;
  EditorApp &app_;
  Fl_Group *group_{};
  kit::KeyedListBrowser *items_{};
  Fl_Box *reason_{};
  Fl_Button *add_{}, *edit_{}, *remove_{}, *up_{}, *down_{};
};

} // namespace layerc::editor
