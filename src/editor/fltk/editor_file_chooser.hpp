#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Fl_Box;
class Fl_Button;
class Fl_Input;
class Fl_Window;

namespace layerc::editor {

class EditorApp;

struct EditorFileRequest {
  enum class Mode { open, save };
  enum class DirectoryMemory { none, profiles, traces };
  EditorApp &app;
  Mode mode;
  std::string title;
  std::string action;
  std::string filter_name;
  std::vector<std::string> extensions;
  DirectoryMemory memory = DirectoryMemory::none;
  // File name a save starts from; may come from a profile, so it is made valid
  // first. Empty suggests none.
  std::string suggested_name{};
};

// The name a save really writes: trailing dots and blanks dropped and the first
// extension added, in place of another one if there is one. Nullopt when
// Windows does not allow the name; Linux follows the same rule because exported
// files move between both.
[[nodiscard]] std::optional<std::string>
final_save_name(std::string_view name, const std::vector<std::string> &extensions);
// The same for a suggestion, with characters no file name may hold replaced.
[[nodiscard]] std::string suggested_save_name(std::string_view name,
                                              const std::vector<std::string> &extensions);

// A save returns the final path. Replacing a file has been confirmed for exactly
// that path.
[[nodiscard]] std::optional<std::filesystem::path>
choose_editor_file(const EditorFileRequest &request);

using NativeFilePresenter = std::function<std::optional<std::filesystem::path>(
    const EditorFileRequest &, const std::string &directory)>;
void set_native_file_presenter_for_test(NativeFilePresenter presenter);

enum class FilePromptStage { shown_and_verified, error, confirm_replace };

struct FilePromptView {
  Fl_Window &window;
  Fl_Input &input;
  Fl_Button &primary;
  Fl_Button &alternative;
  Fl_Button &cancel;
  const Fl_Box &message;
  const Fl_Box &reason;
  unsigned draw_count;
};

using FilePromptObserver = std::function<void(const FilePromptView &, FilePromptStage)>;
void set_file_prompt_observer_for_test(FilePromptObserver observer);

} // namespace layerc::editor
