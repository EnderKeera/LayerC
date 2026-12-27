#include "calibration_window.hpp"

#include "profile_mutations.hpp"
#include "steady_timeout.hpp"
#include "platform/calibration.hpp"
#include "layerc/core/calibration_readiness.hpp"
#include "layerc/core/hash.hpp"
#include "layerc/platform/template_png.hpp"
#include "layerc/platform/profile_visual_assets.hpp"

#include "appearance_window.hpp"
#include "editor_accessibility.hpp"
#include "editor_popup.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "literal_text.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/Fl_Output.H>
#include "editor_scroll.hpp"
#include <FL/fl_draw.H>
#include "prompt_dialog.hpp"

#include <algorithm>
#include <chrono>
#include <span>
#include <utility>

namespace layerc::editor {
namespace {
namespace core = layerc::core;
namespace platform = layerc::platform;

class CalibrationDialog;

int calibration_longest_word(std::string_view remaining) {
  int width = 0;
  while (!remaining.empty()) {
    const auto space = remaining.find(' ');
    const auto word = remaining.substr(0, space);
    width = std::max(
        width, static_cast<int>(std::ceil(fl_width(word.data(), static_cast<int>(word.size())))));
    if (space == std::string_view::npos) break;
    remaining.remove_prefix(space + 1);
  }
  return width;
}

struct CalibrationContent final : Fl_Group, kit::DialogContent {
  CalibrationContent() : Fl_Group(0, 0, 0, 0) {
    using kit::metric;
    using kit::Metric;
    const int control = metric(Metric::control_height);
    target_ = choice("Calibration target window", nullptr);
    rescan_ = button("Rescan windows");
    notice_ = check("I acknowledge passive capture of the selected game window");
    live_ = check("Live preview");
    tool_ = choice("Preview tool", "Select region|Erase template mask|Restore template mask");
    preview_ = new CalibrationPreview(0, 0, 0, 0);
    region_x_ = input("Region X (0\u20131)");
    region_y_ = input("Region Y (0\u20131)");
    region_w_ = input("Region width");
    region_h_ = input("Region height");
    sample_ = button("Sample selection color");
    capture_ = button("Capture reference");
    import_ = button("Import PNG reference...");
    clear_ = button("Clear references");
    references_ = new EditorField<Fl_Output>(0, 0, 0, control, "Template references");
    references_->align(FL_ALIGN_TOP_LEFT);
    mark_ = new EditorStatusMark(0, 0, 0, 0);
    mark_->hide();
    outcome_ = new EditorField<Fl_Multiline_Output>(0, 0, 0, 0, "Capture / live match status");
    outcome_->wrap(1);
    outcome_->align(FL_ALIGN_TOP_LEFT);
    outcome_->textsize(FL_NORMAL_SIZE);
    mode_ =
        choice("Calibration predicate", "Average color|Brightness|Color coverage|Template match");
    color_ = input("Target color #RRGGBB");
    tolerance_ = input("Color tolerance (0\u2013255)");
    threshold_ = input("Brightness threshold");
    comparison_ = choice("Brightness comparison", "Above|Below");
    coverage_ = input("Minimum coverage (%)");
    confidence_ = input("Template confidence (%)");
    scale_ = input("Scale tolerance (0\u201320%)");
    stable_ = input("Stable samples (1\u201315)");
    repeat_ = choice("Repeat policy", "Edge|When fully ready");
    rate_ = input("Sample rate (Hz)");
    quality_ = choice("Capture quality", "Low|Balanced|Exact");
    trigger_ = choice("Trigger mode", "Pixel only|Confirm input");
    keep_ = check("Keep input alongside the visual trigger");
    timeout_ = input("Input timeout (50\u20135000 ms)");
    unavailable_ = choice("Capture unavailable", "Ignore|Trigger from input");
    note_ = new DialogProse("Calibration semantics");
    note_->align(FL_ALIGN_TOP_LEFT);
    note_->textsize(FL_NORMAL_SIZE);
    note_->value("Passive X11 capture; no input is blocked or synthesized.\n"
                 "Confirm input requires an existing cooldown binding.\n"
                 "Cancel discards all calibration edits and captured/imported assets.");
    end();
  }

