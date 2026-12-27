#include "test_support.hpp"

#include "layerc/capture/capture.hpp"
#include "layerc/capture/visual_evaluation.hpp"
#include "layerc/runtime/daemon_kernel.hpp"

#if defined(_WIN32)
#include "capture_backend.hpp"
#include "layerc/capture/window_capture.hpp"
#endif

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

void capture_math_contracts() {
  using layerc::capture::region_is_available;
  using layerc::core::NormalizedRegion;
  using layerc::test::expect;
  expect(region_is_available({0.2, 0.2, 0.2, 0.2},
                             {0.1, 0.1, 0.8, 0.8}),
         "a rule inside the fallback output should remain available");
  expect(!region_is_available({0.0, 0.2, 0.2, 0.2},
                              {0.1, 0.1, 0.8, 0.8}),
         "a rule crossing the fallback output should be unavailable");
  expect(region_is_available({0.0, 0.0, 1.0, 1.0},
                             {0.0, 0.0, 1.0, 1.0}),
         "a full WGC frame should contain every normalized rule");
  constexpr double epsilon = 1e-9;
  expect(region_is_available({0.1 - epsilon * 0.5, 0.1 - epsilon * 0.5,
                              0.2, 0.2},
                             {0.1, 0.1, 0.8, 0.8}),
         "availability tolerance should expand the left and top symmetrically");
  expect(!region_is_available({0.1 - epsilon * 2.0, 0.1, 0.2, 0.2},
                              {0.1, 0.1, 0.8, 0.8}),
         "regions beyond the symmetric tolerance should remain unavailable");
  expect(layerc::capture::capture_sample_dimensions(
             1920, 1080, layerc::core::CaptureQuality::low) ==
             std::pair<std::uint32_t, std::uint32_t>{64, 36},
         "low capture should use an aspect-preserving 64-pixel bound");
  expect(layerc::capture::capture_sample_dimensions(
             3840, 2160, layerc::core::CaptureQuality::balanced) ==
             std::pair<std::uint32_t, std::uint32_t>{256, 144},
         "balanced capture should use an aspect-preserving 256-pixel bound");
  expect(layerc::capture::capture_sample_dimensions(
             3840, 2160, layerc::core::CaptureQuality::exact) ==
             std::pair<std::uint32_t, std::uint32_t>{3840, 2160},
         "exact capture should retain every source pixel");
  using layerc::capture::OutputRotation;
  using layerc::capture::PixelBounds;
  using layerc::capture::transform_output_crop;
  const PixelBounds crop{100, 200, 300, 500};
  expect(transform_output_crop(crop, 1080, 1920,
                               OutputRotation::identity) == crop,
         "identity outputs should retain logical crop coordinates");
  expect(transform_output_crop(crop, 1080, 1920,
                               OutputRotation::rotate90) ==
             PixelBounds{200, 780, 500, 980},
         "90-degree outputs should swap axes and reverse logical X");
  expect(transform_output_crop(crop, 1080, 1920,
                               OutputRotation::rotate180) ==
             PixelBounds{780, 1420, 980, 1720},
         "180-degree outputs should reverse both axes");
  expect(transform_output_crop(crop, 1080, 1920,
                               OutputRotation::rotate270) ==
             PixelBounds{1420, 100, 1720, 300},
         "270-degree outputs should swap axes and reverse logical Y");

  layerc::capture::CaptureFrame frame;
  frame.available_region = {0.0, 0.0, 1.0, 1.0};
  frame.unavailable_regions.push_back({0.4, 0.4, 0.2, 0.2});
  expect(!region_is_available({0.45, 0.45, 0.1, 0.1}, frame),
         "rules overlapping excluded overlay pixels should be unavailable");
  expect(region_is_available({0.2, 0.2, 0.2, 0.2}, frame),
         "rules touching but not entering an excluded region should remain available");

  static_assert(std::is_same_v<
                decltype(layerc::capture::CapturePoll::window),
                layerc::runtime::WindowId>);
  const layerc::runtime::WindowId window{42};
  auto valid_frame = std::make_shared<layerc::capture::CaptureFrame>();
  valid_frame->width = 2;
  valid_frame->height = 2;
  valid_frame->pixels.resize(4);
  auto valid_poll = layerc::capture::normalize_capture_poll(
      window, {.availability = layerc::core::CaptureAvailability::available,
               .backend = layerc::core::CaptureBackendKind::none,
               .diagnostic = "valid",
               .frame = valid_frame});
  expect(valid_poll.window == window &&
             valid_poll.result.availability ==
                 layerc::core::CaptureAvailability::available &&
             valid_poll.result.frame == valid_frame &&
             valid_poll.result.diagnostic == "valid",
         "the keyed seam should preserve a valid available frame");

  auto short_frame = std::make_shared<layerc::capture::CaptureFrame>(
      *valid_frame);
  short_frame->pixels.pop_back();
  const auto short_poll = layerc::capture::normalize_capture_poll(
      window, {.availability = layerc::core::CaptureAvailability::available,
               .frame = short_frame});
  expect(short_poll.result.availability ==
                 layerc::core::CaptureAvailability::unavailable &&
             !short_poll.result.frame,
         "an undersized available frame should become unavailable");

  auto oversized_frame = std::make_shared<layerc::capture::CaptureFrame>(
      *valid_frame);
  oversized_frame->pixels.push_back({});
  const auto oversized_poll = layerc::capture::normalize_capture_poll(
      window, {.availability = layerc::core::CaptureAvailability::available,
               .frame = oversized_frame});
  expect(oversized_poll.result.availability ==
                 layerc::core::CaptureAvailability::unavailable &&
             !oversized_poll.result.frame,
         "a tightly packed frame should reject pixels outside its bounds");

  // Only a capture addressed by the target's own native identity is
  // target_bound; the shared seam keeps whatever the backend reported.
  const layerc::capture::CapturePollResult default_binding;
  expect(default_binding.binding ==
                 layerc::capture::CaptureTargetBinding::target_bound,
         "capture results default to a target-bound association");
  for (const auto binding :
       {layerc::capture::CaptureTargetBinding::monitor_crop,
        layerc::capture::CaptureTargetBinding::user_selected_window}) {
    const auto preserved = layerc::capture::normalize_capture_poll(
        window, {.availability = layerc::core::CaptureAvailability::unavailable,
                 .backend = layerc::core::CaptureBackendKind::pipewire_portal,
                 .diagnostic = "portal_pending",
                 .frame = {},
                 .recovery = layerc::capture::CaptureRecovery::none,
                 .binding = binding});
    expect(preserved.result.binding == binding,
           "the shared capture seam preserves the backend's target binding");
  }

  const auto missing_poll = layerc::capture::normalize_capture_poll(
      window, {.availability = layerc::core::CaptureAvailability::available});
  expect(missing_poll.result.availability ==
                 layerc::core::CaptureAvailability::unavailable &&
             !missing_poll.result.frame,
         "an available result without a frame should become unavailable");

  const layerc::core::CaptureAvailability unavailable_states[]{
      layerc::core::CaptureAvailability::inactive,
      layerc::core::CaptureAvailability::starting,
      layerc::core::CaptureAvailability::unavailable,
      layerc::core::CaptureAvailability::protected_or_black,
      layerc::core::CaptureAvailability::outside_output,
  };
  for (const auto availability : unavailable_states) {
    const auto unavailable_poll = layerc::capture::normalize_capture_poll(
        window, {.availability = availability,
                 .backend = layerc::core::CaptureBackendKind::none,
                 .diagnostic = "preserved",
                 .frame = valid_frame});
    expect(unavailable_poll.result.availability == availability &&
               !unavailable_poll.result.frame &&
               unavailable_poll.result.diagnostic == "preserved",
           "unavailable states should clear stale frames only");
  }

  layerc::capture::CaptureFrame black_frame;
  black_frame.width = 512;
  black_frame.height = 512;
  black_frame.pixels.resize(
      static_cast<std::size_t>(black_frame.width) * black_frame.height);
  expect(layerc::capture::frame_is_nearly_black(black_frame),
         "a genuinely black frame should remain protected");
  layerc::capture::CaptureHealthTracker health;
  auto observed_black = std::make_shared<layerc::capture::CaptureFrame>();
  observed_black->width = 1;
  observed_black->height = 1;
  observed_black->pixels.resize(1);
  auto health_result = health.observe(
      {.availability = layerc::core::CaptureAvailability::available,
       .frame = observed_black});
  (void)health.observe(
      {.availability = layerc::core::CaptureAvailability::available,
       .frame = observed_black});
  expect(health.consecutive_black_frames() == 1,
         "polling one buffered frame twice should count it once");
  for (std::uint32_t index = 1;
       index < layerc::capture::CaptureHealthTracker::protected_frame_threshold;
       ++index) {
    auto next_black =
        std::make_shared<layerc::capture::CaptureFrame>(*observed_black);
    health_result = health.observe(
        {.availability = layerc::core::CaptureAvailability::available,
         .frame = std::move(next_black)});
  }
  expect(health_result.availability ==
                 layerc::core::CaptureAvailability::protected_or_black &&
             health_result.diagnostic.find("persistent black") !=
                 std::string::npos,
         "one shared threshold should classify persistent black frames");
  health.reset();
  auto observed_white = std::make_shared<layerc::capture::CaptureFrame>();
  observed_white->width = 1;
  observed_white->height = 1;
  observed_white->pixels.push_back({255, 255, 255});
  health_result = health.observe(
      {.availability = layerc::core::CaptureAvailability::available,
       .frame = observed_white});
  expect(health_result.availability ==
                 layerc::core::CaptureAvailability::available &&
             health.consecutive_black_frames() == 0,
         "reset and a non-black frame should return capture health to live");
  const layerc::core::RgbPixel white{255, 255, 255};
  for (std::uint32_t x = 0; x < black_frame.width; ++x) {
    black_frame.pixels[x] = white;
    black_frame.pixels[(black_frame.height - 1U) * black_frame.width + x] =
        white;
  }
  for (std::uint32_t y = 0; y < black_frame.height; ++y) {
    black_frame.pixels[static_cast<std::size_t>(y) * black_frame.width] = white;
    black_frame.pixels[static_cast<std::size_t>(y) * black_frame.width +
                       black_frame.width - 1U] = white;
  }
  expect(!layerc::capture::frame_is_nearly_black(black_frame),
         "sparse bright window borders should not be missed by black-frame sampling");

#if defined(_WIN32)
  layerc::capture::WindowCaptureSession session(nullptr);
  const auto now = layerc::core::MonotonicClock::now();
  const auto polled = session.poll(now, false);
  expect(polled.window == layerc::runtime::WindowId{} &&
             polled.result.availability ==
                 layerc::core::CaptureAvailability::unavailable &&
             polled.result.backend == layerc::core::CaptureBackendKind::none &&
             polled.result.diagnostic == "capture is not started" &&
             polled.result.frame == nullptr,
         "a session that was never started reports a normalized, "
         "diagnosed unavailable poll");
#endif

  // F9 shared synchronous evaluator: one ROI/error-to-measurement policy
  // for the Windows worker and the Linux inline service.
  {
    using layerc::core::CaptureAvailability;
    using layerc::core::CaptureQuality;
    const auto sampled_at = layerc::core::MonotonicClock::now();
    layerc::core::CpuTemplateMatcher matcher;
    const layerc::core::PixelRule white_rule{
        .id = "white",
        .name = "White",
        .region = {0.0, 0.0, 1.0, 1.0},
        .predicate = layerc::core::AverageColorPredicate{
            .target_color = 0xFFFFFF, .tolerance = 16}};

    // Unavailable frames keep their availability and never match.
    const layerc::capture::CapturePollResult unavailable{
        .availability = CaptureAvailability::unavailable};
    const auto unavailable_measurement =
        layerc::capture::evaluate_pixel_measurement(
            white_rule, {unavailable, CaptureQuality::low, sampled_at});
    expect(unavailable_measurement.availability ==
                   CaptureAvailability::unavailable &&
               !unavailable_measurement.matched &&
               unavailable_measurement.sampled_at == sampled_at,
           "an unavailable frame must stay unavailable with caller time");

    // Rules outside the frame map to outside_output, not unavailable.
    auto narrow_frame = std::make_shared<layerc::capture::CaptureFrame>();
    narrow_frame->width = 2;
    narrow_frame->height = 2;
    narrow_frame->pixels.assign(4, layerc::core::RgbPixel{255, 255, 255});
    narrow_frame->available_region = {0.0, 0.0, 0.5, 0.5};
    const layerc::capture::CapturePollResult narrow{
        .availability = CaptureAvailability::available,
        .frame = narrow_frame};
    const layerc::core::PixelRule far_rule{
        .id = "far",
        .name = "Far",
        .region = {0.75, 0.75, 0.2, 0.2},
        .predicate = layerc::core::AverageColorPredicate{
            .target_color = 0xFFFFFF, .tolerance = 16}};
    expect(layerc::capture::evaluate_pixel_measurement(
               far_rule, {narrow, CaptureQuality::low, sampled_at})
                   .availability == CaptureAvailability::outside_output,
           "a rule outside the available region must report outside_output");

    // A matching pixel rule reports matched with full confidence.
    auto white_frame = std::make_shared<layerc::capture::CaptureFrame>();
    white_frame->width = 2;
    white_frame->height = 2;
    white_frame->pixels.assign(4, layerc::core::RgbPixel{255, 255, 255});
    const layerc::capture::CapturePollResult white_capture{
        .availability = CaptureAvailability::available, .frame = white_frame};
    const auto matched = layerc::capture::evaluate_pixel_measurement(
        white_rule, {white_capture, CaptureQuality::low, sampled_at});
    expect(matched.matched && matched.confidence == 1.0 &&
               matched.availability == CaptureAvailability::available &&
               matched.sampled_at == sampled_at,
           "a matching pixel rule must report matched with caller time");

    // Missing template references fail as unavailable, never as a match.
    const layerc::core::TemplateState template_state{
        .id = "sigil",
        .name = "Sigil",
        .search_region = {0.0, 0.0, 1.0, 1.0},
        .references = {{.asset_sha256 = std::string(64, 'a')}}};
    const std::span<const layerc::core::TemplateImage> no_references{};
    const auto reference_failure =
        layerc::capture::evaluate_template_measurement(
            template_state, no_references, false,
            {white_capture, CaptureQuality::low, sampled_at}, matcher);
    expect(reference_failure.availability ==
                   CaptureAvailability::unavailable &&
               !reference_failure.matched &&
               reference_failure.sampled_at == sampled_at,
           "missing template assets must report unavailable with caller time");
  }

}

