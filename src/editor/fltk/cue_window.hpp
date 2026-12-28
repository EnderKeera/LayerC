#pragma once

#include <cstddef>

class Fl_Window;

namespace layerc::editor {
class EditorApp;
class EditorSession;

[[nodiscard]] bool edit_sound_cues(EditorApp &app, EditorSession &session, Fl_Window &owner,
                                   std::size_t index);
} // namespace layerc::editor