  [[nodiscard]] Fl_Group &group() override { return *this; }
  [[nodiscard]] int minimum_width() const override {
    using kit::metric;
    using kit::Metric;
    fl_font(FL_HELVETICA, kit::body());
    const int gap = metric(Metric::gap_dialog), section = metric(Metric::section_gap);
    const int left =
        std::max({check_width("I acknowledge passive capture of the selected game window"),
                  kit::button_width("Rescan windows") + gap +
                      calibration_longest_word("Calibration target window"),
                  kit::button_width("Sample selection color") + gap +
                      kit::button_width("Capture reference")});
    int right_word = 0;
    for (const char *caption :
         {"Calibration predicate", "Target color #RRGGBB", "Color tolerance (0\u2013255)",
          "Brightness threshold", "Brightness comparison", "Minimum coverage (%)",
          "Template confidence (%)", "Scale tolerance (0\u201320%)", "Stable samples (1\u201315)",
          "Repeat policy", "Sample rate (Hz)", "Capture quality", "Trigger mode",
          "Input timeout (50\u20135000 ms)", "Capture unavailable"})
      right_word = std::max(right_word, calibration_longest_word(caption));
    const int right =
        std::max(2 * right_word + gap, check_width("Keep input alongside the visual trigger"));
    return left + section + right;
  }
  [[nodiscard]] int height_for(int width) const override { return place(0, 0, width, 0, false); }
  [[nodiscard]] bool grows_vertically() const override { return true; }
  void resize(int x, int y, int w, int h) override {
    Fl_Widget::resize(x, y, w, h);
    (void)place(x, y, w, h, true);
  }
  void set_status(const std::string &reviewed, bool failed) {
    status_text_ = reviewed;
    if (failed) {
      mark_->kind(StatusKind::failure);
      mark_->show();
    } else {
      mark_->hide();
    }
  }

  CalibrationPreview *preview_{};
  EditorStatusMark *mark_{};
  Fl_Choice *target_{}, *tool_{}, *mode_{}, *comparison_{}, *repeat_{}, *quality_{}, *trigger_{},
      *unavailable_{};
  Fl_Input *region_x_{}, *region_y_{}, *region_w_{}, *region_h_{}, *color_{}, *tolerance_{},
      *threshold_{}, *coverage_{}, *confidence_{}, *scale_{}, *stable_{}, *rate_{}, *timeout_{};
  Fl_Check_Button *notice_{}, *live_{}, *keep_{};
  Fl_Button *rescan_{}, *sample_{}, *capture_{}, *import_{}, *clear_{};
  Fl_Output *references_{};
  Fl_Multiline_Output *outcome_{}, *note_{};

private:
  Fl_Button *button(const char *label) {
    return new Fl_Button(0, 0, 0, kit::metric(kit::Metric::control_height), label);
  }
  Fl_Input *input(const char *label) {
    auto *widget =
        new EditorField<Fl_Input>(0, 0, 0, kit::metric(kit::Metric::control_height), label);
    widget->align(FL_ALIGN_TOP_LEFT);
    widget->when(FL_WHEN_CHANGED);
    return widget;
  }
  Fl_Choice *choice(const char *label, const char *items) {
    auto *widget = new EditorChoice(0, 0, 0, kit::metric(kit::Metric::combo_height), label);
    widget->align(FL_ALIGN_TOP_LEFT);
    if (items) widget->add(items);
    widget->value(0);
    return widget;
  }
  Fl_Check_Button *check(const char *label) {
    return new kit::CheckBox(0, 0, 0, kit::metric(kit::Metric::control_height), label);
  }
  static int check_width(const char *label) {
    return kit::check_label_offset() + kit::text_width(label) + kit::check_ring_margin();
  }