#if defined(_WIN32)
bool wgc_prerequisite_unavailable(const std::string_view diagnostic) {
  return diagnostic.starts_with("Windows capture runtime libraries are unavailable") ||
         diagnostic.starts_with("Windows capture runtime entry points are unavailable") ||
         diagnostic.starts_with("WinRT initialization failed") ||
         diagnostic.starts_with("hardware D3D11 device creation failed") ||
         diagnostic.starts_with("D3D11 WinRT interop failed") ||
         diagnostic.starts_with("WGC capture item factory is unavailable");
}

// Require a refusal after the item factory is acquired, unless a prerequisite
// is unavailable. Releasing the factory after the last RoUninitialize can
// crash because that call can unload GraphicsCapture.dll.
void wgc_refusal_releases_before_runtime_teardown() {
  using layerc::test::expect;
  const HWND window =
      CreateWindowExW(0, L"STATIC", L"LayerC WGC refusal target", 0, 0, 0, 0, 0,
                      HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
  expect(window != nullptr, "the message-only target window must be created");
  if (window == nullptr)
    return;
  // Repeated sessions each initialize and uninitialize the WinRT runtime.
  for (int attempt = 0; attempt < 3; ++attempt) {
    layerc::capture::WindowCaptureSession session(
        window, {.allow_desktop_duplication = false});
    expect(!session.start(), "WGC must refuse a message-only window");
    const auto polled = session.poll(layerc::core::MonotonicClock::now(), true);
    const auto &diagnostic = polled.result.diagnostic;
    expect(polled.result.availability ==
                   layerc::core::CaptureAvailability::unavailable &&
               polled.result.frame == nullptr,
           "a refused WGC start reports an unavailable poll without a frame");
    if (attempt == 0) {
      std::cout << "WGC refusal: " << diagnostic << '\n';
      if (wgc_prerequisite_unavailable(diagnostic)) {
        std::cout << "[skip] WGC refusal after item-factory acquisition not reached: "
                  << diagnostic << '\n';
        DestroyWindow(window);
        return;
      }
    }
    constexpr std::string_view prefix = "WGC window item creation failed: ";
    expect(diagnostic.starts_with(prefix) && diagnostic.size() > prefix.size(),
           "WGC refuses a message-only window after acquiring the item factory");
  }
  DestroyWindow(window);
}

// Require refusal at the size check unless a prerequisite or item creation
// prevents reaching it. The size refusal has no HRESULT text to append.
void wgc_zero_size_target_has_complete_diagnostic() {
  using layerc::test::expect;
  const HWND window = CreateWindowExW(
      WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC",
      L"LayerC WGC zero-size target", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
      GetModuleHandleW(nullptr), nullptr);
  expect(window != nullptr, "the zero-size target window must be created");
  if (window == nullptr)
    return;
  ShowWindow(window, SW_SHOWNOACTIVATE);
  layerc::capture::WindowCaptureSession session(
      window, {.allow_desktop_duplication = false});
  const bool started = session.start();
  const auto polled = session.poll(layerc::core::MonotonicClock::now(), true);
  const auto &diagnostic = polled.result.diagnostic;
  std::cout << "WGC zero-size target: started=" << started << " diagnostic="
            << diagnostic << '\n';
  expect(!started, "WGC must refuse a zero-size window");
  expect(polled.result.availability == layerc::core::CaptureAvailability::unavailable &&
             polled.result.frame == nullptr,
         "a refused zero-size start reports an unavailable poll without a frame");
  if (wgc_prerequisite_unavailable(diagnostic) ||
      diagnostic.starts_with("WGC window item creation failed")) {
    std::cout << "[skip] WGC size check not reached for a zero-size target: "
              << diagnostic << '\n';
  } else {
    expect(diagnostic == "WGC target window has no capturable size",
           "WGC refuses a zero-size window at the size check");
  }
  expect(!diagnostic.ends_with(": ") && !diagnostic.ends_with(':') &&
             diagnostic.find(": ;") == std::string::npos,
         "a capture diagnostic never ends in an empty system-text suffix");
  session.stop();
  DestroyWindow(window);
}
#endif

#if defined(_WIN32)
namespace {

struct ScriptedCapture {
  bool healthy{};
  bool lose_access{};
  int starts{};
};

class ScriptedBackend final : public layerc::capture::CaptureBackend {
public:
  ScriptedBackend(ScriptedCapture &script,
                  const layerc::core::CaptureBackendKind kind)
      : script_(script), slot_(kind), kind_(kind) {}
  bool start() override {
    ++script_.starts;
    if (!script_.healthy)
      slot_.set_error("scripted failure");
    slot_.set_started(script_.healthy);
    return script_.healthy;
  }
  void stop() override { slot_.set_started(false); }
  layerc::capture::CapturePollResult
  poll(const layerc::core::TimePoint now, bool) override {
    if (script_.lose_access)
      return {.availability = layerc::core::CaptureAvailability::starting,
              .backend = kind_,
              .diagnostic = "scripted access loss",
              .frame = {},
              .recovery = layerc::capture::CaptureRecovery::restart_backend};
    auto frame = std::make_shared<layerc::capture::CaptureFrame>();
    frame->width = frame->height = 1;
    frame->captured_at = now;
    // Not black: the health check reports a long run of black frames.
    frame->pixels.push_back({.red = 255, .green = 255, .blue = 255});
    slot_.publish(std::move(frame));
    return slot_.current();
  }
  void set_excluded_screen_rects(std::span<const RECT>) override {}
  void set_quality(layerc::core::CaptureQuality) override {}
  layerc::core::CaptureBackendKind kind() const noexcept override { return kind_; }
  std::string gpu_description() const override { return {}; }
  std::string last_error() const override { return slot_.last_error(); }

private:
  ScriptedCapture &script_;
  layerc::capture::BackendFrameSlot slot_;
  layerc::core::CaptureBackendKind kind_;
};

} // namespace

void lost_capture_recovers_with_bounded_retries() {
  using namespace std::chrono_literals;
  using layerc::core::CaptureAvailability;
  using layerc::test::expect;
  ScriptedCapture script;
  const HWND window = GetDesktopWindow();
  layerc::capture::WindowCaptureSession session(
      window, {.allow_desktop_duplication = false},
      [&](const layerc::core::CaptureBackendKind kind, HWND) {
        return std::make_unique<ScriptedBackend>(script, kind);
      });
  auto now = layerc::core::TimePoint{} + 1h;
  const auto availability = [&] {
    return session.poll(now, true).result.availability;
  };
  // Samples like the worker does until the duration has passed.
  const auto sample_for = [&](const std::chrono::milliseconds duration) {
    for (const auto end = now + duration; now < end; now += 100ms)
      (void)session.poll(now, true);
  };

  expect(!session.start() && script.starts == 1, "the first start fails");
  sample_for(60s);
  expect(script.starts >= 6 && script.starts <= 9,
         "a failing capture is retried with a growing delay, not every sample");
  sample_for(120s);
  expect(script.starts <= 13, "the longest delay keeps retrying without a storm");

  script.healthy = true;
  sample_for(31s);
  expect(availability() == CaptureAvailability::available,
         "failed initialization recovers on the same window");

  script.healthy = false;
  script.lose_access = true;
  auto before = script.starts;
  expect(availability() == CaptureAvailability::unavailable &&
             script.starts == before + 1,
         "a failed restart leaves the capture unavailable");
  script.healthy = true;
  script.lose_access = false;
  sample_for(1s);
  expect(availability() == CaptureAvailability::available,
         "a failed restart recovers after the short first delay");

  script.healthy = false;
  script.lose_access = true;
  sample_for(20s);
  script.healthy = true;
  script.lose_access = false;
  before = script.starts;
  session.retry_now();
  expect(availability() == CaptureAvailability::available &&
             script.starts == before + 1,
         "a manual retry does not wait for the next automatic one");

  session.stop();
  before = script.starts;
  session.retry_now();
  sample_for(60s);
  expect(script.starts == before && availability() == CaptureAvailability::unavailable,
         "a stopped session is never restarted");
}
#endif

int main() {
  return layerc::test::run({
      {"capture_math_contracts", capture_math_contracts},
#if defined(_WIN32)
      {"lost_capture_recovers_with_bounded_retries",
       lost_capture_recovers_with_bounded_retries},
      {"wgc_refusal_releases_before_runtime_teardown",
       wgc_refusal_releases_before_runtime_teardown},
      {"wgc_zero_size_target_has_complete_diagnostic",
       wgc_zero_size_target_has_complete_diagnostic},
#endif
  });
}
