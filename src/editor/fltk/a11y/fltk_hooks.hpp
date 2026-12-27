#pragma once
// Frontend seams for the FLTK tree pass and actions. The accessibility layer
// knows FLTK's own widgets; editor widgets that lay out their own rows or run
// their own popup menus describe them here, so this layer never links the
// editor frontend, its styling or its platform services, and both platform
// adaptors share it.
#include "editor_geometry.hpp"
#include "model.hpp"

#include <optional>
#include <string_view>
#include <vector>

class Fl_Menu_;
class Fl_Window;

namespace layerc::editor::a11y {
// A browser whose rows are not FLTK's uniform rows. Entry i of row_tops() is
// the window y where row i + 1 starts, measured from the scrolled viewport top,
// and the last entry is where the final row ends; back() - front() is the
// content length. row_bounds() is the visible slice of a 1-based row in window
// coordinates.
class RowGeometry {
public:
  virtual ~RowGeometry() = default;
  // A model-backed list can distinguish even rows with identical captions.
  [[nodiscard]] virtual std::string row_key(int) const { return {}; }
  [[nodiscard]] virtual std::vector<int> row_tops() const = 0;
  [[nodiscard]] virtual std::optional<EditorBounds>
  row_bounds(int row, const std::vector<int> &tops) const = 0;
  // The state of a row's own check box; empty for a row without one.
  [[nodiscard]] virtual std::optional<bool> row_checked(int) const { return {}; }
  // Flips that check box without selecting the row. It may run a modal prompt
  // and rebuild the rows.
  virtual void toggle_row(int) {}
};

// An editable numeric field that keeps FLTK's native text editing rather than
// inheriting Fl_Valuator. Invalid text has no numeric range to publish.
class NumberValue {
public:
  virtual ~NumberValue() = default;
  [[nodiscard]] virtual std::optional<Range> number_range() const = 0;
  // The caller checks editability and bounds. Return true for a changed buffer;
  // the caller queues its normal callback on the editor thread.
  [[nodiscard]] virtual bool replace_number(double number) = 0;
};

// A frontend menu whose disabled items carry a reason, published to assistive
// technology and painted as trailing row text. Empty means no reason.
class MenuItemDescriptions {
public:
  virtual ~MenuItemDescriptions() = default;
  [[nodiscard]] virtual std::string_view menu_item_description(int index) const = 0;
};

// The frontend's own popup menus. An empty member means the frontend has no
// such popup, which is also the state before anything is installed.
struct PopupMenus {
  // The menu whose popup is open, or nullptr.
  Fl_Menu_ *(*owner)(){};
  // Whether an item of the open popup is its current (highlighted) item.
  bool (*current)(const Fl_Menu_ &owner, int index){};
  // An open popup item's bounds in its document window's coordinates.
  std::optional<EditorBounds> (*item_bounds)(const Fl_Menu_ &owner, int index){};
  // The document window behind a popup's own modal window, or nullptr.
  Fl_Window *(*document_window)(const Fl_Window *transient){};
  // Chooses an item of the open popup; false when owner has none open.
  bool (*pick)(Fl_Menu_ &owner, int index){};
  // Index of an inline submenu, or -1 for the whole-menu popup.
  bool (*open)(Fl_Menu_ &owner, int index){};
  bool (*dismiss)(Fl_Menu_ &owner, int index){};
  bool (*expanded)(const Fl_Menu_ &owner, int index){};
  // Nonzero while this owner has a tracking session, even during dismissal.
  std::uint64_t (*revision)(const Fl_Menu_ &owner){};
  // Bounds of an open transient context popup in its document window, for
  // owners that have no on-screen rectangle of their own.
  std::optional<EditorBounds> (*context_bounds)(const Fl_Menu_ &owner){};
  // Makes an item of an open pane the current one without choosing it.
  bool (*highlight)(Fl_Menu_ &owner, int index){};
  // Ends whatever popup is open without choosing anything.
  void (*cancel)(){};
};
// FLTK thread only. The frontend that owns popup menus installs them once.
void set_popup_menus(const PopupMenus &menus) noexcept;

[[nodiscard]] Fl_Menu_ *popup_owner();
[[nodiscard]] bool popup_current(const Fl_Menu_ &owner, int index);
[[nodiscard]] std::optional<EditorBounds> popup_item_bounds(const Fl_Menu_ &owner, int index);
[[nodiscard]] Fl_Window *popup_document_window(const Fl_Window *transient);
[[nodiscard]] bool popup_pick(Fl_Menu_ &owner, int index);
// False when the frontend has no popup to open, so a caller that must know
// before it acts reports the failure instead of opening FLTK's own popup.
[[nodiscard]] bool popup_supported();
// Operate only on a popup owned by the editor frontend.
[[nodiscard]] bool popup_open(Fl_Menu_ &owner, int index);
[[nodiscard]] bool popup_dismiss(Fl_Menu_ &owner, int index);
[[nodiscard]] bool popup_expanded(const Fl_Menu_ &owner, int index);
[[nodiscard]] bool popup_highlight(Fl_Menu_ &owner, int index);
void popup_cancel();
[[nodiscard]] std::uint64_t popup_revision(const Fl_Menu_ &owner);
[[nodiscard]] std::optional<EditorBounds> popup_context_bounds(const Fl_Menu_ &owner);
} // namespace layerc::editor::a11y