  int place(int x, int y, int w, int h, bool layout) const {
    using kit::metric;
    using kit::Metric;
    const int gap = metric(Metric::gap_dialog), control = metric(Metric::control_height);
    const int combo = metric(Metric::combo_height), section = metric(Metric::section_gap);
    const int row_gap = metric(Metric::row_pitch) - control;
    fl_font(FL_HELVETICA, kit::body());
    const int caption = kit::caption_height();
    const int left_w = std::max(1, (w - section) * 550 / 970);
    const int right_x = x + left_w + section;
    const int right_w = std::max(1, w - left_w - section);
    const int half = std::max(1, (left_w - gap) / 2);
    const int half2 = std::max(1, left_w - gap - half);
    const int rhalf = std::max(1, (right_w - gap) / 2);
    const int rhalf2 = std::max(1, right_w - gap - rhalf);
    const int preview_natural = kit::scaled(220);
    const int status_left = metric(Metric::status_glyph) + gap;
    const int status_w = std::max(1, left_w - status_left);
    const int status_h =
        std::max(metric(Metric::status_glyph),
                 kit::field_text_height(*outcome_, status_text_.c_str(), status_w));
    if (layout) {
      for (int i = 0; i < children(); ++i)
        if (auto &control_above = *child(i);
            (control_above.align() & FL_ALIGN_TOP) && !(control_above.align() & FL_ALIGN_INSIDE))
          kit::caption_above(control_above);
      int ly = y;
      const int rescan_w = kit::button_width("Rescan windows");
      target_->resize(x, ly + caption, std::max(1, left_w - rescan_w - gap), combo);
      rescan_->resize(x + left_w - rescan_w, ly + caption, rescan_w, control);
      ly += caption + combo + row_gap;
      notice_->resize(x, ly, left_w, control);
      ly += control + row_gap;
      const int live_w = check_width("Live preview");
      live_->resize(x, ly, live_w, control);
      tool_->resize(x + live_w + gap, ly + caption, std::max(1, left_w - live_w - gap), combo);
      ly += caption + combo + row_gap;
      int ry = y;
      mode_->resize(right_x, ry + caption, right_w, combo);
      ry += caption + combo + row_gap;
      auto pair = [&](Fl_Widget *a, Fl_Widget *b, int ha, int hb) {
        a->resize(right_x, ry + caption, rhalf, ha);
        b->resize(right_x + rhalf + gap, ry + caption, rhalf2, hb);
        ry += caption + std::max(ha, hb) + row_gap;
      };
      pair(color_, tolerance_, control, control);
      pair(threshold_, comparison_, control, combo);
      pair(coverage_, confidence_, control, control);
      pair(scale_, stable_, control, control);
      pair(repeat_, rate_, combo, control);
      pair(quality_, trigger_, combo, combo);
      keep_->resize(right_x, ry, right_w, control);
      ry += control + row_gap;
      pair(timeout_, unavailable_, control, combo);
      const int note_h =
          std::max(2 * control, kit::field_text_height(*note_, note_->value(), right_w));
      note_->resize(right_x, ry + caption, right_w, note_h);
      ry += caption + note_h;
      const int right_natural = ry - y;
      const int left_natural = (ly - y) + preview_natural + row_gap +
                               2 * (caption + control + row_gap) + 2 * (control + row_gap) +
                               (caption + control + row_gap) + (caption + status_h);
      const int natural = std::max(left_natural, right_natural);
      const int extra = std::max(0, h - natural);
      const int preview_h = preview_natural + extra;
      preview_->resize(x, ly, left_w, preview_h);
      ly += preview_h + row_gap;
      region_x_->resize(x, ly + caption, half, control);
      region_y_->resize(x + half + gap, ly + caption, half2, control);
      ly += caption + control + row_gap;
      region_w_->resize(x, ly + caption, half, control);
      region_h_->resize(x + half + gap, ly + caption, half2, control);
      ly += caption + control + row_gap;
      sample_->resize(x, ly, half, control);
      capture_->resize(x + half + gap, ly, half2, control);
      ly += control + row_gap;
      import_->resize(x, ly, half, control);
      clear_->resize(x + half + gap, ly, half2, control);
      ly += control + row_gap;
      references_->resize(x, ly + caption, left_w, control);
      ly += caption + control + row_gap;
      mark_->resize(x, ly + caption, metric(Metric::status_glyph), status_h);
      outcome_->resize(x + status_left, ly + caption, status_w, status_h);
      ly += caption + status_h;
      return std::max(ly - y, right_natural);
    }
    int ly = y + caption + combo + row_gap + control + row_gap + caption + combo + row_gap;
    ly += preview_natural + row_gap + 2 * (caption + control + row_gap) + 2 * (control + row_gap) +
          (caption + control + row_gap) + (caption + status_h);
    int ry = y + caption + combo + row_gap + 3 * (caption + control + row_gap) +
             3 * (caption + combo + row_gap) + control + row_gap + (caption + control + row_gap);
    const int note_h =
        std::max(2 * control, kit::field_text_height(*note_, note_->value(), right_w));
    ry += caption + note_h;
    return std::max(ly, ry) - y;
  }

