#pragma once

#include "accessible_widgets.hpp"
#include "editor_menus.hpp"
#include "editor_style.hpp"

#include <span>

namespace layerc::editor {
// A list that says in its own place why it is empty (DesignSystem.md,
// EmptyState). Rows stay real: the copy only shows while there are none. The copy
// pointers name static literals owned by the code that fills the list.
template <typename Browser>
class EmptyStateList final : public Browser, public PaintedTextSource {
public:
  using Browser::Browser;
  [[nodiscard]] std::span<const PaintedText> painted_text() const noexcept override {
    return editor_empty_list_text();
  }
  // Sets (or clears, with nullptr) the empty copy and its accessible
  // description together, and repaints even between two empty copies.
  void set_empty_state(const EditorEmptyState *copy) {
    empty_copy_ = copy;
    accessibility::set_accessible_description(*this,
                                              copy != nullptr && copy->hint ? copy->hint : "");
    this->redraw();
  }
  [[nodiscard]] const EditorEmptyState *empty_state() const noexcept { return empty_copy_; }

protected:
  void draw() override {
    Browser::draw();
    if (empty_copy_ != nullptr && this->size() == 0)
      draw_editor_empty_state(this->viewport(), *empty_copy_, this->textfont(), this->textsize());
  }

private:
  const EditorEmptyState *empty_copy_{};
};
} // namespace layerc::editor
