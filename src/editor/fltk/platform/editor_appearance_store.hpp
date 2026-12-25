#pragma once

#include "../editor_appearance.hpp"

#include <vector>

namespace layerc::editor {

struct AppearanceSaveFailure {
  std::string text;
  bool unreadable{};
};

[[nodiscard]] AppearanceLoad load_platform_appearance();
// On Windows, replacing an unreadable saved record requires consent.
// A missing record is not a failure.
[[nodiscard]] std::optional<AppearanceSaveFailure>
save_platform_appearance(const EditorAppearance &appearance, bool replace_unreadable);
[[nodiscard]] const char *appearance_replacement_prompt() noexcept;
// LayerC Calibration's contrast floors for the shared record. Untouched System pairs
// never refuse; unreadable settings are left to the save to report. Empty on Linux.
[[nodiscard]] std::optional<RoleContrastFailure>
shared_appearance_failure(const EditorAppearance &appearance);
[[nodiscard]] std::vector<RoleContrastFailure>
shared_appearance_contrasts(const EditorAppearance &appearance, RoleContrastFocus target);

} // namespace layerc::editor