  std::string status_text_;
};

class CalibrationDialog final {
public:
  CalibrationDialog(std::filesystem::path path, CalibrationModel seed,
                    const CalibrationAccept &accept,
                    std::span<const platform::EncodedTemplateAsset> owned, Fl_Window *owner,
                    EditorAccessibility *accessibility)
      : path_(std::move(path)), model_(std::move(seed)), controls_(model_.initial_controls()),
        accept_(accept), owner_(owner), accessibility_(accessibility) {
    if (owner_) {
      window_.screen_num(owner_->screen_num());
      window_.position(owner_->x(), owner_->y());
    }
    window_.begin();
    content_ = new CalibrationContent();
    preview_ = content_->preview_;
    target_ = content_->target_;
    tool_ = content_->tool_;
    mode_ = content_->mode_;
    comparison_ = content_->comparison_;
    repeat_ = content_->repeat_;
    quality_ = content_->quality_;
    trigger_ = content_->trigger_;
    unavailable_ = content_->unavailable_;
    region_x_ = content_->region_x_;
    region_y_ = content_->region_y_;
    region_w_ = content_->region_w_;
    region_h_ = content_->region_h_;
    color_ = content_->color_;
    tolerance_ = content_->tolerance_;
    threshold_ = content_->threshold_;
    coverage_ = content_->coverage_;
    confidence_ = content_->confidence_;
    scale_ = content_->scale_;
    stable_ = content_->stable_;
    rate_ = content_->rate_;
    timeout_ = content_->timeout_;
    notice_ = content_->notice_;
    live_ = content_->live_;
    keep_ = content_->keep_;
    rescan_ = content_->rescan_;
    sample_ = content_->sample_;
    capture_ = content_->capture_;
    import_ = content_->import_;
    clear_ = content_->clear_;
    references_ = content_->references_;
    outcome_ = content_->outcome_;
    for (Fl_Widget *widget : std::array<Fl_Widget *, 29>{
             target_,   rescan_,     notice_,   live_,      tool_,       region_x_,
             region_y_, region_w_,   region_h_, sample_,    capture_,    import_,
             clear_,    mode_,       color_,    tolerance_, threshold_,  comparison_,
             coverage_, confidence_, scale_,    stable_,    repeat_,     rate_,
             quality_,  trigger_,    keep_,     timeout_,   unavailable_})
      bind(*widget);
    preview_->selected = [this](const auto region) {
      model_.set_selection(region);
      fill_region();
      evaluate();
    };
    preview_->painted = [this](const double x, const double y, const bool opaque) {
      if (!images_.empty() && images_.size() == model_.references().size() &&
          paint_template_mask(images_.back(), x, y, opaque)) {
        mask_dirty_ = true;
        matcher_.clear();
      }
    };
    auto &buttons = *new kit::ButtonRow;
    const int control = kit::metric(kit::Metric::control_height);
    apply_ = new Fl_Button(0, 0, 0, control, "&Apply calibration");
    bind(*apply_);
    buttons.action(*apply_);
    cancel_ = new Fl_Button(0, 0, 0, control, "&Cancel");
    bind(*cancel_);
    buttons.action(*cancel_);
    buttons.end();
    window_.end();
    window_.set_modal();
    window_.callback(
        [](Fl_Widget *, void *data) { static_cast<CalibrationDialog *>(data)->close(); }, this);
    primary_button(*apply_);
    window_.dialog_actions(*apply_, *cancel_);
    // Caps the client at the old fixed 1060 width at any body size
    // (minimum_width() beyond it scrolls horizontally); a direct-capture
    // target beside the dialog must stay exposed on uncomposited X11.
    frame_ = std::make_unique<kit::DialogFrame>(window_, *content_, buttons, 1060, 1060,
                                                kit::DialogSizing::resizable);
    for (int index = 0; index < window_.children(); ++index)
      if (auto *scroll = dynamic_cast<EditorScroll *>(window_.child(index)))
        window_.resizable(scroll);
    apply_editor_window_appearance(window_);
    if (owner_)
      window_.position(owner_->x() + (owner_->w() - window_.w()) / 2,
                       owner_->y() + (owner_->h() - window_.h()) / 2);
    fill_controls();
    for (const auto &reference : model_.references()) {
      auto loaded = platform::load_profile_template_asset(path_, reference.asset_sha256, owned);
      if (const auto *error = std::get_if<platform::VisualAssetError>(&loaded))
        load_fault_ += "Unavailable template: " + error->message + "\n";
      else
        images_.push_back(std::get<core::TemplateImage>(std::move(loaded)));
    }
    refresh_references();
    refresh_apply_readiness();
    message(load_fault_.empty() ? "Stopped. No capture session. Rescan windows to begin."
                                : load_fault_,
            !load_fault_.empty());
  }
  ~CalibrationDialog() { stop_capture(); }
  [[nodiscard]] std::optional<AcceptedCalibration> run() {
    window_.show();
    while (window_.shown()) Fl::wait();
    return std::move(result_);
  }

private:
  kit::DialogWindow window_{1, 1, 1, 1, "LayerE — X11 visual calibration"};
  CalibrationContent *content_{};
  std::unique_ptr<kit::DialogFrame> frame_{};
  std::filesystem::path path_;
  CalibrationModel model_;
  CalibrationControls controls_;
  const CalibrationAccept &accept_;
  Fl_Window *owner_{};
  EditorAccessibility *accessibility_{};
  std::optional<AcceptedCalibration> result_;
  CalibrationSource source_;
  SteadyTimeout capture_timer_{[this] { tick(); }};
  std::vector<CalibrationTarget> windows_;
  std::vector<core::TemplateImage> images_;
  core::CpuTemplateMatcher matcher_;
  core::CalibrationReadiness readiness_{};
  std::string load_fault_;
  bool mask_dirty_{}, region_dirty_{};
  CalibrationPreview *preview_{};
  Fl_Choice *target_{}, *tool_{}, *mode_{}, *comparison_{}, *repeat_{}, *quality_{}, *trigger_{},
      *unavailable_{};
  Fl_Input *region_x_{}, *region_y_{}, *region_w_{}, *region_h_{}, *color_{}, *tolerance_{},
      *threshold_{}, *coverage_{}, *confidence_{}, *scale_{}, *stable_{}, *rate_{}, *timeout_{};
  Fl_Check_Button *notice_{}, *live_{}, *keep_{};
  Fl_Button *rescan_{}, *sample_{}, *capture_{}, *import_{}, *clear_{}, *apply_{}, *cancel_{};
  Fl_Output *references_{};
  Fl_Multiline_Output *outcome_{};

