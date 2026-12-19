#include "calibration_window.hpp"
#include "calibration_mode.hpp"
#include "calibration_resource.h"
#include "test_support.hpp"

#include "layerc/platform/visual_assets_windows.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

namespace layerc::calibration {

// No calibration process, live capture, asset files or production settings are
// opened. Both production reference paths share this acceptance operation;
// capture additionally exercises the real crop/downscale operation.
struct CalibrationWindowTestAccess {
  // One cooldown fixture: every hidden dialog seeds its model from it.
  static const layerc::core::GameProfile &fixture_profile() {
    static const auto profile = [] {
      layerc::core::GameProfile value;
      value.id = "calibration-fixture";
      value.name = "Calibration Fixture";
      value.game.executable_name = "calibration-fixture.exe";
      value.cooldowns.push_back(
          {.id = "dash", .name = "Dash", .duration = std::chrono::seconds{5}});
      return value;
    }();
    return profile;
  }
  static void open(CalibrationWindow &window,
                   const std::optional<layerc::core::VisualProfile> &visual =
                       std::nullopt) {
    window.profile_ = fixture_profile();
    window.model_ =
        layerc::editor::CalibrationModel::open(window.profile_, "dash", visual);
  }
  static const layerc::editor::CalibrationModel &
  model(const CalibrationWindow &window) {
    return *window.model_;
  }
  static void select(CalibrationWindow &window,
                     const layerc::core::NormalizedRegion region) {
    if (!window.model_) open(window);
    window.model_->set_selection(region);
    window.template_matcher_.clear();
  }
  static void load(CalibrationWindow &window,
                   const layerc::core::TemplateState &state) {
    layerc::core::VisualProfile visual;
    visual.profile_id = fixture_profile().id;
    visual.observations.emplace_back(state);
    visual.triggers.push_back({.cooldown_id = "dash",
                               .observation_id = state.id,
                               .enabled = true});
    open(window, visual);
  }
  // Paint setup without product resource creation: fixed test palette
  // colors and the borrowed scoped input brush; no font or other brushes
  // are needed by paint_preview.
  static void prepare_paint(CalibrationWindow &window, const HWND dialog,
                            const HBRUSH input_brush) {
    window.palette_.input = RGB(0x21, 0x2A, 0x33);
    window.palette_.muted = RGB(0x8A, 0x94, 0x9C);
    window.palette_.selection = RGB(0x3F, 0x7F, 0xBF);
    window.input_brush_ = input_brush;
    window.preview_.attach(GetDlgItem(dialog, IDC_CAL_PREVIEW));
  }

  static void clear_frame(CalibrationWindow &window) {
    window.preview_.clear_frame();
  }

  static INT_PTR draw_item(CalibrationWindow &window, const HWND dialog,
                           DRAWITEMSTRUCT &draw) {
    return window.handle_message(dialog, WM_DRAWITEM, 0,
                                 reinterpret_cast<LPARAM>(&draw));
  }

  static void frame(CalibrationWindow &window,
                    std::shared_ptr<const layerc::capture::CaptureFrame> frame) {
    window.preview_.set_frame(std::move(frame));
  }
  static auto capture(const CalibrationWindow &window) {
    return window.captured_reference_image();
  }
  static bool append(CalibrationWindow &window,
                     const layerc::platform::ImportedTemplateAsset &asset) {
    if (!window.model_) open(window);
    return window.append_template_reference(asset);
  }
  static auto state(const CalibrationWindow &window) {
    return window.model_->template_state(window.controls());
  }
  static auto controls(const CalibrationWindow &window) {
    return window.controls();
  }
  static void controls(CalibrationWindow &window,
                       const layerc::editor::CalibrationControls &values) {
    window.write_controls(values);
  }
  static const auto &selection(const CalibrationWindow &window) {
    return window.model_->selection();
  }
  static void image(CalibrationWindow &window,
                    layerc::core::TemplateImage image) {
    window.template_images_.push_back(std::move(image));
  }
  static const auto &images(const CalibrationWindow &window) {
    return window.template_images_;
  }
  static void attach(CalibrationWindow &window, HWND dialog) {
    window.dialog_ = dialog;
    // A fixture that already loaded a model keeps its selection: only a fresh
    // dialog takes the full-frame readiness region.
    if (!window.model_) {
      open(window);
      window.model_->set_selection({0.0, 0.0, 1.0, 1.0});
    }
    window.quality_ = window.model_->initial_controls().quality;
    window.initializing_ = true;
    window.initialize_controls();
    window.initializing_ = false;
  }
  static bool ready(const CalibrationWindow &window) {
    return window.sampling_ready();
  }
  static void evaluate(CalibrationWindow &window) {
    window.update_match_status();
  }
  static void quality(CalibrationWindow &window,
                      layerc::core::CaptureQuality value) {
    window.quality_ = value;
    window.refresh_apply_readiness();
  }
  static void redraw(CalibrationWindow &window, HWND preview,
                     POINT start, POINT end) {
    window.preview_.attach(preview);
    window.preview_.begin_drag(start);
    window.update_region_from_pointer(end, true);
    window.preview_.finish_drag();
    window.preview_.attach(nullptr);
  }
};

} // namespace layerc::calibration

