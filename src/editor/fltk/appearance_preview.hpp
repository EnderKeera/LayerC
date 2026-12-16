#pragma once

#include "editor_appearance.hpp"
#include "editor_geometry.hpp"

#include <FL/Fl_Widget.H>

#include <functional>
#include <optional>
#include <vector>

namespace layerc::editor {

// The Appearance dialog's Preview (DesignSystem.md, AppearanceRoles): a small
// editor drawn in the applied colors, so it follows the dialog's live preview.
// Clicking a part reports its role; the role list stays the keyboard path, so
// the preview takes no focus.
class AppearancePreview final : public Fl_Widget {
public:
  struct Part {
    EditorBounds bounds;
    EditorRole role;
  };
  using Pick = std::function<void(EditorRole)>;

  AppearancePreview(int x, int y, int width, int height);

  // The height that shows every part at the current text size.
  [[nodiscard]] static int preferred_height();

  // Parts in paint order; a later part sits over an earlier one.
  [[nodiscard]] std::vector<Part> parts() const;
  [[nodiscard]] std::optional<EditorRole> role_at(int x, int y) const;

  void on_pick(Pick pick) { pick_ = std::move(pick); }
  int handle(int event) override;

protected:
  void draw() override;

private:
  Pick pick_;
};

} // namespace layerc::editor
