#pragma once

#include "layerc/core/cue.hpp"
#include "layerc/core/json_reader.hpp"
#include "layerc/core/profile.hpp"

#include <optional>
#include <string>
#include <vector>

namespace layerc::core::detail {

// Reads the optional "cues" member of a cooldown at `path`. False after
// reporting a failure to `fields`. Shape and types only; validate_cues owns
// the bounds.
[[nodiscard]] bool read_cues(const json::Value &cooldown, const std::string &path,
                             json::Reader &fields, std::vector<CueDefinition> &out);
[[nodiscard]] json::Value serialize_cues(const std::vector<CueDefinition> &cues);
// Count, ranges and opaque content of one cooldown's cues.
[[nodiscard]] std::optional<ProfileError> validate_cues(const std::vector<CueDefinition> &cues,
                                                        const std::string &cooldown_path);

} // namespace layerc::core::detail
