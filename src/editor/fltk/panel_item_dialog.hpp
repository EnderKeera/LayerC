#pragma once

#include "layerc/core/automation.hpp"
#include "layerc/core/profile.hpp"

#include "editor_appearance.hpp"
#include "panel_item_preview_state.hpp"
#include "status_kind.hpp"
#include "steady_timeout.hpp"
#include "kit/color_button.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include <FL/Fl_Group.H>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class Fl_Box;
class Fl_Button;
class Fl_Check_Button;
class Fl_Choice;
class Fl_Input;
class Fl_Widget;
class Fl_Window;

namespace layerc::editor {
class EditorStatusMark;
class ItemPreview;

struct PanelItemDraft {
  core::OverlayItem item;
  bool timer_preset{};
  core::Milliseconds interval{};
};

// A local field buffer. Apply invokes one atomic document edit; refusal keeps
// the dialog and every authored field intact. Cancel never edits the document.
class PanelItemDialog final : public kit::DialogWindow {
public:
  using Apply = std::function<std::optional<std::string>(const PanelItemDraft &)>;
  using Announce = std::function<void(Fl_Widget *, const std::string &)>;
  PanelItemDialog(const core::GameProfile &profile,
                  const std::optional<core::AutomationProfile> &automation,
                  std::optional<core::OverlayItem> current, Apply apply,
                  Fl_Window *owner = nullptr, std::string panel_caption = {},
                  core::Panel panel = {}, Announce announce = {},
                  SteadyTimeout::Now now = &SteadyTimeout::Clock::now,
                  SteadyTimeout::Scheduler scheduler = {steady_wake_add,
                                                        steady_wake_remove});
  ~PanelItemDialog() override;
  // Hiding stops the preview's motion; nothing stays armed while hidden.
  void hide() override;

private:
  class Content final : public kit::DialogContent, public Fl_Group {
  public:
    explicit Content(PanelItemDialog &dialog);
    [[nodiscard]] Fl_Group &group() override { return *this; }
    [[nodiscard]] int minimum_width() const override;
    [[nodiscard]] int natural_width() const override { return minimum_width(); }
    [[nodiscard]] int height_for(int width) const override;
    [[nodiscard]] bool grows_vertically() const override { return true; }
    void resize(int x, int y, int w, int h) override;

  private:
    int place(int x, int y, int width, int height, bool apply) const;
    [[nodiscard]] int left_label_width() const;
    [[nodiscard]] int right_label_width() const;
    PanelItemDialog &dialog_;
  };

  void fill_sources(const std::string &selected = {});
  void rebuild_show_items(bool keep_index = false);
  void update_fields();
  [[nodiscard]] core::OverlayItem draft_item() const;
  void refresh_preview();
  void tick_preview();
  void arm_preview_timer(const StagedItemPreview &staged, core::TimePoint now);
  void accept();
  void error(const std::string &message, Fl_Widget *field);
  void set_status(const std::string &message, StatusKind kind);
  void pick_color();
  void sync_color_button();
  core::GameProfile profile_;
  std::optional<core::AutomationProfile> automation_;
  std::optional<core::OverlayItem> current_;
  Apply apply_;
  Fl_Window *owner_{};
  std::string panel_caption_;
  core::Panel panel_;
  Announce announce_{};
  std::string caption_text_;
  SteadyTimeout wake_;
  SteadyTimeout::Now now_;
  core::TimePoint motion_epoch_{};
  bool motion_active_{};
  std::string status_text_;
  Content *content_{};
  kit::DialogFrame *frame_{};
  Fl_Choice *kind_{}, *source_{}, *display_{};
  Fl_Input *label_{}, *maximum_{}, *flash_{}, *interval_{};
  Fl_Check_Button *custom_label_{}, *use_panel_fill_{};
  Fl_Button *primary_{};
  // Unset draws the panel fill; choosing the fill for an unset item keeps
  // it unset so the item follows later fill changes.
  kit::ColorButton *color_{};
  std::optional<std::uint32_t> item_color_;
  ItemPreview *preview_{};
  Fl_Choice *show_{}, *backdrop_{};
  kit::RowLabel *kind_label_{}, *source_label_{}, *display_label_{};
  kit::RowLabel *show_label_{}, *backdrop_label_{};
  kit::RowLabel *text_label_{}, *maximum_label_{}, *flash_label_{},
      *interval_label_{};
  kit::WrappedText *status_{}, *caption_{};
  EditorStatusMark *status_mark_{};
  // Readability lines shown under the preview; the accessible description
  // always lists every line, even past this display cap.
  static constexpr int kMaxReadabilityLines = 6;
  EditorStatusMark *readability_marks_[kMaxReadabilityLines]{};
  kit::WrappedText *readability_[kMaxReadabilityLines]{};
  std::vector<std::string> readability_lines_;
  std::vector<std::string> source_ids_;
};

} // namespace layerc::editor