namespace {

using layerc::calibration::CalibrationWindow;
using Access = layerc::calibration::CalibrationWindowTestAccess;

INT_PTR CALLBACK readiness_dialog_proc(HWND, UINT message, WPARAM, LPARAM) {
  return message == WM_INITDIALOG ? TRUE : FALSE;
}
struct ReadinessDialog final {
  HWND handle = CreateDialogParamW(
      GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CALIBRATION), nullptr,
      readiness_dialog_proc, 0);
  ~ReadinessDialog() { if (handle != nullptr) DestroyWindow(handle); }
};
using layerc::core::NormalizedRegion;
using layerc::test::expect;

constexpr NormalizedRegion selected{0.25, 0.375, 0.125, 0.25};
constexpr NormalizedRegion search{0.1875, 0.25, 0.25, 0.5};

std::shared_ptr<layerc::capture::CaptureFrame> frame(std::uint8_t seed) {
  auto image = std::make_shared<layerc::capture::CaptureFrame>();
  image->width = image->height = 128;
  image->pixels.resize(128U * 128U);
  for (std::uint32_t y = 0; y < 128; ++y)
    for (std::uint32_t x = 0; x < 128; ++x)
      image->pixels[y * 128U + x] = {static_cast<std::uint8_t>(x),
                                    static_cast<std::uint8_t>(y), seed};
  return image;
}

layerc::platform::ImportedTemplateAsset asset(
    const char identity, layerc::core::TemplateImage image) {
  const std::string hash(64, identity);
  image.asset_sha256 = hash;
  return {.reference = {.asset_sha256 = hash},
          .image = std::move(image), .path = {}};
}

layerc::platform::ImportedTemplateAsset imported(const char identity) {
  layerc::core::TemplateImage image;
  image.width = image.height = 16;
  image.pixels.resize(256);
  image.alpha.assign(256, 255);
  for (std::uint32_t y = 0; y < 16; ++y)
    for (std::uint32_t x = 0; x < 16; ++x)
      image.pixels[y * 16U + x] = {static_cast<std::uint8_t>(x * 8U),
                                  static_cast<std::uint8_t>(y * 8U), 40};
  return asset(identity, std::move(image));
}

void expect_geometry(const CalibrationWindow &window,
                     const NormalizedRegion crop,
                     const NormalizedRegion expected_search) {
  const auto &state = Access::state(window);
  expect(Access::selection(window) == crop &&
             state.expected_width == crop.width &&
             state.expected_height == crop.height &&
             state.search_region == expected_search,
         "references must preserve the explicit crop and expected/search geometry");
  expect(Access::state(window).search_region == expected_search,
         "reading/applying controls must not replace search with the crop");
}

auto snapshot(const CalibrationWindow &window) {
  return std::tuple{Access::state(window), Access::images(window),
                    Access::selection(window)};
}

} // namespace

