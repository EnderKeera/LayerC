#pragma once

class Fl_Window;

namespace layerc::editor::kit {

enum class AccessKeyCues { hidden, shown };

[[nodiscard]] AccessKeyCues access_key_cues(const Fl_Window *window = nullptr) noexcept;
void show_access_key_cues(Fl_Window &window);
void reset_access_key_cues(const Fl_Window &window);
[[nodiscard]] bool text_composition_active(const Fl_Window &window) noexcept;

using AccessKeyCueQuery = bool (*)() noexcept;
void set_access_key_cue_query_for_test(AccessKeyCueQuery query) noexcept;

} // namespace layerc::editor::kit
