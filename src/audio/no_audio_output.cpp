#include "layerc/audio/audio_output.hpp"

// Built when sound cues are switched off or their backend's headers are
// missing. LAYERC_AUDIO_UNAVAILABLE names which.

namespace layerc::audio {

std::unique_ptr<AudioOutput> make_audio_output() { return nullptr; }

std::string_view audio_unavailable_reason() noexcept { return LAYERC_AUDIO_UNAVAILABLE; }

} // namespace layerc::audio
