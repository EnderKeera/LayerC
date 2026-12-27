#pragma once

#include "editor_appearance.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "kit/text_scale.hpp"
#include "platform/editor_options.hpp"

#include <functional>

class Fl_Button;

namespace layerc::editor {

class EditorApp;
inline constexpr auto &options_painted_text = kit::form_hint_painted_text;

class OptionsWindow final : public kit::DialogWindow {
public:
  using Commit = std::function<std::optional<std::string_view>(const EditorOptions &)>;
  using Applied = std::function<void(const EditorOptions &)>;
  using Failed = std::function<void(std::string_view)>;

  // The explicit capability lets kit fixtures exercise the Windows group on Linux.
  OptionsWindow(const EditorOptions &initial, const EditorAppearance &appearance, int work_width,
                Commit commit, Applied applied, Failed failed,
                bool behavior = editor_options_supported(), EditorApp *app = nullptr,
                bool winget_copy = editor_updated_by_winget());
  void show() override;
  void hide() override;
  void refresh_capture_warning();

private:
  class Content;
  void reset_draft();
  void changed_option();
  void customize();
  [[nodiscard]] bool apply();

  Content *content_{};
  Fl_Button *ok_{}, *apply_{};
  std::string_view capture_warning_;
  EditorApp *app_{};
  EditorOptions saved_options_;
  EditorAppearance saved_appearance_, draft_;
  int saved_scale_{};
  bool saved_advanced_{}, applying_{};
  Commit commit_;
  Applied applied_;
  Failed failed_;
  std::optional<kit::DialogFrame> frame_;
  std::optional<kit::TextScaleShortcutPause> pause_zoom_;
};

void show_options_dialog(EditorApp &app);

} // namespace layerc::editor
