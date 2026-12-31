#pragma once

#include "daemon_link.hpp"
#include "layerc/core/types.hpp"
#include "status_kind.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace layerc::editor {

// One top-level X11 window as Detected Tasks shows it; identity fields stay
// empty when the window manager or /proc does not publish them.
struct TaskCandidate {
  std::uint64_t window{};
  std::string title;
  std::string class_name;
  std::string executable_name;
  std::string executable_path;
  // The Windows program Wine or Proton runs in this process, as its command
  // line spells it; empty for every other program.
  std::string program_path;
  std::optional<std::uint32_t> pid;
  int width{};
  int height{};
  bool active{};
  bool hidden{};
  bool operator==(const TaskCandidate &) const = default;
};

// The editor's own windows are never listed. Without `show_all`, hidden and
// untitled windows are left out as on Windows.
[[nodiscard]] std::vector<TaskCandidate> visible_tasks(std::vector<TaskCandidate> all,
                                                       std::uint32_t own_pid, bool show_all);

// "executable<TAB>title<TAB>PID" for a tab-separated list row.
[[nodiscard]] std::string task_row_text(const TaskCandidate &task);
// The program a profile names for this task: the Windows program under Wine or
// Proton, whose own executable is a loader that every game shares.
[[nodiscard]] std::string task_program_name(const TaskCandidate &task);
[[nodiscard]] const std::string &task_program_path(const TaskCandidate &task) noexcept;
// The program's path, else the window class: the selected row's detail line.
[[nodiscard]] std::string task_detail_text(const TaskCandidate &task);

struct TaskApplied {
  StatusKind kind{StatusKind::information};
  bool applied{};
  std::string status;
};
// The folder a match can require for this program, in the form a profile stores:
// steamapps/common/<game> when the path has it, else the nearest folder above
// the program whose name is not a generic one such as Binaries or Win64.
[[nodiscard]] std::optional<std::string> suggested_folder(std::string_view program_path);
// Why the task cannot be applied, or nothing.
[[nodiscard]] std::string task_refusal(const TaskCandidate &task, bool match_folder);
// Class-only matches are not representable in a non-global profile. A stored
// exact path belonged to the application before, so choosing one removes it.
// A new, unsaved "New Profile" takes the executable's name and a matching ID.
[[nodiscard]] TaskApplied apply_task(layerc::core::GameProfile &profile, const TaskCandidate &task,
                                     bool match_folder, bool unsaved);

// Attach for this session. The first two say why it is unavailable for the open
// profile or for one window, or nothing.
[[nodiscard]] std::string attach_profile_reason(bool open, bool draft, bool global);
[[nodiscard]] std::string attach_task_reason(const TaskCandidate &task);
// LayerD's answer in words; `window_title` is the attached window's.
[[nodiscard]] std::pair<StatusKind, std::string> attach_report(const DaemonCommandResult &result,
                                                               std::string_view window_title);
[[nodiscard]] std::pair<StatusKind, std::string> detach_report(const DaemonCommandResult &result);
// What replaces an attach_report once the attachment is over: LayerD no longer
// lists it, or LayerD itself went away.
[[nodiscard]] std::pair<StatusKind, std::string> attach_ended_report(bool daemon_running);

// The target window's frame, aspect-fitted and centred in a preview of
// `width` x `height` pixels. `scale` converts game pixels to preview pixels.
struct PlacementFrame {
  int x{};
  int y{};
  int width{};
  int height{};
  double scale{1.0};
  bool operator==(const PlacementFrame &) const = default;
};
[[nodiscard]] PlacementFrame placement_frame(int x, int y, int width, int height, int target_width,
                                             int target_height);
// LayerD's X11 overlay centres a panel on (anchor x width, anchor y height)
// of its target; these map that rule into and out of the frame.
struct PreviewPoint {
  int x{};
  int y{};
  bool operator==(const PreviewPoint &) const = default;
};
[[nodiscard]] PreviewPoint placed_origin(const PlacementFrame &frame, double anchor_x,
                                         double anchor_y, int panel_width, int panel_height);
struct Anchor {
  double x{};
  double y{};
};
[[nodiscard]] Anchor anchor_at(const PlacementFrame &frame, int x, int y);

// The main-window preview corner (DesignSystem: "The preview corner"): the
// target framed at its own shape, centred in the corner's area after the
// Actual size strip is reserved under it. `actual_h` is the height the
// selected panel needs at actual size including its label, or 0 when no
// strip is needed; the strip is reserved only when twice that height fits
// the corner. `strip_top` is the absolute y the strip starts at. `inset` frames the target area inside the corner.
struct PreviewCorner {
  PlacementFrame frame;
  int strip_top{};
  int strip_height{};
};
[[nodiscard]] PreviewCorner preview_corner(int x, int y, int width, int height, int target_width,
                                           int target_height, int inset, int actual_h);

} // namespace layerc::editor