void calibration_reference_geometry_contracts() {
  CalibrationWindow window({});
  Access::select(window, selected);
  for (std::uint8_t index = 0; index < 2; ++index) {
    Access::frame(window, frame(index));
    auto crop = Access::capture(window);
    if (!expect(crop && crop->width == 16 && crop->height == 32 &&
                    crop->pixels.front().red == 32 &&
                    crop->pixels.front().green == 48,
                "successive captures must crop the same selected source pixels"))
      return;
    expect(Access::append(window,
                          asset(static_cast<char>('a' + index), std::move(*crop))),
           "distinct captured references must be accepted");
    expect_geometry(window, selected, search);
  }
  for (const char identity : {'c', 'd'}) {
    expect(Access::append(window, imported(identity)),
           "distinct imports must be accepted without recapturing the search area");
    expect_geometry(window, selected, search);
  }
  expect(Access::state(window).references.size() == 4 &&
             Access::images(window).size() == 4,
         "two captures and two imports must retain all four reference images");
  const auto references = Access::state(window).references;
  const auto images = Access::images(window);
  const HWND preview = CreateWindowExW(
      0, L"STATIC", L"Disposable calibration selection", WS_POPUP,
      0, 0, 128, 128, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (preview == nullptr) {
    expect(false, "the hidden selection fixture must exist");
    return;
  }
  Access::redraw(window, preview, {16, 32}, {48, 64});
  DestroyWindow(preview);
  expect_geometry(window, {0.125, 0.25, 0.25, 0.25}, {0.0, 0.125, 0.5, 0.5});
  expect(Access::state(window).references == references &&
             Access::images(window) == images,
         "only an explicit redraw may replace geometry, never the references");
  const auto crop = Access::capture(window);
  expect(crop && crop->width == 32 && crop->height == 32,
         "the next capture must honor the explicitly redrawn crop");
}

void calibration_reference_loaded_contracts() {
  CalibrationWindow window({});
  layerc::core::TemplateState state;
  state.id = "loaded-reference";
  state.name = "Loaded reference";
  state.search_region = {0.125, 0.125, 0.75, 0.5};
  state.expected_width = 0.125;
  state.expected_height = 0.25;
  expect(Access::append(window, imported('a')),
         "the loaded fixture must already own a reference");
  state.references = Access::state(window).references;
  Access::load(window, state);
  const NormalizedRegion crop{0.4375, 0.25, 0.125, 0.25};
  for (const char identity : {'b', 'c'}) {
    expect(Access::append(window, imported(identity)),
           "a loaded calibration may append references");
    expect_geometry(window, crop, state.search_region);
  }
  Access::frame(window, frame(1));
  const auto captured = Access::capture(window);
  expect(captured && captured->width == 16 && captured->height == 32,
         "a restored crop must use persisted expected dimensions, not search size");
  expect(Access::state(window).references.size() == 3 &&
             Access::images(window).size() == 3,
         "new references must not replace the loaded reference");

  CalibrationWindow narrow_window({});
  state.search_region = {0.0, 0.0, 0.125, 0.125};
  state.expected_width = state.expected_height = 0.25;
  Access::load(narrow_window, state);
  expect_geometry(narrow_window, {0.0, 0.0, 0.25, 0.25}, state.search_region);
  expect(layerc::core::valid_normalized_region(Access::selection(narrow_window)),
         "restoring an unusual search must still produce an in-bounds crop");
}

void calibration_reference_negative_contracts() {
  CalibrationWindow window({});
  Access::select(window, selected);
  const auto before_empty_capture = snapshot(window);
  expect(!Access::capture(window) && snapshot(window) == before_empty_capture,
         "a missing frame must not change calibration state");
  const auto first = imported('a');
  expect(Access::append(window, first), "the first import must be accepted");
  const auto before_duplicate = snapshot(window);
  expect(!Access::append(window, first) && snapshot(window) == before_duplicate,
         "a duplicate import/capture must be a complete no-op");
  for (const char identity : {'b', 'c', 'd'})
    expect(Access::append(window, imported(identity)),
           "four distinct references must be accepted");
  const auto before_limit = snapshot(window);
  expect(!Access::append(window, imported('e')) && snapshot(window) == before_limit,
         "a fifth reference must not change geometry, references or image state");
  expect_geometry(window, selected, search);

  Access::frame(window, frame(2));
  const NormalizedRegion edge{0.9375, 0.875, 0.0625, 0.125};
  Access::select(window, edge);
  expect_geometry(window, edge, {0.875, 0.75, 0.125, 0.25});
  const auto crop = Access::capture(window);
  expect(crop && crop->width == 8 && crop->height == 16 &&
             layerc::core::valid_normalized_region(
                 Access::state(window).search_region),
         "edge expansion must stay in bounds and leave the crop unchanged");
  Access::select(window, {0.99, 0.99, 0.001, 0.001});
  const auto before_small_capture = snapshot(window);
  expect(!Access::capture(window) && snapshot(window) == before_small_capture,
         "a crop with fewer than 64 pixels must fail without installing a reference");
}

void calibration_sampling_readiness_contracts() {
  using layerc::core::CaptureQuality;
  ReadinessDialog dialog;
  if (!expect(dialog.handle != nullptr,
              "the hidden calibration readiness resource must load")) return;
  CalibrationWindow window({});
  Access::attach(window, dialog.handle);
  const HWND apply = GetDlgItem(dialog.handle, IDC_CAL_APPLY);
  expect(!Access::ready(window) && !IsWindowEnabled(apply),
         "untouched native calibration must disable Apply");
  auto captured = frame(11);
  captured->available_region = {0.0, 0.0, 1.0, 1.0};
  Access::frame(window, captured);
  Access::evaluate(window);
  expect(Access::ready(window) && IsWindowEnabled(apply),
         "a genuinely evaluated negative pixel result enables native Apply");
  Access::quality(window, CaptureQuality::low);
  expect(!Access::ready(window) && !IsWindowEnabled(apply),
         "native quality changes cannot reuse differently sampled evidence");
  Access::evaluate(window);
  expect(Access::ready(window) && IsWindowEnabled(apply),
         "native reevaluation records the newly selected quality");
  Access::frame(window, nullptr);
  Access::evaluate(window);
  expect(!Access::ready(window) && !IsWindowEnabled(apply),
         "clearing the native preview clears sampling readiness");
  layerc::core::TemplateState state;
  state.id = "readiness-template";
  state.name = "Readiness template";
  state.references.push_back({.asset_sha256 = std::string(64, 'a')});
  Access::load(window, state);
  SendDlgItemMessageW(dialog.handle, IDC_CAL_PREDICATE, CB_SETCURSEL,
      layerc::calibration::calibration_mode_index(
          layerc::calibration::CalibrationMode::template_match), 0);
  Access::evaluate(window);
  expect(!Access::ready(window) && !IsWindowEnabled(apply),
         "loaded native references without a captured frame are not evidence");
  Access::frame(window, captured);
  Access::evaluate(window);
  expect(!Access::ready(window) && !IsWindowEnabled(apply),
         "missing native template image bytes cannot enable Apply");
}

// F06: the native dialog is an adapter over the shared calibration model, so an
// untouched assignment keeps its persisted fractions and the model owns
// refusal, observation naming and trigger policy.
void calibration_model_adapter_contracts() {
  using layerc::core::CaptureQuality;
  using layerc::core::VisualProfile;
  using layerc::editor::CalibrationControls;
  using layerc::editor::CalibrationModel;

  ReadinessDialog template_dialog;
  ReadinessDialog coverage_dialog;
  ReadinessDialog mode_dialog;
  ReadinessDialog missing_dialog;
  if (!expect(template_dialog.handle != nullptr &&
                  coverage_dialog.handle != nullptr &&
                  mode_dialog.handle != nullptr &&
                  missing_dialog.handle != nullptr,
              "the hidden calibration dialogs must load"))
    return;

  // An existing template assignment with fractions the percentage controls
  // cannot express.
  layerc::core::TemplateState template_state;
  template_state.id = "dash-visual";
  template_state.name = "Dash Ready";
  template_state.search_region = {0.25, 0.25, 0.5, 0.5};
  template_state.expected_width = 0.25;
  template_state.expected_height = 0.25;
  template_state.confidence_threshold = 0.904;
  template_state.scale_tolerance = 0.054;
  template_state.references.push_back({.asset_sha256 = std::string(64, 'a')});

  CalibrationWindow window({});
  Access::load(window, template_state);
  Access::image(window, imported('a').image);
  Access::attach(window, template_dialog.handle);
  auto built = Access::model(window).build_result(Access::controls(window),
                                                  Access::images(window));
  const auto *visual = std::get_if<VisualProfile>(&built);
  const auto *kept_state =
      visual == nullptr || visual->observations.empty()
          ? nullptr
          : std::get_if<layerc::core::TemplateState>(&visual->observations.front());
  expect(kept_state != nullptr && kept_state->confidence_threshold == 0.904 &&
             kept_state->scale_tolerance == 0.054,
         "an untouched template assignment must keep 0.904 confidence and "
         "0.054 scale tolerance");

  // Only an explicit edit replaces the persisted fraction.
  SetDlgItemTextW(template_dialog.handle, IDC_CAL_CONFIDENCE, L"80");
  built = Access::model(window).build_result(Access::controls(window),
                                             Access::images(window));
  visual = std::get_if<VisualProfile>(&built);
  kept_state =
      visual == nullptr || visual->observations.empty()
          ? nullptr
          : std::get_if<layerc::core::TemplateState>(&visual->observations.front());
  expect(kept_state != nullptr && kept_state->confidence_threshold == 0.80 &&
             kept_state->scale_tolerance == 0.054,
         "an edited confidence control must replace its fraction while an "
         "untouched scale tolerance keeps its own");

  // A coverage rule has the same preservation contract.
  layerc::core::PixelRule coverage;
  coverage.id = "dash-visual";
  coverage.name = "Dash Ready";
  coverage.region = {0.25, 0.25, 0.25, 0.25};
  coverage.predicate =
      layerc::core::ColorCoveragePredicate{0x336699U, 12, 0.604};
  VisualProfile coverage_visual;
  coverage_visual.profile_id = Access::fixture_profile().id;
  coverage_visual.observations.emplace_back(coverage);
  coverage_visual.triggers.push_back(
      {.cooldown_id = "dash", .observation_id = "dash-visual", .enabled = true});
  CalibrationWindow coverage_window({});
  Access::open(coverage_window, coverage_visual);
  Access::attach(coverage_window, coverage_dialog.handle);
  const auto coverage_result = Access::model(coverage_window).build_result(
      Access::controls(coverage_window), {});
  const auto *coverage_profile = std::get_if<VisualProfile>(&coverage_result);
  const auto *coverage_rule =
      coverage_profile == nullptr || coverage_profile->observations.empty()
          ? nullptr
          : std::get_if<layerc::core::PixelRule>(
                &coverage_profile->observations.front());
  const auto *kept_coverage =
      coverage_rule == nullptr
          ? nullptr
          : std::get_if<layerc::core::ColorCoveragePredicate>(
                &coverage_rule->predicate);
  expect(kept_coverage != nullptr && kept_coverage->minimum_fraction == 0.604,
         "an untouched coverage assignment must keep 0.604 minimum fraction");

  // Every mode round-trips through the dialog adapter, as do the trigger
  // policy controls.
  CalibrationWindow modes({});
  Access::attach(modes, mode_dialog.handle);
  for (const auto predicate :
       {layerc::editor::CalibrationPredicate::average_color,
        layerc::editor::CalibrationPredicate::brightness,
        layerc::editor::CalibrationPredicate::coverage,
        layerc::editor::CalibrationPredicate::template_match}) {
    auto values = Access::controls(modes);
    values.predicate = predicate;
    Access::controls(modes, values);
    expect(Access::controls(modes).predicate == predicate,
           "every calibration mode must round-trip through the dialog");
  }
  auto values = Access::controls(modes);
  values.predicate = layerc::editor::CalibrationPredicate::brightness;
  values.comparison = layerc::core::BrightnessComparison::below;
  values.threshold = 200;
  values.repeat = layerc::core::PixelRepeatPolicy::when_fully_ready;
  values.trigger_mode = layerc::core::VisualTriggerMode::confirm_input;
  values.keep_input = false;
  values.timeout_ms = 750;
  values.sample_rate_hz = 15;
  values.quality = CaptureQuality::exact;
  Access::controls(modes, values);
  const auto read = Access::controls(modes);
  expect(read.predicate == values.predicate &&
             read.comparison == values.comparison &&
             read.threshold == values.threshold && read.repeat == values.repeat &&
             read.trigger_mode == values.trigger_mode &&
             read.keep_input == values.keep_input &&
             read.timeout_ms == values.timeout_ms &&
             read.sample_rate_hz == values.sample_rate_hz &&
             read.quality == values.quality,
         "comparison, repeat, trigger mode, timeout, rate and quality must "
         "round-trip through the dialog");

  // The model owns refusal: an unknown cooldown, a missing template asset and
  // input confirmation without a binding.
  expect(!CalibrationModel::open(Access::fixture_profile(), "missing",
                                std::nullopt)
              .has_value(),
         "an unknown cooldown must be refused by the shared model");
  auto confirm = Access::controls(window);
  confirm.trigger_mode = layerc::core::VisualTriggerMode::confirm_input;
  Access::controls(window, confirm);
  const auto unbound =
      Access::model(window).build_result(Access::controls(window),
                                        Access::images(window));
  const auto *unbound_reason = std::get_if<std::string>(&unbound);
  expect(unbound_reason != nullptr &&
             unbound_reason->find(
                 "Input confirmation requires a captured input binding") !=
                 std::string::npos,
         "input confirmation without a binding must be refused");
  CalibrationWindow missing_assets({});
  Access::load(missing_assets, template_state);
  Access::attach(missing_assets, missing_dialog.handle);
  const auto missing = Access::model(missing_assets).build_result(
      Access::controls(missing_assets), Access::images(missing_assets));
  const auto *missing_reason = std::get_if<std::string>(&missing);
  expect(missing_reason != nullptr &&
             missing_reason->find("must be available and contain visible") !=
                 std::string::npos,
         "a missing template asset must be refused with the shared message");

  // Observation identities stay unique through the model's naming rule.
  VisualProfile collision;
  collision.profile_id = Access::fixture_profile().id;
  collision.observations.emplace_back(coverage);
  auto bumped =
      CalibrationModel::open(Access::fixture_profile(), "dash", collision);
  expect(bumped.has_value() &&
             bumped->trigger().observation_id == "dash-visual-2",
         "a colliding observation identity must take the next numeric suffix");
}

void calibration_preview_paint_contracts() {
  CalibrationWindow window({});
  ReadinessDialog dialog;
  if (!expect(dialog.handle != nullptr, "preview paint dialog should be created"))
    return;
  struct ScopedBrush final {
    HBRUSH handle = CreateSolidBrush(RGB(0x21, 0x2A, 0x33));
    ~ScopedBrush() {
      if (handle != nullptr)
        DeleteObject(handle);
    }
  } input_brush;
  Access::attach(window, dialog.handle);
  Access::prepare_paint(window, dialog.handle, input_brush.handle);
  const HWND preview = GetDlgItem(dialog.handle, IDC_CAL_PREVIEW);
  if (!expect(preview != nullptr, "the calibration dialog owns a preview control"))
    return;
  MoveWindow(preview, 0, 0, 320, 200, TRUE);
  RECT client{};
  GetClientRect(preview, &client);
  if (!expect(client.right > 100 && client.bottom > 100,
             "preview control sized ~320x200, actual " +
                 std::to_string(client.right) + "x" +
                 std::to_string(client.bottom)))
    return;
  // The sunken border insets the client rect; the paint layout derives the
  // letterboxed image rect from that client size (2:1 source height).
  const int client_w = client.right;
  const int client_h = client.bottom;
  const int image_h = static_cast<int>(std::lround(client_w / 2.0));
  const int image_top = (client_h - image_h) / 2;
  const int image_bottom = image_top + image_h;
  const int qx1 = client_w / 4;
  const int qx2 = client_w * 3 / 4;
  const int qy1 = image_top + (image_bottom - image_top) / 4;
  const int qy2 = image_top + (image_bottom - image_top) * 3 / 4;

  // Four-color asymmetric quadrants: TL red, TR green, BL blue, BR white.
  // Swapping swaps only the TL/BR pair so replacement is observable.
  const auto make_frame = [](const bool swapped) {
    auto image = std::make_shared<layerc::capture::CaptureFrame>();
    image->width = 128;
    image->height = 64;
    const layerc::core::RgbPixel red{255, 0, 0};
    const layerc::core::RgbPixel green{0, 255, 0};
    const layerc::core::RgbPixel blue{0, 0, 255};
    const layerc::core::RgbPixel white{255, 255, 255};
    image->pixels.resize(128U * 64U);
    for (std::uint32_t y = 0; y < 64; ++y)
      for (std::uint32_t x = 0; x < 128; ++x)
        image->pixels[y * 128U + x] =
            y < 32 ? (x < 64 ? (swapped ? white : red) : green)
                   : (x < 64 ? blue : (swapped ? red : white));
    return image;
  };

  struct PaintSurface final {
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = nullptr;
    HGDIOBJ original = nullptr;
    PaintSurface() {
      BITMAPINFO info{};
      info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      info.bmiHeader.biWidth = 320;
      info.bmiHeader.biHeight = -200;
      info.bmiHeader.biPlanes = 1;
      info.bmiHeader.biBitCount = 32;
      info.bmiHeader.biCompression = BI_RGB;
      void *bits = nullptr;
      bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
      if (bitmap != nullptr)
        original = SelectObject(dc, bitmap);
      if (bits != nullptr) {
        auto *pixels = static_cast<std::uint32_t *>(bits);
        for (int i = 0; i < 320 * 200; ++i)
          pixels[i] = 0x00FF00FFU; // magenta sentinel
      }
    }
    ~PaintSurface() {
      if (original != nullptr)
        SelectObject(dc, original);
      if (bitmap != nullptr)
        DeleteObject(bitmap);
      if (dc != nullptr)
        DeleteDC(dc);
    }
  } surface;
  if (!expect(surface.dc != nullptr && surface.bitmap != nullptr,
             "the paint surface DIB should be created"))
    return;
  const auto paint = [&] {
    DRAWITEMSTRUCT draw{};
    draw.CtlType = ODT_STATIC;
    draw.CtlID = IDC_CAL_PREVIEW;
    draw.hwndItem = preview;
    draw.hDC = surface.dc;
    SetRect(&draw.rcItem, 0, 0, client_w, client_h);
    return Access::draw_item(window, dialog.handle, draw) == TRUE;
  };
  const auto pixel = [&](const int x, const int y) {
    return GetPixel(surface.dc, x, y);
  };

  Access::frame(window, make_frame(false));
  expect(paint(), "WM_DRAWITEM for the preview paints and returns TRUE");
  const COLORREF letterbox = pixel(2, 2);
  expect(letterbox == RGB(0x21, 0x2A, 0x33) &&
             letterbox == pixel(client_w - 3, client_h - 3) &&
             letterbox == pixel(client_w / 2, 2) &&
             letterbox == pixel(client_w / 2, client_h - 3),
         "letterbox bands fill with the controlled input color, corner=" +
             std::to_string(static_cast<unsigned long>(letterbox)));
  expect(pixel(qx1, qy1) == RGB(255, 0, 0) && pixel(qx2, qy1) == RGB(0, 255, 0) &&
             pixel(qx1, qy2) == RGB(0, 0, 255) &&
             pixel(qx2, qy2) == RGB(255, 255, 255),
         "quadrant interiors keep channel order and orientation, TL=" +
             std::to_string(static_cast<unsigned long>(pixel(qx1, qy1))) +
             " TR=" + std::to_string(static_cast<unsigned long>(pixel(qx2, qy1))) +
             " BL=" + std::to_string(static_cast<unsigned long>(pixel(qx1, qy2))) +
             " BR=" + std::to_string(static_cast<unsigned long>(pixel(qx2, qy2))));

  Access::frame(window, make_frame(true));
  expect(paint(), "repainting after frame replacement returns TRUE");
  expect(pixel(qx1, qy1) == RGB(255, 255, 255) &&
             pixel(qx2, qy2) == RGB(255, 0, 0) &&
             pixel(qx2, qy1) == RGB(0, 255, 0) && pixel(qx1, qy2) == RGB(0, 0, 255),
         "a replaced frame repaints with the new quadrant colors");

  const auto before_selection = Access::selection(window);
  Access::clear_frame(window);
  expect(paint(), "repainting after clearing the frame returns TRUE");
  expect(pixel(qx1, qy1) == letterbox && pixel(qx2, qy1) == letterbox &&
             pixel(qx1, qy2) == letterbox && pixel(qx2, qy2) == letterbox,
         "all four quadrant interior points return to the controlled fill");
  bool waiting_glyphs = false;
  for (int y = client_h / 2 - 10; y < client_h / 2 + 10; ++y)
    for (int x = 60; x < client_w - 60; ++x)
      waiting_glyphs |= pixel(x, y) != letterbox;
  expect(waiting_glyphs,
         "clearing the frame restores waiting-text glyph ink at the center");
  expect(Access::selection(window) == before_selection,
         "clearing the frame keeps the selection");
}
