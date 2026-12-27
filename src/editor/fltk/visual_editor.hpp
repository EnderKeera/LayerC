#pragma once

#include <memory>

class Fl_Group;

namespace layerc::editor {
class EditorApp;
class RowFlow;
struct TaskCandidate;
class LinuxVisualEditor final {
public:
  explicit LinuxVisualEditor(EditorApp &app);
  ~LinuxVisualEditor();
  LinuxVisualEditor(const LinuxVisualEditor &) = delete;
  LinuxVisualEditor &operator=(const LinuxVisualEditor &) = delete;
  [[nodiscard]] Fl_Group *group() const;
  void refresh();
  // Options > Show advanced settings: remembered and applied when built.
  void show_advanced(bool shown);
  void calibrate_task(const TaskCandidate &task);
  void place(RowFlow &flow);

private:
  void ensure_impl();
  struct Impl;
  EditorApp &app_;
  Fl_Group *page_{};
  std::unique_ptr<Impl> impl_;
  bool advanced_shown_{};
};
} // namespace layerc::editor
