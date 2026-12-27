#pragma once

#include "layerc/core/profile.hpp"

#include <cstddef>
#include <optional>
#include <string>

class Fl_Box;
class Fl_Button;
class Fl_Group;

class Fl_Widget;

namespace layerc::editor {
class EditorApp;
struct EditorCommandRegistry;
enum class EditorCommand;
namespace kit {
class KeyedListBrowser;
}

// Ordered per-panel rows. FLTK owns these widgets; this object owns callbacks.
// Viewing a legacy panel never promotes it or allocates item IDs.
class PanelItemsControls final {
public:
  explicit PanelItemsControls(EditorApp &app) noexcept : app_(app) {}
  [[nodiscard]] Fl_Group *group() const { return group_; }
  // Creates the controls; place() gives them their size.
  void build();
  void show(const core::GameProfile &profile, std::optional<std::size_t> panel);
  // No open document: no rows, no reasons, and the sidebar list inactive.
  void clear();
  [[nodiscard]] std::optional<std::size_t> selected() const;
  void place(int x, int y, int width, int height);
  // Applies the selected row's kind to slots 1-2 (see EditorApp): a cooldown
  // row selects its cooldown, any other kind hides the cooldown groups.
  // False when no row is selected (callers restore the groups then).
  bool sync_cooldown_view();
  [[nodiscard]] int minimum_height(int width, bool with_reason = true) const;
  [[nodiscard]] bool owns(const Fl_Widget *widget) const;
  // Why Add, Edit or Remove is disabled, or nothing.
  [[nodiscard]] std::string action_reason(EditorCommand command) const;

private:
  friend struct EditorAppTestAccess;
  // The Edit menu group dispatches through this class's own handlers.
  friend struct EditorCommandRegistry;
  void edit(bool adding);
  void remove();
  void move(int direction);
  // False when the pending fields refuse the selection change (the previous
  // row is restored); the context menu must not open then, even for the
  // same row.
  bool select();
  struct Limits {
    bool full{}, opaque{}, last{};
  };
  [[nodiscard]] Limits limits() const;
  void update_reasons();
  class ItemBrowser;
  EditorApp &app_;
  std::optional<std::size_t> selection_;
  Fl_Group *group_{};
  kit::KeyedListBrowser *items_{};
  Fl_Box *heading_{}, *reason_{};
  Fl_Button *add_{}, *edit_{}, *remove_{}, *up_{}, *down_{};
};

} // namespace layerc::editor
