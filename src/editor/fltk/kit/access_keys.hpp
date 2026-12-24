#pragma once

class Fl_Window;

namespace layerc::editor::kit {

enum class AccessKeyCues { hidden, shown };

[[nodiscard]] AccessKeyCues access_key_cues(const Fl_Window *window = nullptr) noexcept;
void show_access_key_cues(Fl_Window &window);
void reset_access_key_cues(const Fl_Window &window);
[[nodiscard]] bool text_composition_active(const Fl_Window &window) noexcept;
// Whether the current key event types a character with AltGr. Windows reports
// AltGr as Ctrl, so the Polish "ż" (AltGr+Z) would otherwise pass for Ctrl+Z.
[[nodiscard]] bool altgr_types_text() noexcept;

using AccessKeyCueQuery = bool (*)() noexcept;
void set_access_key_cue_query_for_test(AccessKeyCueQuery query) noexcept;

} // namespace layerc::editor::kit
