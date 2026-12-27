#pragma once

#include "layerc/platform/editor_appearance.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace layerc::editor {

// The minimums Appearance enforces (DesignSystem.md, Roles), measured over the
// shared Windows appearance record with the native theme's colors. LayerC
// Calibration paints with these, so a save the FLTK editor's own measurements
// allow is still refused where LayerC Calibration could not be read.
enum class ContrastPair { text_fill, disabled_fill, text_hover, text_selection };

struct ContrastFailure {
  layerc::platform::EditorControlRole role{};
  ContrastPair pair{};
  double ratio{};
  bool primary_button{};
};

[[nodiscard]] double contrast_minimum(ContrastPair pair) noexcept;
// The first role, in list order, whose colors fall below a minimum. System
// pairs are checked when one of the two painted colors is overridden. Parts of
// the record the editor does not show are checked too.
[[nodiscard]] std::optional<ContrastFailure>
first_contrast_failure(const layerc::platform::EditorAppearanceSettings &settings);
// The measurements above that a candidate affects (zero field is Accent).
[[nodiscard]] std::vector<ContrastFailure>
measured_native_role_contrasts(const layerc::platform::EditorAppearanceSettings &settings,
                               layerc::platform::EditorControlRole role, std::uint32_t field);

// "Buttons: Text / Hover contrast is 3.2:1; at least 4.5:1 is required."
[[nodiscard]] std::string contrast_failure_text(const ContrastFailure &failure);

} // namespace layerc::editor
