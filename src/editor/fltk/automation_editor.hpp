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
struct ItemSentence;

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
  // Opens the window on a new sentence for a panel item. Text that is still
  // pending is asked about first.
  void automate(const ItemSentence &item);
  // Close, Esc and the window's close box: asks what to do with pending text.
  // Discard always closes, however invalid the text is.
  void close();
  // Stops playback and the live trace, then hides; pending text stays pending.
  void hide();
  [[nodiscard]] bool shown() const;
  [[nodiscard]] Fl_Window *window() const;
  void refresh();
  // The main window accepted a profile edit: pending text is checked against it.
  void profile_changed();
  // Typed here, but in the document only after Apply or Save.
  [[nodiscard]] bool has_pending() const;
  void discard_pending();
  // The pending buffer is now in the document. The focused field keeps its text.
  void accept_pending();
  // Moves the cursor to a reported JSON error; only for an explicit request.
  void select_json_error();
  void report_refusal(const std::string &reason);
  [[nodiscard]] std::optional<std::string>
  read_pending(const core::GameProfile &profile, std::optional<core::AutomationProfile> &graph);
  void stop();
  [[nodiscard]] std::optional<SimulatorPanelPreview> panel_preview(std::string_view panel_id) const;

private:
  struct Impl;
  EditorApp &app_;
  std::unique_ptr<AutomationWindow> window_; // destroyed after impl_
  Fl_Group *page_{};
  bool placed_{};
  std::unique_ptr<Impl> impl_;
};
} // namespace layerc::editor
