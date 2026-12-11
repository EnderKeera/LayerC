#pragma once

#include "automation_simulator.hpp"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

class Fl_Group;
class Fl_Window;

namespace layerc::editor {
class EditorApp;
class AutomationWindow;

// The controls for the shared graph and deterministic simulator, hosted in
// the modeless Tools > Automation... tool window. FLTK owns the widgets; this
// object owns the window, their callbacks and playback lifetime.
class LinuxAutomationEditor final {
public:
  explicit LinuxAutomationEditor(EditorApp &app);
  ~LinuxAutomationEditor();
  LinuxAutomationEditor(const LinuxAutomationEditor &) = delete;
  LinuxAutomationEditor &operator=(const LinuxAutomationEditor &) = delete;
  [[nodiscard]] Fl_Group *group() const;
  // Builds the controls on first use, then shows and raises the tool window.
  void show();
  // Close, Esc and the window's close box: applies pending fields first and
  // keeps the window open, reporting the failure, when they are invalid.
  void close();
  // Stops playback and the live trace, then hides without applying.
  void hide();
  [[nodiscard]] bool shown() const;
  [[nodiscard]] Fl_Window *window() const;
  void refresh();
  // Returns the failure text the caller must report; the validation box and
  // selection/focus side effects stay inside the editor.
  [[nodiscard]] std::optional<std::string> apply_pending();
  void stop();
  [[nodiscard]] std::optional<SimulatorPanelPreview>
  panel_preview(std::string_view panel_id) const;
private:
  struct Impl;
  EditorApp &app_;
  std::unique_ptr<AutomationWindow> window_; // destroyed after impl_
  Fl_Group *page_{};
  bool placed_{};
  std::unique_ptr<Impl> impl_;
};
} // namespace layerc::editor
