#pragma once

#include <FL/Enumerations.H>

#include <cstdint>
#include <optional>

class Fl_Widget;

namespace layerc::editor {
enum class EditorRole : std::uint8_t;

namespace kit {

[[nodiscard]] std::optional<Fl_Color> disabled_label_ink(Fl_Color label);
[[nodiscard]] std::optional<Fl_Color> disabled_label_ink(Fl_Color label, EditorRole role);
void note_disabled_label_role(const Fl_Widget *owner, EditorRole role) noexcept;
void clear_disabled_label_hint() noexcept;
void install_disabled_label_ink();

} // namespace kit
} // namespace layerc::editor
