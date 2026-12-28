#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

class Fl_Window;

namespace layerc::audio {
class AudioOutput;
}

namespace layerc::editor {
class EditorApp;
class EditorSession;

// Makes the device Preview plays on.
using CuePreviewOutput = std::unique_ptr<audio::AudioOutput> (*)();

// Without `output`, Preview uses the platform's device where this build has one.
[[nodiscard]] bool edit_sound_cues(EditorApp &app, EditorSession &session, Fl_Window &owner,
                                   std::size_t index, CuePreviewOutput output = nullptr);

// What an audio fault code means for Preview, and what to do about it.
[[nodiscard]] std::string cue_preview_error(std::string_view code);
} // namespace layerc::editor
