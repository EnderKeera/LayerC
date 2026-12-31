#include "task_list.hpp"

#include "layerc/core/game_match.hpp"
#include "layerc/core/utf8.hpp"
#include "layerc/platform/text.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <utility>

namespace layerc::editor {
namespace {

bool same_ascii(const std::string_view left, const std::string_view right) {
  const auto lower = [](const char ch) {
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
  };
  return std::ranges::equal(left, right, {}, lower, lower);
}

// Folders that say how a program was built, not which one it is, and drives.
bool generic_folder(const std::string_view folder) {
  static constexpr std::array<std::string_view, 9> names{
      "bin", "binaries", "win32", "win64", "x64", "x86", "release", "shipping", "?"};
  return folder.empty() || (folder.size() == 2 && folder[1] == ':') ||
         std::ranges::any_of(names, [&](const auto name) { return same_ascii(folder, name); });
}

// The daemon's reason as the end of a sentence.
std::string because(const std::string &reason) {
  return reason.empty() ? "." : ": " + reason + (reason.ends_with('.') ? "" : ".");
}

std::pair<StatusKind, std::string> attach_failure(const DaemonCommandResult &result,
                                                  const std::string &failed) {
  switch (result.state) {
  case DaemonCommandState::unsupported:
    return {StatusKind::failure, failed + " — this LayerD is too old for session attach. Update "
                                          "LayerC, restart LayerD, then try again."};
  case DaemonCommandState::daemon_unavailable:
    return {StatusKind::failure,
            failed + because(result.text.empty() ? "LayerD is not running" : result.text) +
                " Make sure LayerC is running, then try again."};
  case DaemonCommandState::acknowledged:
  case DaemonCommandState::refused:
    break;
  }
  return {StatusKind::failure, failed + because(result.text)};
}

} // namespace

std::vector<TaskCandidate> visible_tasks(std::vector<TaskCandidate> all,
                                         const std::uint32_t own_pid, const bool show_all) {
  std::erase_if(all, [&](const TaskCandidate &task) {
    return (task.pid && *task.pid == own_pid) || (!show_all && (task.hidden || task.title.empty()));
  });
  return all;
}

std::string task_program_name(const TaskCandidate &task) {
  return task.program_path.empty() ? task.executable_name
                                   : std::string(core::program_file_name(task.program_path));
}

const std::string &task_program_path(const TaskCandidate &task) noexcept {
  return task.program_path.empty() ? task.executable_path : task.program_path;
}

std::string task_row_text(const TaskCandidate &task) {
  // Window text comes from any X client: tabs and line breaks must not add
  // browser columns or rows.
  const auto cell = [](std::string text) {
    std::ranges::replace_if(
        text, [](const char ch) { return ch == '\t' || ch == '\n' || ch == '\r'; }, ' ');
    return text;
  };
  auto program = task_program_name(task);
  if (program.empty()) program = task.class_name.empty() ? "(unknown)" : task.class_name;
  return cell(program) + "\t" +
         (task.title.empty() ? std::string("(untitled)") : cell(task.title)) + "\t" +
         (task.pid ? std::to_string(*task.pid) : std::string("-"));
}

std::string task_detail_text(const TaskCandidate &task) {
  if (const auto &path = task_program_path(task); !path.empty()) return path;
  if (!task.class_name.empty())
    return "Window class " + task.class_name + " (the executable is not readable)";
  return "This window publishes neither an executable nor a class.";
}

std::optional<std::string> suggested_folder(std::string_view program_path) {
  // Only a native Linux path can have a backslash inside a folder's name.
  const std::string_view separators = program_path.starts_with('/') ? "/" : "/\\";
  std::vector<std::string_view> folders;
  for (auto end = program_path.find_first_of(separators); end != std::string_view::npos;
       end = program_path.find_first_of(separators)) {
    folders.push_back(program_path.substr(0, end));
    program_path.remove_prefix(end + 1);
  }
  std::string folder;
  for (std::size_t index = folders.size(); folder.empty() && index-- > 2;)
    if (same_ascii(folders[index - 2], "steamapps") && same_ascii(folders[index - 1], "common") &&
        !folders[index].empty())
      for (const auto part : {folders[index - 2], folders[index - 1], folders[index]})
        folder += (folder.empty() ? "" : "/") + std::string(part);
  if (folder.empty()) {
    while (!folders.empty() && generic_folder(folders.back())) folders.pop_back();
    if (!folders.empty()) folder = folders.back();
  }
  // A name the stored form would change could never match this program.
  if (folder.empty() || core::normalize_path_fragment(folder) != folder) return std::nullopt;
  return folder;
}

std::string task_refusal(const TaskCandidate &task, const bool match_folder) {
  if (task_program_name(task).empty())
    return "Could not read the requested executable. Choose another application or browse to it.";
  if (!match_folder || suggested_folder(task_program_path(task))) return {};
  return task_program_path(task).empty()
             ? "Could not read this application's folder. Turn off Match its folder to match by "
               "name alone."
             : "This application has no folder name that sets it apart. Turn off Match its folder "
               "to match by name alone.";
}

TaskApplied apply_task(layerc::core::GameProfile &profile, const TaskCandidate &task,
                       const bool match_folder, const bool unsaved) {
  if (auto refusal = task_refusal(task, match_folder); !refusal.empty())
    return {StatusKind::failure, false, std::move(refusal)};
  auto &game = profile.game;
  const bool had_path = !game.executable_path.empty();
  const auto name = task_program_name(task);
  game.global = false;
  game.executable_name = name;
  game.executable_path.clear();
  game.executable_path_contains =
      match_folder ? suggested_folder(task_program_path(task)).value_or("") : std::string{};
  game.window_class.clear();
  game.window_title.clear();
  std::string status = match_folder ? "Application selected — matching it under " +
                                          game.executable_path_contains + "."
                                    : "Application selected — matching by executable name.";
  if (unsaved && (profile.name == "New Profile" || profile.name.empty())) {
    const auto path = platform::path_from_utf8(name);
    const auto stem = path ? platform::path_to_utf8(path->stem()) : std::nullopt;
    if (stem && !stem->empty()) {
      profile.name = *stem;
      profile.id = layerc::core::slugify(profile.name, "profile");
    }
  }
  if (unsaved) status = "Application selected — Save once to create the profile.";
  if (had_path) status += " The stored exact path was removed.";
  return {StatusKind::success, true, std::move(status)};
}

std::string attach_profile_reason(const bool open, const bool draft, const bool global) {
  if (!open) return "Open a profile to attach it.";
  if (draft) return "Save this new profile once before attaching it.";
  if (global) return "A global profile is not tied to one window, so it can't be attached.";
  return {};
}

std::string attach_task_reason(const TaskCandidate &task) {
  if (task.pid) return {};
  return "This window does not report its process, so LayerD can't attach to it.";
}

std::pair<StatusKind, std::string> attach_report(const DaemonCommandResult &result,
                                                 const std::string_view window_title) {
  if (result.state != DaemonCommandState::acknowledged)
    return attach_failure(result, "Could not attach");
  const auto window =
      window_title.empty() ? std::string("the window") : "\"" + std::string(window_title) + "\"";
  return {StatusKind::success, "Attached for this session — this profile runs only on " + window +
                                   " until it closes, LayerD exits or you detach."};
}

std::pair<StatusKind, std::string> detach_report(const DaemonCommandResult &result) {
  if (result.state != DaemonCommandState::acknowledged)
    return attach_failure(result, "Could not detach");
  return {StatusKind::success, "Detached — this profile finds its own windows again."};
}

std::pair<StatusKind, std::string> attach_ended_report(const bool daemon_running) {
  if (daemon_running)
    return {StatusKind::information,
            "No longer attached — the window closed or the attachment was ended."};
  return {StatusKind::warning,
          "LayerD disconnected — an attachment lasts only until LayerD exits."};
}

PlacementFrame placement_frame(const int x, const int y, const int width, const int height,
                               const int target_width, const int target_height) {
  if (target_width <= 0 || target_height <= 0 || width <= 0 || height <= 0)
    return {x, y, std::max(width, 0), std::max(height, 0), 1.0};
  const double scale = std::min(static_cast<double>(width) / target_width,
                                static_cast<double>(height) / target_height);
  const int fitted_width = std::max(1, static_cast<int>(target_width * scale));
  const int fitted_height = std::max(1, static_cast<int>(target_height * scale));
  return {x + (width - fitted_width) / 2, y + (height - fitted_height) / 2, fitted_width,
          fitted_height, scale};
}

PreviewPoint placed_origin(const PlacementFrame &frame, const double anchor_x,
                           const double anchor_y, const int panel_width, const int panel_height) {
  return {frame.x + static_cast<int>(std::lround(anchor_x * frame.width)) - panel_width / 2,
          frame.y + static_cast<int>(std::lround(anchor_y * frame.height)) - panel_height / 2};
}

Anchor anchor_at(const PlacementFrame &frame, const int x, const int y) {
  return {std::clamp(static_cast<double>(x - frame.x) / std::max(frame.width, 1), 0.0, 1.0),
          std::clamp(static_cast<double>(y - frame.y) / std::max(frame.height, 1), 0.0, 1.0)};
}

PreviewCorner preview_corner(const int x, const int y, const int width, const int height,
                             const int target_width, const int target_height, const int inset,
                             const int actual_h) {
  const int strip = actual_h > 0 && actual_h * 2 <= height ? actual_h : 0;
  const int inner_height = std::max(height - inset * 2 - strip, 0);
  return {.frame = placement_frame(x + inset, y + inset, std::max(width - inset * 2, 0),
                                   inner_height, target_width, target_height),
          .strip_top = y + height - inset - strip,
          .strip_height = strip};
}

} // namespace layerc::editor
