#pragma once

#include "layerc/core/automation.hpp"
#include "layerc/core/panel_geometry.hpp"
#include "layerc/core/panel_presentation.hpp"
#include "layerc/core/profile.hpp"
#include "platform/overlay_preview.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace layerc::editor {

// One staged preview frame: the panel copy carrying the draft, the
// presented rows, the paint ops, and the motion bookkeeping. Pure: the
// caller supplies both timestamps and whether motion is enabled, so with
// moving=false and epoch==now the frame is exactly the still staging
// (cooldown at half its duration, active timer at half its active
// duration, flash phase ON).
struct StagedItemPreview {
  core::Panel panel;
  std::vector<core::ItemPresentation> items;
  OverlayPreviewPaint paint;
  int width{};
  int height{};
  // The draft's own item rectangle in panel pixels (from panel_geometry),
  // used to frame it in the well and to find its paint by position rather
  // than by label. Empty when the draft is not presented.
  std::optional<core::PanelRect> draft_rect;
  std::string name;
  std::string state_word;
  core::TimePoint epoch{};
  bool moving{};
  bool cooldown_moving{};
  std::optional<core::TimePoint> next_wakeup;
};

[[nodiscard]] std::optional<std::array<double, 3>>
counter_preview_values(const core::CounterItem &counter);

[[nodiscard]] StagedItemPreview
stage_item_preview(const core::GameProfile &profile,
                   const std::optional<core::AutomationProfile> &automation,
                   const core::Panel &panel, const core::OverlayItem &draft, bool replaced_current,
                   int show, core::TimePoint epoch, core::TimePoint now, bool moving);

} // namespace layerc::editor
