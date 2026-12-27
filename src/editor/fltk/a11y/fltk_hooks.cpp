#include "fltk_hooks.hpp"

namespace layerc::editor::a11y {
namespace {
// Constant-initialized, so a frontend installing its popups during static
// initialization never races this definition. Written once by the frontend
// before its first menu exists; read on the FLTK thread only.
constinit PopupMenus installed{};
} // namespace

void set_popup_menus(const PopupMenus &menus) noexcept { installed = menus; }

Fl_Menu_ *popup_owner() { return installed.owner ? installed.owner() : nullptr; }

bool popup_current(const Fl_Menu_ &owner, int index) {
  return installed.current && installed.current(owner, index);
}

std::optional<EditorBounds> popup_item_bounds(const Fl_Menu_ &owner, int index) {
  return installed.item_bounds ? installed.item_bounds(owner, index)
                               : std::optional<EditorBounds>{};
}

Fl_Window *popup_document_window(const Fl_Window *transient) {
  return installed.document_window ? installed.document_window(transient) : nullptr;
}

bool popup_pick(Fl_Menu_ &owner, int index) {
  return installed.pick && installed.pick(owner, index);
}

bool popup_open(Fl_Menu_ &owner, int index) {
  return installed.open && installed.open(owner, index);
}

bool popup_supported() { return installed.open != nullptr; }

bool popup_dismiss(Fl_Menu_ &owner, int index) {
  return installed.dismiss && installed.dismiss(owner, index);
}

bool popup_expanded(const Fl_Menu_ &owner, int index) {
  return installed.expanded && installed.expanded(owner, index);
}

bool popup_highlight(Fl_Menu_ &owner, int index) {
  return installed.highlight && installed.highlight(owner, index);
}

void popup_cancel() {
  if (installed.cancel) installed.cancel();
}

std::uint64_t popup_revision(const Fl_Menu_ &owner) {
  return installed.revision ? installed.revision(owner) : 0;
}

std::optional<EditorBounds> popup_context_bounds(const Fl_Menu_ &owner) {
  return installed.context_bounds ? installed.context_bounds(owner)
                                  : std::optional<EditorBounds>{};
}
} // namespace layerc::editor::a11y
