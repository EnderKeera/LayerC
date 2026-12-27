#include "kit/metrics.hpp"
#include "test_support.hpp"

#include <array>

namespace {
namespace kit = layerc::editor::kit;
using kit::Metric;
using layerc::test::expect;
} // namespace

void fltk_kit_metric_scaling() {
  constexpr std::array bodies{11, 12, 13, 14, 16};
  struct Row {
    Metric metric;
    std::array<int, std::tuple_size_v<decltype(bodies)>> expected;
  };
  constexpr std::array rows{
      Row{Metric::control_height, {26, 26, 28, 30, 35}},
      Row{Metric::combo_height, {23, 23, 25, 27, 31}},
      Row{Metric::row_pitch, {34, 34, 37, 40, 45}},
      Row{Metric::list_row, {27, 27, 29, 32, 36}},
      Row{Metric::outline, {1, 1, 1, 1, 1}},
      Row{Metric::focus_width, {2, 2, 2, 2, 3}},
      Row{Metric::accent_rail, {3, 3, 3, 4, 4}},
      Row{Metric::list_text_inset, {10, 10, 11, 12, 13}},
      Row{Metric::gap_dialog, {8, 8, 9, 9, 11}},
  };
  for (const auto &row : rows) {
    for (std::size_t i = 0; i < bodies.size(); ++i) {
      expect(kit::metric_at(row.metric, bodies[i]) == row.expected[i],
             "kit uses the body floor, token scaling and half-away-from-zero rounding");
    }
  }
  expect(kit::scaled_at(480, 11) == 480 && kit::scaled_at(480, 14) == 560 &&
             kit::scaled_at(110, 14) == 128,
         "dialog dimensions share the kit body and its floor");
  expect(kit::scaled_at(6, 13) == 7 && kit::scaled_at(-6, 13) == -7 &&
             kit::scaled(110) == kit::scaled_at(110, kit::body()),
         "dialog dimensions round half away from zero and use the current body");
}

void fltk_kit_metrics_change_notifications() {
  const int old_body = kit::body();
  const int first = old_body == 14 ? 12 : 14;
  const int second = first == 14 ? 12 : 14;
  int first_calls = 0, second_calls = 0;
  const auto a = kit::subscribe_metrics_changed([&] {
    ++first_calls;
    expect(kit::metric(Metric::control_height) ==
               kit::metric_at(Metric::control_height, kit::body()),
           "subscribers see the updated body and metric");
  });
  const auto b = kit::subscribe_metrics_changed([&] { ++second_calls; });
  kit::set_body(old_body);
  expect(first_calls == 0 && second_calls == 0, "an equal initial body does not notify");
  kit::set_body(first);
  kit::set_body(first);
  expect(kit::body() == first && first_calls == 1 && second_calls == 1,
         "both subscribers receive exactly one notification for one change");
  kit::unsubscribe_metrics_changed(a);
  kit::set_body(second);
  expect(kit::body() == second && first_calls == 1 && second_calls == 2,
         "an unsubscribed callback is not notified on the next change");
  kit::unsubscribe_metrics_changed(b);
  kit::set_body(old_body);
  expect(second_calls == 2, "the last unsubscribed callback is no longer notified");
}