  void bind(Fl_Widget &widget) {
    widget.callback(
        [](Fl_Widget *w, void *data) { static_cast<CalibrationDialog *>(data)->handle(w); }, this);
  }
  void message(const std::string &text, bool failed = false) {
    std::string reviewed;
    for (std::size_t at = 0;;) {
      const auto newline = text.find('\n', at);
      if (!reviewed.empty()) reviewed += '\n';
      reviewed += review_text(
          text.substr(at, newline == std::string::npos ? std::string::npos : newline - at));
      if (newline == std::string::npos) break;
      at = newline + 1;
    }
    outcome_->value(reviewed.c_str());
    content_->set_status(reviewed, failed);
    if (frame_) frame_->refit(window_.w());
    if (failed) {
      for (int index = 0; index < window_.children(); ++index)
        if (auto *scroll = dynamic_cast<EditorScroll *>(window_.child(index)))
          scroll->reveal(*outcome_);
      if (accessibility_) accessibility_->announce(outcome_, text);
    }
  }
  void fill_region() {
    const auto &r = model_.selection();
    preview_->selection = r;
    region_x_->value(format_decimal(r.x).c_str());
    region_y_->value(format_decimal(r.y).c_str());
    region_w_->value(format_decimal(r.width).c_str());
    region_h_->value(format_decimal(r.height).c_str());
    preview_->redraw();
  }
  void fill_controls() {
    fill_region();
    mode_->value(static_cast<int>(controls_.predicate));
    color_->value(format_rgb(model_.target_color()).c_str());
    tolerance_->value(std::to_string(controls_.tolerance).c_str());
    threshold_->value(std::to_string(controls_.threshold).c_str());
    comparison_->value(static_cast<int>(controls_.comparison));
    coverage_->value(std::to_string(controls_.minimum_percent).c_str());
    confidence_->value(std::to_string(controls_.confidence_percent).c_str());
    scale_->value(std::to_string(controls_.scale_percent).c_str());
    stable_->value(std::to_string(controls_.stable_samples).c_str());
    repeat_->value(static_cast<int>(controls_.repeat));
    rate_->value(std::to_string(controls_.sample_rate_hz).c_str());
    quality_->value(static_cast<int>(controls_.quality));
    trigger_->value(static_cast<int>(controls_.trigger_mode));
    keep_->value(controls_.keep_input);
    timeout_->value(std::to_string(controls_.timeout_ms).c_str());
    unavailable_->value(static_cast<int>(controls_.unavailable));
  }
  bool read_controls() {
    const auto x = parse_anchor(region_x_->value()), y = parse_anchor(region_y_->value()),
               w = parse_anchor(region_w_->value()), h = parse_anchor(region_h_->value());
    const auto color = parse_rgb(color_->value());
    const auto tolerance = parse_count(tolerance_->value(), 0, 255),
               threshold = parse_count(threshold_->value(), 0, 255),
               coverage = parse_count(coverage_->value(), 0, 100),
               confidence = parse_count(confidence_->value(), 0, 100),
               scale = parse_count(scale_->value(), 0, 20),
               stable = parse_count(stable_->value(), 1, 15),
               rate = parse_count(rate_->value(), 1, 60),
               timeout = parse_count(timeout_->value(), 50, 5000);
    if (!x || !y || !w || !h || !core::valid_normalized_region({*x, *y, *w, *h}) || !color ||
        !tolerance || !threshold || !coverage || !confidence || !scale || !stable || !rate ||
        !timeout) {
      readiness_.invalidate();
      refresh_apply_readiness();
      message("Invalid calibration input. All values and the nonempty region must be in range.",
              true);
      return false;
    }
    if (region_dirty_) {
      model_.set_selection({*x, *y, *w, *h});
      region_dirty_ = false;
    }
    preview_->selection = model_.selection();
    model_.set_target_color(*color);
    controls_.predicate = static_cast<CalibrationPredicate>(mode_->value());
    controls_.tolerance = static_cast<int>(*tolerance);
    controls_.threshold = static_cast<int>(*threshold);
    controls_.comparison = static_cast<core::BrightnessComparison>(comparison_->value());
    controls_.minimum_percent = static_cast<int>(*coverage);
    controls_.confidence_percent = static_cast<int>(*confidence);
    controls_.scale_percent = static_cast<int>(*scale);
    controls_.stable_samples = static_cast<int>(*stable);
    controls_.repeat = static_cast<core::PixelRepeatPolicy>(repeat_->value());
    controls_.sample_rate_hz = static_cast<std::uint8_t>(*rate);
    controls_.quality = static_cast<core::CaptureQuality>(quality_->value());
    controls_.trigger_mode = static_cast<core::VisualTriggerMode>(trigger_->value());
    controls_.keep_input = keep_->value() != 0;
    controls_.timeout_ms = static_cast<int>(*timeout);
    controls_.unavailable = static_cast<core::CaptureUnavailablePolicy>(unavailable_->value());
    return true;
  }
  void rescan() {
    stop_capture();
    live_->value(0);
    preview_->frame.reset();
    preview_->redraw();
    readiness_.invalidate();
    clear_editor_menu(*target_);
    windows_.clear();
    refresh_apply_readiness();
    auto scan = source_.scan(model_.profile().game);
    if (scan.fault) {
      message("Unavailable: " + *scan.fault, true);
      return;
    }
    windows_ = std::move(scan.windows);
    for (const auto &window : windows_) {
      const auto index = target_->add("item");
      // Window titles are untrusted: escape FLTK's @ symbol and & mnemonic
      // syntax so the item draws the literal title.
      std::string item;
      for (const char ch : window.label) {
        if (ch == '@' || ch == '&') item += ch;
        item += ch;
      }
      target_->replace(index, item.c_str());
    }
    target_->value(windows_.empty() ? -1 : 0);
    refresh_apply_readiness();
    message(windows_.empty()
                ? "Unavailable: no visible X11 window matches this profile."
                : "Stopped. Select a matching window and acknowledge capture. " + scan.warning,
            windows_.empty());
  }
  void stop_capture() {
    capture_timer_.cancel();
    source_.stop();
  }
  void close() {
    stop_capture();
    live_->value(0);
    window_.hide();
  }
  void start_capture() {
    stop_capture();
    preview_->frame.reset();
    preview_->redraw();
    readiness_.invalidate();
    refresh_apply_readiness();
    const auto selected = target_->value();
    if (!notice_->value() || selected < 0 ||
        static_cast<std::size_t>(selected) >= windows_.size()) {
      live_->value(0);
      message("Unavailable: select a matching window and acknowledge passive capture first.", true);
      return;
    }
    if (!read_controls()) {
      live_->value(0);
      return;
    }
    const auto started = source_.start(windows_[static_cast<std::size_t>(selected)].key,
                                       model_.profile().game, controls_.quality);
    if (started.state == CalibrationStartState::unavailable) {
      live_->value(0);
      message("Unavailable: " + started.diagnostic, true);
      return;
    }
    if (started.state == CalibrationStartState::identity_changed) {
      stop_capture();
      live_->value(0);
      notice_->value(0);
      clear_editor_menu(*target_);
      windows_.clear();
      message("Unavailable: the selected window disappeared or changed identity. Rescan and "
              "acknowledge capture again.",
              true);
      return;
    }
    tick();
  }
  void tick() {
    if (!source_.running() || !window_.shown()) return;
    const auto selected = target_->value();
    const auto key = selected >= 0 && static_cast<std::size_t>(selected) < windows_.size()
                         ? windows_[static_cast<std::size_t>(selected)].key
                         : 0;
    const auto poll = source_.poll(key, SteadyTimeout::Clock::now());
    if (poll.identity_changed) {
      preview_->frame.reset();
      preview_->redraw();
      stop_capture();
      readiness_.invalidate();
      refresh_apply_readiness();
      live_->value(0);
      notice_->value(0);
      clear_editor_menu(*target_);
      windows_.clear();
      message("Unavailable: the selected window disappeared or changed identity. Rescan and "
              "acknowledge capture again.",
              true);
      return;
    }
    if (!poll.result.frame || poll.result.availability != core::CaptureAvailability::available) {
      preview_->frame.reset();
      preview_->redraw();
      readiness_.invalidate();
      refresh_apply_readiness();
      message("Unavailable: " + poll.result.diagnostic, true);
      stop_capture();
      live_->value(0);
      return;
    }
    if (preview_->frame != poll.result.frame) {
      preview_->frame = poll.result.frame;
      preview_->redraw();
      evaluate(poll.result.diagnostic);
    }
    capture_timer_.start(std::chrono::duration_cast<SteadyTimeout::Clock::duration>(
        std::chrono::duration<double>{1.0 / controls_.sample_rate_hz}));
  }
  core::VisualObservation current_observation() const {
    if (controls_.predicate == CalibrationPredicate::template_match)
      return model_.template_state(controls_);
    return model_.pixel_rule(controls_);
  }
  void refresh_apply_readiness() {
    if (windows_.empty())
      target_->deactivate();
    else
      target_->activate();
    if (readiness_.ready_for(current_observation(), controls_.quality))
      apply_->activate();
    else
      apply_->deactivate();
  }
  void evaluate(const std::string &diagnostic = {}) {
    const auto &frame = preview_->frame;
    if (!frame) {
      readiness_.invalidate();
      refresh_apply_readiness();
      message("Stopped. No available captured frame.", true);
      return;
    }
    if (controls_.predicate == CalibrationPredicate::template_match) {
      if (images_.size() != model_.references().size() || images_.empty()) {
        readiness_.invalidate();
        refresh_apply_readiness();
        message("Unavailable: capture or import every template reference first.", true);
        return;
      }
      const auto state = model_.template_state(controls_);
      const auto result = matcher_.evaluate(state, images_, frame->view(), controls_.quality,
                                            frame->available_region, frame->unavailable_regions);
      readiness_.observe(state, result, controls_.quality);
      refresh_apply_readiness();
      message(std::string(result.matched ? "Match" : "No match") + ": template confidence " +
              std::to_string(static_cast<int>(result.confidence * 100)) + "%; candidates " +
              std::to_string(result.candidates_scored) + ". " + diagnostic);
    } else {
      const auto rule = model_.pixel_rule(controls_);
      if (!layerc::capture::region_is_available(rule.region, *frame)) {
        readiness_.invalidate();
        refresh_apply_readiness();
        message("Unavailable: selected region lies outside available capture.", true);
        return;
      }
      const auto result = core::evaluate_pixel_rule(rule, frame->view(), controls_.quality);
      readiness_.observe(rule, result, controls_.quality, true);
      refresh_apply_readiness();
      message(std::string(result.matched ? "Match" : "No match") + ": average " +
              format_rgb(result.average_color) + "; pixels " +
              std::to_string(result.sampled_pixels) + ". " + diagnostic);
    }
  }
  void refresh_references() {
    references_->value((std::to_string(model_.references().size()) + "/" +
                        std::to_string(core::max_template_references) + " references; " +
                        std::to_string(images_.size()) + " loaded")
                           .c_str());
    preview_->tool = tool_->value();
    preview_->mask =
        preview_->tool && !images_.empty() && images_.size() == model_.references().size()
            ? &images_.back()
            : nullptr;
    preview_->redraw();
  }
  bool stage_image(core::TemplateImage image, bool replace = false) {
    if (!core::template_image_has_structure(image)) {
      message(
          "Reference refused: at least 64 visible pixels with light/color variation are required.",
          true);
      return false;
    }
    auto encoded = platform::encode_template_png(image);
    if (const auto *error = std::get_if<platform::VisualAssetError>(&encoded)) {
      message(error->message, true);
      return false;
    }
    image.asset_sha256 =
        core::sha256(std::as_bytes(std::span(std::get<std::vector<std::uint8_t>>(encoded))));
    const core::TemplateReference reference{image.asset_sha256};
    if (replace ? !model_.replace_last_reference(reference) : !model_.add_reference(reference)) {
      message("Reference refused: duplicate reference or maximum reference count reached.", true);
      return false;
    }
    if (replace)
      images_.back() = std::move(image);
    else
      images_.push_back(std::move(image));
    mask_dirty_ = false;
    matcher_.clear();
    refresh_references();
    return true;
  }
  bool finalize_mask() { return !mask_dirty_ || stage_image(images_.back(), true); }
  void handle(Fl_Widget *widget) {
    if (widget == region_x_ || widget == region_y_ || widget == region_w_ || widget == region_h_)
      region_dirty_ = true;
    if ((widget == capture_ || widget == import_) && images_.size() != model_.references().size()) {
      message("Unavailable template references must be repaired or explicitly cleared before "
              "adding new ones.",
              true);
      return;
    }
    if (widget == cancel_) {
      close();
      return;
    }
    if (widget == rescan_) {
      rescan();
      return;
    }
    if (widget == notice_ && !notice_->value()) {
      stop_capture();
      live_->value(0);
      message("Stopped. Capture acknowledgement withdrawn.");
      return;
    }
    if (widget == live_ || widget == target_) {
      if (widget == target_) {
        preview_->frame.reset();
        preview_->redraw();
        readiness_.invalidate();
        refresh_apply_readiness();
      }
      if (live_->value())
        start_capture();
      else {
        stop_capture();
        message("Stopped. Capture session released; preview is frozen.");
      }
      return;
    }
    if (widget == clear_) {
      preview_->mask = nullptr;
      model_.clear_references();
      images_.clear();
      load_fault_.clear();
      mask_dirty_ = false;
      matcher_.clear();
      refresh_references();
      message("References cleared in the calibration draft only.");
      return;
    }
    if (widget == tool_) {
      // Erase can temporarily invalidate a mask. Always permit Restore;
      // validation belongs to Apply or adding another reference, not tool changes.
      refresh_references();
      return;
    }
    if (widget == quality_ && quality_->value() == static_cast<int>(core::CaptureQuality::exact) &&
        controls_.quality != core::CaptureQuality::exact) {
      if (!confirm_prompt(&window_, "Exact capture quality",
                          "Exact capture quality uses more memory and CPU. Continue?",
                          "Use Exact")) {
        quality_->value(static_cast<int>(controls_.quality));
        return;
      }
    }
    if (!read_controls()) return;
    source_.set_quality(controls_.quality);
    if (widget == sample_) {
      if (!preview_->frame ||
          !layerc::capture::region_is_available(model_.selection(), *preview_->frame)) {
        message("Unavailable: start capture and select an available region before sampling color.",
                true);
        return;
      }
      const auto color = model_.sample_color(preview_->frame->view(), controls_.quality);
      if (!color) {
        message("Unavailable: the selection contains no captured pixels.", true);
        return;
      }
      model_.set_target_color(*color);
      color_->value(format_rgb(*color).c_str());
    } else if (widget == capture_) {
      if (!finalize_mask()) return;
      if (!preview_->frame ||
          !layerc::capture::region_is_available(model_.selection(), *preview_->frame)) {
        message("Unavailable: select a nonempty region in an available captured frame.", true);
        return;
      }
      auto image = template_from_selection(preview_->frame->view(), model_.selection());
      if (!image) {
        message("Reference refused: select at least 64 captured pixels.", true);
        return;
      }
      if (!stage_image(std::move(*image))) return;
      controls_.predicate = CalibrationPredicate::template_match;
      mode_->value(static_cast<int>(controls_.predicate));
    } else if (widget == import_) {
      if (!finalize_mask()) return;
      Fl_Native_File_Chooser chooser;
      chooser.type(Fl_Native_File_Chooser::BROWSE_FILE);
      chooser.title("Import a PNG template reference");
      chooser.filter("PNG image\t*.png");
      if (chooser.show() != 0 || !chooser.filename()) return;
      const auto bytes = platform::read_template_asset_bytes(chooser.filename());
      if (!bytes) {
        message("Reference refused: PNG must be a readable plain file of at most 4 MiB.", true);
        return;
      }
      auto decoded = platform::decode_template_png(*bytes);
      if (const auto *error = std::get_if<platform::VisualAssetError>(&decoded)) {
        message(error->message, true);
        return;
      }
      if (!stage_image(std::get<core::TemplateImage>(std::move(decoded)))) return;
      controls_.predicate = CalibrationPredicate::template_match;
      mode_->value(static_cast<int>(controls_.predicate));
    } else if (widget == apply_) {
      if (!finalize_mask()) return;
      // Evaluate only the already captured preview: Apply never starts capture.
      evaluate();
      if (!readiness_.ready_for(current_observation(), controls_.quality)) {
        message(core::calibration_sampling_required, true);
        refresh_apply_readiness();
        return;
      }
      auto built = model_.build_result(controls_, images_);
      if (const auto *error = std::get_if<std::string>(&built)) {
        message("Not applied: " + *error, true);
        return;
      }
      CalibrationDraft draft{std::get<core::VisualProfile>(std::move(built)),
                             controls_.predicate == CalibrationPredicate::template_match
                                 ? images_
                                 : std::vector<core::TemplateImage>{}};
      auto accepted = accept_(draft);
      if (const auto *refusal = std::get_if<std::string>(&accepted)) {
        message("Not applied: " + *refusal, true);
        return;
      }
      result_ = std::get<AcceptedCalibration>(std::move(accepted));
      close();
      return;
    }
    preview_->redraw();
    evaluate();
  }
};
} // namespace

std::optional<AcceptedCalibration>
run_x11_calibration(const std::filesystem::path &profile_path, CalibrationModel model,
                    const CalibrationAccept &accept,
                    const std::span<const platform::EncodedTemplateAsset> owned, Fl_Window *owner,
                    EditorAccessibility *accessibility) {
  // The modal owns all preview timers and X11 resources. No worker, service,
  // polling timer or captured image survives its lifetime.
  CalibrationDialog dialog(profile_path, std::move(model), accept, owned, owner, accessibility);
  return dialog.run();
}
} // namespace layerc::editor
