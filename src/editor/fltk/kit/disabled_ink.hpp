#pragma once

#include <FL/Enumerations.H>

#include <optional>

namespace layerc::editor::kit {

[[nodiscard]] std::optional<Fl_Color> disabled_label_ink(Fl_Color label);
void install_disabled_label_ink();

} // namespace layerc::editor::kit
