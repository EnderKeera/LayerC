#pragma once

#include "kit/metrics.hpp"
#include "kit/scrollbar.hpp"
#include <FL/Fl_Scroll.H>
#include <memory>

namespace layerc::editor {

// One focus-following host for authored forms. Checks run only when FLTK is
// about to block, including focus changes made by accessibility actions.
class EditorScroll final : public Fl_Scroll {
public:
  EditorScroll(int x, int y, int width, int height, const char *label = nullptr);
  ~EditorScroll() override;
  [[nodiscard]] EditorBounds viewport() const;
  void reveal(Fl_Widget &widget);
  int handle(int event) override;

protected:
  void draw() override;

private:
  kit::MetricsSubscription metrics_changed_;
  kit::ScrollbarPair scrollbar_chrome_;
  std::unique_ptr<Fl_Widget_Tracker> focus_;
  static void follow_focus(void *self);
};
} // namespace layerc::editor
