#include "fltk_kit_geometry_fixture.hpp"

namespace {
void item_preview_motion(const core::GameProfile &profile) {
  // Motion: a fake clock and scheduler stepped by hand, no sleeping.
  struct FakeWake {
    bool pending{};
    double delay{};
    Fl_Timeout_Handler handler{};
    void *data{};
  };
  static FakeWake wake;
  static core::TimePoint fake_now{};
  fake_now = core::MonotonicClock::now();
  const editor::SteadyTimeout::Now now_fn = [] { return fake_now; };
  const editor::SteadyTimeout::Scheduler scheduler{
      [](double delay, Fl_Timeout_Handler handler, void *data) {
        wake = FakeWake{true, delay, handler, data};
        return true;
      },
      [](Fl_Timeout_Handler handler, void *data) {
        if (wake.handler == handler && wake.data == data) wake.pending = false;
      }};
  const auto flush_wake = [&] {
    if (!wake.pending) return;
    auto *const handler = wake.handler;
    void *const data = wake.data;
    wake.pending = false;
    handler(data);
  };
  const auto ops_key = [](const editor::OverlayPreviewPaint &paint) {
    std::string key;
    for (const auto &op : paint.ops) {
      key += std::to_string(static_cast<int>(op.kind));
      key += '/' + std::to_string(op.rgb);
      key += '/' + op.text;
      key += '/' + std::to_string(op.x) + ',' + std::to_string(op.y) + ',' +
             std::to_string(op.width) + ',' + std::to_string(op.height) + ';';
    }
    return key;
  };
  const auto make_dialog = [&] {
    auto *dialog = new editor::PanelItemDialog(
        profile, std::nullopt, std::nullopt, [](const auto &) { return std::nullopt; }, nullptr, {},
        core::Panel{}, editor::PanelItemDialog::Announce{}, now_fn, scheduler);
    dialog->show();
    Fl::check();
    return dialog;
  };
  const auto find_preview = [](editor::PanelItemDialog &dialog) {
    editor::ItemPreview *found = nullptr;
    const std::function<void(Fl_Group &)> walk = [&](Fl_Group &group) {
      for (int i = 0; i < group.children() && !found; ++i) {
        auto *child = group.child(i);
        if (auto *candidate = dynamic_cast<editor::ItemPreview *>(child))
          found = candidate;
        else if (auto *nested = child->as_group())
          walk(*nested);
      }
    };
    walk(dialog);
    return found;
  };
  editor::set_preview_motion_override_for_testing(true);
  const auto duration = profile.cooldowns.front().duration;
  {
    std::unique_ptr<editor::PanelItemDialog> dialog(make_dialog());
    auto *preview = find_preview(*dialog);
    auto *kind = control<Fl_Choice>(*dialog, "Item type");
    auto *show = control<Fl_Choice>(*dialog, "Show");
    expect(kind && show && preview, "motion fixture controls exist");
    if (kind && show && preview) {
      kind->value(0);
      kind->do_callback();
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      expect(wake.pending, "motion on: a Cooling cooldown arms a timeout");
      const std::string first_ops = ops_key(preview->paint());
      const std::string before_desc = editor::accessibility::accessible_description(*preview);
      const int kind_y = kind->y();
      fake_now += duration / 4;
      flush_wake();
      expect(wake.pending, "motion on: the tick re-arms the cooldown");
      expect(ops_key(preview->paint()) != first_ops,
             "motion on: stepping by duration/4 changes the frame");
      expect(editor::accessibility::accessible_description(*preview) == before_desc,
             "motion on: a tick leaves description and lines unchanged");
      expect(kind->y() == kind_y, "motion on: a tick leaves the left column in place");
      fake_now += duration;
      flush_wake();
      expect(wake.pending, "motion on: the cooldown loops and re-arms");
      expect(ops_key(preview->paint()) == first_ops,
             "motion on: after the full duration the frame loops");
      expect(editor::accessibility::accessible_description(*preview) == before_desc,
             "motion on: the looped frame keeps the description");
      show->value(0);
      show->do_callback();
      Fl::check();
      expect(!wake.pending, "motion: Ready leaves nothing pending");
      show->value(1);
      show->do_callback();
      Fl::check();
      expect(wake.pending, "motion on: Cooling again arms a timeout");
      kind->value(4);
      kind->do_callback();
      Fl::check();
      expect(!wake.pending, "motion: a kind change to still Lit leaves nothing pending");
      kind->value(0);
      kind->do_callback();
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      dialog->hide();
      expect(!wake.pending, "motion: hiding leaves nothing pending");
    }
  }
  expect(!wake.pending, "motion: destruction leaves nothing pending");
  {
    std::unique_ptr<editor::PanelItemDialog> dialog(make_dialog());
    auto *kind = control<Fl_Choice>(*dialog, "Item type");
    auto *show = control<Fl_Choice>(*dialog, "Show");
    if (kind && show) {
      kind->value(0);
      kind->do_callback();
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      expect(wake.pending, "motion: destruction fixture arms");
    }
  }
  expect(!wake.pending, "motion: destroying a moving dialog cancels its timeout");
  editor::set_preview_motion_override_for_testing(false);
  {
    std::unique_ptr<editor::PanelItemDialog> dialog(make_dialog());
    auto *kind = control<Fl_Choice>(*dialog, "Item type");
    auto *show = control<Fl_Choice>(*dialog, "Show");
    if (kind && show) {
      kind->value(0);
      kind->do_callback();
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      expect(!wake.pending, "motion off: Cooling arms nothing");
    }
  }
  {
    // Without test seams the dialog arms the real steady wake: a
    // moving dialog built with the defaults ticks, hides and closes.
    editor::set_preview_motion_override_for_testing(true);
    editor::PanelItemDialog dialog(profile, std::nullopt, std::nullopt,
                                   [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    auto *show = control<Fl_Choice>(dialog, "Show");
    expect(kind && show, "motion: a default-scheduler dialog has its controls");
    if (kind && show) {
      kind->value(0);
      kind->do_callback();
      show->value(1);
      show->do_callback();
      Fl::check();
    }
    dialog.hide();
    Fl::check();
  }
  editor::set_preview_motion_override_for_testing(std::nullopt);
  {
    core::OverlayItem draft;
    draft.content = core::CooldownItem{profile.cooldowns.front().id};
    const auto still = editor::stage_item_preview(profile, std::nullopt, core::Panel{}, draft,
                                                  false, 1, fake_now, fake_now, false);
    const auto moving =
        editor::stage_item_preview(profile, std::nullopt, core::Panel{}, draft, false, 1,
                                   fake_now - duration / 2, fake_now, true);
    expect(ops_key(still.paint) == ops_key(moving.paint),
           "motion: the still staging is the moving frame at half");
  }
  {
    core::AutomationProfile automation;
    core::AutomationVariable variable;
    variable.id = "fixture.variable.indicator";
    variable.type = core::AutomationValueType::boolean;
    variable.default_value = core::AutomationValue(true);
    automation.variables.push_back(variable);
    core::OverlayItem draft;
    core::IndicatorItem indicator;
    indicator.variable = "fixture.variable.indicator";
    indicator.flash_hz = 4.0;
    draft.content = indicator;
    const auto at = [&](const long long offset_ms) {
      return editor::stage_item_preview(profile, automation, core::Panel{}, draft, false, 1,
                                        fake_now, fake_now + std::chrono::milliseconds{offset_ms},
                                        true);
    };
    const auto on0 = at(0);
    const auto off = at(200);
    const auto on1 = at(334 + 66);
    expect(on0.next_wakeup.has_value(), "flash: the lit indicator schedules its next phase");
    expect(ops_key(on0.paint) != ops_key(off.paint),
           "flash: at 4 Hz the phase is off by 200 ms (3 Hz cap)");
    expect(ops_key(on0.paint) == ops_key(on1.paint),
           "flash: at 4 Hz the phase is on again at the 334 ms period");
  }
}

void item_preview_clipping() {
  fl_font(FL_HELVETICA_BOLD, 14);
  const std::string wide = "Gallery cooldown ready now";
  const int narrow = 60;
  const auto clipped =
      editor::preview_text_plan(editor::OverlayPreviewTextBound::clip, wide, narrow);
  expect(clipped.text == wide && clipped.clipped,
         "clip mode keeps the full text and clips it to the box");
  const auto ellipsized =
      editor::preview_text_plan(editor::OverlayPreviewTextBound::ellipsis, wide, narrow);
  expect(ellipsized.text.ends_with("...") && !ellipsized.clipped &&
             fl_width(ellipsized.text.c_str()) <= narrow && fl_width(wide.c_str()) > narrow,
         "ellipsis mode ends with ... and fits the box");
  const auto literal =
      editor::preview_text_plan(editor::OverlayPreviewTextBound::ellipsis, "A @B & C", 200);
  expect(literal.text == "A @B & C", "text that fits is drawn unchanged, & and @ literal");
  const auto fits_clip =
      editor::preview_text_plan(editor::OverlayPreviewTextBound::clip, "Dash", 200);
  expect(fits_clip.text == "Dash", "fitting clip text is unchanged");
}
} // namespace

void fltk_kit_preview_motion() {
  layerc::test::EditorTestEnvironment fixture("layerc-kit-preview_motion",
                                              layerc::test::EditorTestScope::widget);
  const auto profile = write_fixture();
  editor::install_editor_style();
  item_preview_motion(profile);
  item_preview_clipping();
}
