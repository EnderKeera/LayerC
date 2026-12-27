#include "fltk_kit_geometry_fixture.hpp"
#include "appearance_floor.hpp"
#include "editor_color.hpp"
#include "panel_items.hpp"
#include "profile_document.hpp"

#include <limits>

namespace {
void item_preview_contrast(const core::GameProfile &profile) {
  core::GameProfile readme_profile = profile;
  if (!readme_profile.panels.empty() && !readme_profile.cooldowns.empty()) {
    auto &readme_panel = readme_profile.panels.front();
    readme_panel.style = core::PanelStyle::bar;
    readme_panel.bar.text_color = 0xF1F5F7U;
    readme_panel.bar.fill_color = 0x50BAC8U;
    readme_profile.cooldowns.front().name = "A";
  }
  core::GameProfile passing_profile = profile;
  if (!passing_profile.panels.empty() &&
      !passing_profile.cooldowns.empty()) {
    auto &passing_panel = passing_profile.panels.front();
    passing_panel.style = core::PanelStyle::bar;
    passing_panel.bar.text_color = 0x141414U;
    passing_panel.bar.background_color = 0xFFFFFFU;
    passing_panel.bar.border_color = 0x141414U;
    passing_panel.bar.fill_color = 0x6E8FB8U;
    passing_profile.cooldowns.front().name = "A";
  }
  const auto preview_description =
      [](editor::PanelItemDialog &dialog) {
        editor::ItemPreview *found = nullptr;
        const std::function<void(Fl_Group &)> visit =
            [&](Fl_Group &group) {
              for (int i = 0; i < group.children() && !found; ++i) {
                auto *child = group.child(i);
                if (auto *candidate =
                        dynamic_cast<editor::ItemPreview *>(child))
                  found = candidate;
                else if (auto *nested = child->as_group())
                  visit(*nested);
              }
            };
        if (auto *group = dialog.as_group()) visit(*group);
        return found ? editor::accessibility::accessible_description(*found)
                     : std::string{};
      };
  const auto contains = [](const std::string &text, const char *word) {
    return text.find(word) != std::string::npos;
  };
  const auto described = [&](const core::GameProfile &dialog_profile) {
    editor::PanelItemDialog dialog(
        dialog_profile, std::nullopt, std::nullopt,
        [](const auto &) { return std::nullopt; }, nullptr, "",
        dialog_profile.panels.front());
    dialog.show();
    Fl::check();
    const auto text = preview_description(dialog);
    dialog.hide();
    return text;
  };
  const auto failing = described(readme_profile);
  expect(contains(failing, "Light text #F1F5F7 on the fill #50BAC8") &&
             contains(failing, "try #141414"),
         "readability lines warn text against the fill with the "
         "#141414 suggestion");
  {
    auto pair_profile = profile;
    auto &pair_panel = pair_profile.panels.front();
    pair_panel.style = core::PanelStyle::bar;
    pair_panel.bar.text_color = 0xE4E8ECU;
    pair_panel.bar.fill_color = 0x50BAC8U;
    pair_profile.cooldowns.front().name = "A";
    const auto pair = described(pair_profile);
    expect(contains(pair, "is only 1.8:1") && !contains(pair, "1.9:1"),
           "warning ratios floor to one decimal: 1.8:1, never rounded 1.9:1");
    expect(editor::contrast_ratio_label(
               editor::rgb_contrast_ratio(0xE4E8ECU, 0x50BAC8U)) == "1.8:1",
           "the shared floor label reports 1.8:1 for the regression pair");
  }
  const auto passing = described(passing_profile);
  expect(!contains(passing, "is only") &&
             !contains(passing, "is cut to fit"),
         "a passing profile has no readability lines");
  {
    std::optional<editor::PanelItemDraft> saved;
    editor::PanelItemDialog dialog(
        readme_profile, std::nullopt, std::nullopt,
        [&](const auto &draft) {
          saved = draft;
          return std::nullopt;
        });
    dialog.show();
    Fl::check();
    auto *kind_field = control<Fl_Choice>(dialog, "Item type");
    auto *custom = control<Fl_Check_Button>(dialog, "Custom label");
    auto *label = control<Fl_Input>(dialog, "Item label");
    auto *primary = control<Fl_Button>(dialog, "&Add item");
    const int kind_y_before = kind_field ? kind_field->y() : -1;
    if (custom && label) {
      custom->value(1);
      custom->do_callback();
      label->value("A very long custom label that cannot fit the card");
      label->do_callback();
    }
    Fl::check();
    const auto long_text = preview_description(dialog);
    expect(contains(long_text,
                    "A very long custom label that cannot fit the card") &&
               contains(long_text, "is cut to fit the"),
           "a long label gives the cut readability line in the "
           "description");
    expect(kind_field && kind_field->y() == kind_y_before && primary &&
               primary->active() &&
               primary->y() + primary->h() <= dialog.h(),
           "with readability lines the footer stays visible and the "
           "left column does not move");
    if (primary) primary->do_callback();
    Fl::check();
    expect(saved.has_value() &&
               saved->item.label ==
                   "A very long custom label that cannot fit the card",
           "readability lines never block saving and the draft is "
           "unchanged");
    dialog.hide();
  }
}

struct ItemPreviewStateFixture {
  explicit ItemPreviewStateFixture(const core::GameProfile &input)
      : profile(input), active_profile(input) {
    core::AutomationVariable count_variable;
    count_variable.id = "count";
    count_variable.type = core::AutomationValueType::integer;
    count_variable.default_value = core::AutomationValue(std::int64_t{0});
    flag_variable.id = "flag";
    flag_variable.type = core::AutomationValueType::boolean;
    flag_variable.default_value = core::AutomationValue(false);
    show_automation.variables = {count_variable, flag_variable};
    core::AutomationAction create_timer;
    create_timer.kind = core::AutomationActionKind::create_timer;
    create_timer.target = "tick";
    core::AutomationRule timer_rule;
    timer_rule.actions = {create_timer};
    core::AutomationDefinition timer_definition;
    timer_definition.id = "timer-rule";
    timer_definition.rules = {timer_rule};
    show_automation.automations = {timer_definition};
    if (!active_profile.cooldowns.empty())
      active_profile.cooldowns.front().active_duration =
          core::Milliseconds{4000};
  }

  static editor::ItemPreview *find_preview(Fl_Widget &root) {
    editor::ItemPreview *found = nullptr;
    const std::function<void(Fl_Group &)> visit = [&](Fl_Group &group) {
      for (int i = 0; i < group.children() && !found; ++i) {
        auto *child = group.child(i);
        if (auto *candidate = dynamic_cast<editor::ItemPreview *>(child))
          found = candidate;
        else if (auto *nested = child->as_group())
          visit(*nested);
      }
    };
    if (auto *group = root.as_group()) visit(*group);
    return found;
  }

  static std::string description(editor::PanelItemDialog &dialog) {
    auto *preview = find_preview(dialog);
    return preview
               ? editor::accessibility::accessible_description(*preview)
               : std::string{};
  }

  static bool contains(const std::string &text, const char *word) {
    return text.find(word) != std::string::npos;
  }

  std::optional<editor::PanelItemDraft> save_with(
      const core::GameProfile &dialog_profile, int kind_value, int show_value,
      bool bright) {
    std::optional<editor::PanelItemDraft> saved;
    editor::PanelItemDialog dialog(
        dialog_profile, show_automation, std::nullopt,
        [&](const auto &draft) {
          saved = draft;
          return std::nullopt;
        });
    dialog.show();
    Fl::check();
    if (auto *kind = control<Fl_Choice>(dialog, "Item type")) {
      kind->value(kind_value);
      kind->do_callback();
    }
    if (auto *show = control<Fl_Choice>(dialog, "Show")) {
      show->value(show_value);
      show->do_callback();
    }
    if (bright) {
      if (auto *backdrop = control<Fl_Choice>(dialog, "Backdrop")) {
        backdrop->value(1);
        backdrop->do_callback();
      }
    }
    Fl::check();
    if (auto *primary = control<Fl_Button>(dialog, "&Add item"))
      primary->do_callback();
    Fl::check();
    dialog.hide();
    return saved;
  }

  void cooldown_automation();
  void indicator_opaque();
  void counter_active();

  const core::GameProfile &profile;
  core::AutomationProfile show_automation;
  core::AutomationVariable flag_variable;
  core::GameProfile active_profile;
};

void item_preview_state(const core::GameProfile &profile) {
  ItemPreviewStateFixture fixture{profile};
  fixture.cooldown_automation();
  fixture.indicator_opaque();
  fixture.counter_active();
}

void ItemPreviewStateFixture::cooldown_automation() {
  {
    editor::PanelItemDialog dialog(
        profile, show_automation, std::nullopt,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    auto *show = control<Fl_Choice>(dialog, "Show");
    auto *backdrop = control<Fl_Choice>(dialog, "Backdrop");
    expect(kind && show && backdrop,
           "the item dialog has Show and Backdrop choices under the well");
    if (kind && show && backdrop) {
      kind->value(0);
      kind->do_callback();
      Fl::check();
      std::string words[3];
      for (int state = 0; state < 3; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        words[state] = description(dialog);
      }
      expect(contains(words[0], "Ready") &&
                 contains(words[1], "Cooling") &&
                 contains(words[2], "Unavailable"),
             "cooldown Show states describe Ready, Cooling and Unavailable");
      show->value(2);
      show->do_callback();
      kind->value(3);
      kind->do_callback();
      Fl::check();
      expect(show->value() == 0,
             "changing the item kind resets Show to its first state");
      kind->value(0);
      kind->do_callback();
      const int kind_y = kind->y();
      backdrop->value(1);
      backdrop->do_callback();
      Fl::check();
      auto *preview = find_preview(dialog);
      expect(preview &&
                 preview->backdrop() ==
                     editor::PreviewBackdropKind::bright &&
                 kind->y() == kind_y,
             "the Backdrop choice reaches the well paint without moving "
             "fields");
    }
    dialog.hide();
  }
  {
    const auto baseline = save_with(profile, 0, 0, false);
    const auto staged = save_with(profile, 0, 1, true);
    const auto cooldown_id =
        [](const std::optional<editor::PanelItemDraft> &saved) {
          if (!saved) return std::string{};
          if (const auto *item =
                  std::get_if<core::CooldownItem>(&saved->item.content))
            return item->cooldown_id;
          return std::string{};
        };
    expect(baseline && staged &&
               cooldown_id(baseline) == cooldown_id(staged) &&
               baseline->item.label == staged->item.label,
           "Show and Backdrop do not change the saved item");
  }
  {
    editor::PanelItemDialog dialog(
        profile, show_automation, std::nullopt,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    auto *show = control<Fl_Choice>(dialog, "Show");
    std::string automation_words[3];
    std::string counter_words[4];
    std::string counter_plain[4];
    std::string indicator_off_word;
    std::string indicator_words[4];
    if (kind && show) {
      kind->value(1);
      kind->do_callback();
      Fl::check();
      for (int state = 0; state < 3; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        automation_words[state] = description(dialog);
      }
      kind->value(3);
      kind->do_callback();
      Fl::check();
      if (auto *maximum =
              control<Fl_Input>(dialog, "Counter maximum (optional)")) {
        maximum->value("8");
        maximum->do_callback();
      }
      Fl::check();
      for (int state = 0; state < 4; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        counter_words[state] = description(dialog);
      }
      if (auto *maximum =
              control<Fl_Input>(dialog, "Counter maximum (optional)")) {
        maximum->value("");
        maximum->do_callback();
      }
      Fl::check();
      for (int state = 0; state < 4; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        counter_plain[state] = description(dialog);
      }
      kind->value(4);
      kind->do_callback();
      Fl::check();
      if (auto *flash = control<Fl_Input>(dialog, "Flash Hz (0 = off)")) {
        flash->value("2");
        flash->do_callback();
      }
      Fl::check();
      for (int state = 0; state < 4; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        indicator_words[state] = description(dialog);
      }
      if (auto *flash = control<Fl_Input>(dialog, "Flash Hz (0 = off)")) {
        flash->value("0");
        flash->do_callback();
      }
      Fl::check();
      show->value(1);
      show->do_callback();
      Fl::check();
      indicator_off_word = description(dialog);
    }
    expect(contains(automation_words[0], "Running") &&
               contains(automation_words[1], "Stopped") &&
               contains(automation_words[2], "Unavailable"),
           "automation timer Show states describe Running, Stopped and "
           "Unavailable");
    expect(contains(counter_words[0], "0/8") &&
               contains(counter_words[1], "4/8") &&
               contains(counter_words[2], "8/8") &&
               contains(counter_words[3], "Unavailable"),
           "counter Show states describe 0, Half, Maximum and Unavailable");
    expect(contains(indicator_words[0], "Lit") &&
               !contains(indicator_words[0], "flashing") &&
               contains(indicator_words[1], "Lit flashing") &&
               contains(indicator_words[2], "Off") &&
               contains(indicator_words[3], "Unavailable"),
           "indicator Show states describe Lit, Lit flashing, Off and "
           "Unavailable");
    expect(counter_plain[0] != counter_plain[1] &&
               counter_plain[1] != counter_plain[2] &&
               counter_plain[0] != counter_plain[2] &&
               contains(counter_plain[3], "Unavailable"),
           "counter Show values stay distinct without a maximum");
    expect(contains(indicator_off_word, "Lit (Flash Hz is off)") &&
               !contains(indicator_off_word, "flashing"),
           "indicator Show Lit flashing with the flash off says the "
           "rate is off");
    dialog.hide();
  }
}

void ItemPreviewStateFixture::indicator_opaque() {
  {
    double saved_flash{-1.0};
    editor::PanelItemDialog dialog(
        profile, show_automation, std::nullopt,
        [&](const editor::PanelItemDraft &accepted) {
          if (const auto *item = std::get_if<core::IndicatorItem>(
                  &accepted.item.content))
            saved_flash = item->flash_hz;
          return std::nullopt;
        });
    dialog.show();
    Fl::check();
    if (auto *kind = control<Fl_Choice>(dialog, "Item type")) {
      kind->value(4);
      kind->do_callback();
    }
    if (auto *source = control<Fl_Choice>(dialog, "Source");
        source && source->value() < 0)
      source->value(0);
    if (auto *flash = control<Fl_Input>(dialog, "Flash Hz (0 = off)"))
      flash->value("2");
    Fl::check();
    if (auto *primary = control<Fl_Button>(dialog, "&Add item"))
      primary->do_callback();
    expect(saved_flash == 2.0,
           "saving from the preview keeps the indicator flash_hz");
    dialog.hide();
  }
  {
    // R1 regression: an opaque sibling carrying raw id/color sits next
    // to a normal cooldown. Its typed id is empty like a new draft's,
    // so staging must address the draft slot, never match by id.
    core::OverlayItem opaque;
    opaque.content = core::OpaqueOverlayItem{core::json::Value(
        core::json::Value::Object{
            {"kind", core::json::Value(std::string("future"))},
            {"id", core::json::Value(std::string("vendor-id"))},
            {"color", core::json::Value(std::string("#112233"))}})};
    const auto opaque_before = opaque;
    const auto make_opaque_profile = [&] {
      auto with_opaque = profile;
      with_opaque.panels.front().items =
          std::vector<core::OverlayItem>{
              core::OverlayItem{.id = "ability-row",
                                .content = core::CooldownItem{
                                    with_opaque.cooldowns.front().id}},
              opaque};
      return with_opaque;
    };
    {
      std::optional<editor::PanelItemDraft> saved;
      editor::PanelItemDialog dialog(
          make_opaque_profile(), show_automation, std::nullopt,
          [&](const editor::PanelItemDraft &accepted) {
            saved = accepted;
            return std::nullopt;
          });
      dialog.show();
      Fl::check();
      auto *kind = control<Fl_Choice>(dialog, "Item type");
      auto *show = control<Fl_Choice>(dialog, "Show");
      std::string opaque_words[4];
      if (kind && show) {
        kind->value(4);
        kind->do_callback();
        if (auto *source = control<Fl_Choice>(dialog, "Source");
            source && source->value() < 0)
          source->value(0);
        if (auto *flash = control<Fl_Input>(dialog, "Flash Hz (0 = off)")) {
          flash->value("2");
          flash->do_callback();
        }
        Fl::check();
        for (int state = 0; state < 4; ++state) {
          show->value(state);
          show->do_callback();
          Fl::check();
          opaque_words[state] = description(dialog);
        }
      }
      expect(contains(opaque_words[0], "Lit") &&
                 !contains(opaque_words[0], "flashing") &&
                 contains(opaque_words[1], "Lit flashing") &&
                 contains(opaque_words[2], "Off") &&
                 contains(opaque_words[3], "Unavailable"),
             "R1: indicator beside an opaque sibling previews steady Lit, "
             "flashing, Off and Unavailable without throwing");
      dialog.hide();
      Fl::check();
      expect(!saved.has_value(),
             "R1: cancelling the indicator beside an opaque sibling "
             "saves nothing");
    }
    {
      const auto original = make_opaque_profile();
      editor::ProfileDocument document;
      document.start_draft(original, editor::DraftOrigin::fresh);
      core::AutomationProfile graph;
      graph.profile_id = original.id;
      graph.variables = {flag_variable};
      const auto setup = document.edit_automation([&](auto &automation) {
        automation = graph;
        return std::nullopt;
      }, editor::DocumentChangeKind::immediate);
      expect(setup.accepted(), "R1: attach the indicator source");
      editor::PanelItemDialog dialog(
          document.profile(), document.automation(), std::nullopt,
          [&](const editor::PanelItemDraft &accepted) -> std::optional<std::string> {
            const auto result = document.edit_profile_and_automation(
                [&](auto &base, auto &automation) -> std::optional<std::string> {
                  if (const auto error = editor::add_panel_item(base, automation, 0, accepted.item))
                    return error->message;
                  return std::nullopt;
                }, editor::DocumentChangeKind::immediate);
            if (!result.accepted()) return result.message;
            return std::nullopt;
          });
      dialog.show();
      Fl::check();
      if (auto *kind = control<Fl_Choice>(dialog, "Item type")) {
        kind->value(4);
        kind->do_callback();
      }
      if (auto *source = control<Fl_Choice>(dialog, "Source");
          source && source->value() < 0)
        source->value(0);
      if (auto *flash = control<Fl_Input>(dialog, "Flash Hz (0 = off)"))
        flash->value("2");
      if (auto *show = control<Fl_Choice>(dialog, "Show")) {
        show->value(1);
        show->do_callback();
      }
      Fl::check();
      if (auto *primary = control<Fl_Button>(dialog, "&Add item"))
        primary->do_callback();
      Fl::check();
      const auto &items = document.profile().panels.front().items;
      const auto *saved = items && items->size() == 3
          ? std::get_if<core::IndicatorItem>(&items->back().content) : nullptr;
      expect(saved && saved->flash_hz == 2.0 && items->at(1) == opaque_before,
             "R1: saving beside an opaque sibling preserves the indicator flash_hz and raw sibling");
      expect(document.undo() && document.profile() == original && document.automation() == graph,
             "R1: one Undo restores the complete panel and retains the indicator source");
      dialog.hide();
    }
    {
      const auto opaque_profile = make_opaque_profile();
      const auto now = core::MonotonicClock::now();
      core::OverlayItem draft;
      draft.content = core::IndicatorItem{"flag", 2.0};
      const auto flashing = editor::stage_item_preview(
          opaque_profile, show_automation, opaque_profile.panels.front(),
          draft, false, 1, now, now, false);
      expect(flashing.state_word == "Lit flashing" &&
                 flashing.panel.items &&
                 flashing.panel.items->size() == 3 &&
                 flashing.panel.items->at(1) == opaque_before,
             "R1: direct staging flashes only the draft and preserves "
             "the raw opaque sibling verbatim");
      const auto steady = editor::stage_item_preview(
          opaque_profile, show_automation, opaque_profile.panels.front(),
          draft, false, 0, now, now, false);
      const auto *steady_draft =
          steady.panel.items
              ? std::get_if<core::IndicatorItem>(
                    &steady.panel.items->back().content)
              : nullptr;
      expect(steady.state_word == "Lit" && steady_draft &&
                 steady_draft->flash_hz == 0.0,
             "R1: steady Lit clears flash only on the staged draft "
             "slot beside an opaque sibling");
    }
  }
}

void ItemPreviewStateFixture::counter_active() {
  {
    // R3 regression (dialog): fractional and huge maxima keep their
    // double values; invalid transient maxima preview as Unavailable
    // and are refused on save.
    std::optional<editor::PanelItemDraft> saved;
    editor::PanelItemDialog dialog(
        profile, show_automation, std::nullopt,
        [&](const editor::PanelItemDraft &accepted) {
          saved = accepted;
          return std::nullopt;
        });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    auto *show = control<Fl_Choice>(dialog, "Show");
    auto *display = control<Fl_Choice>(dialog, "Counter display");
    auto *maximum = control<Fl_Input>(dialog, "Counter maximum (optional)");
    expect(kind && show && display && maximum,
           "R3: the counter dialog exposes display and maximum controls");
    if (kind && show && display && maximum) {
      const auto show_word = [&] {
        show->do_callback();
        Fl::check();
        return description(dialog);
      };
      kind->value(3);
      kind->do_callback();
      if (auto *source = control<Fl_Choice>(dialog, "Source");
          source && source->value() < 0)
        source->value(0);
      display->value(0);
      display->do_callback();
      maximum->value("2.5");
      maximum->do_callback();
      Fl::check();
      std::string fractional[4];
      for (int state = 0; state < 4; ++state) {
        show->value(state);
        fractional[state] = show_word();
      }
      expect(contains(fractional[0], "0/2.5") &&
                 contains(fractional[1], "1.25/2.5") &&
                 contains(fractional[2], "2.5/2.5") &&
                 contains(fractional[3], "Unavailable"),
             "R3: Number counter keeps fractional half/max (1.25/2.5), "
             "never narrowed to integers");
      maximum->value("1e30");
      maximum->do_callback();
      show->value(2);
      const auto huge = show_word();
      std::string huge_token;
      for (std::size_t begin = 0; begin < huge.size();) {
        const auto end = huge.find(' ', begin);
        const auto token = huge.substr(
            begin, end == std::string::npos ? std::string::npos
                                            : end - begin);
        if (token.find('/') != std::string::npos) huge_token = token;
        if (end == std::string::npos) break;
        begin = end + 1;
      }
      const auto slash = huge_token.find('/');
      expect(slash != std::string::npos && slash > 3 &&
                 huge_token.substr(0, slash) ==
                     huge_token.substr(slash + 1),
             "R3: a 1e30 maximum renders full-width on both sides of "
             "the slash");
      display->value(1);
      display->do_callback();
      maximum->value("5");
      maximum->do_callback();
      show->value(1);
      const auto odd_pips = show_word();
      expect(contains(odd_pips, "2/5"),
             "R3: an odd 5-pip maximum previews its half as 2/5");
      maximum->value("2.5");
      maximum->do_callback();
      show->value(0);
      const auto fractional_pips = show_word();
      expect(contains(fractional_pips, "Unavailable") &&
                 !contains(fractional_pips, "/"),
             "R3: a fractional pips maximum previews as Unavailable");
      maximum->value("9");
      maximum->do_callback();
      show->value(0);
      expect(contains(show_word(), "Unavailable"),
             "R3: a pips maximum above 8 previews as Unavailable");
      display->value(0);
      display->do_callback();
      maximum->value("-2.5");
      maximum->do_callback();
      show->value(0);
      expect(contains(show_word(), "Unavailable"),
             "R3: a negative maximum previews as Unavailable");
      maximum->value("0");
      maximum->do_callback();
      show->value(0);
      expect(contains(show_word(), "Unavailable"),
             "R3: a zero maximum previews as Unavailable");
      maximum->value("abc");
      maximum->do_callback();
      Fl::check();
      if (auto *primary = control<Fl_Button>(dialog, "&Add item"))
        primary->do_callback();
      Fl::check();
      expect(!saved.has_value(),
             "R3: a non-numeric counter maximum is refused on save");
    }
    dialog.hide();
  }
  {
    // R3 regression (direct staging): preview values stay double,
    // invalid maxima are unavailable, pips halve integrally.
    const auto now = core::MonotonicClock::now();
    const auto stage_counter =
        [&](const core::CounterItem &counter, int show) {
          core::OverlayItem draft;
          draft.content = counter;
          return editor::stage_item_preview(profile, show_automation,
                                            core::Panel{}, draft, false,
                                            show, now, now, false);
        };
    core::CounterItem counter;
    counter.variable = "count";
    counter.max = 2.5;
    const auto fractional = editor::counter_preview_values(counter);
    expect(fractional && (*fractional)[1] == 1.25 &&
               (*fractional)[2] == 2.5,
           "R3: counter preview values keep the fractional half and "
           "maximum as doubles");
    const auto half = stage_counter(counter, 1);
    expect(half.items.size() == 1 &&
               half.items.front().value_text == "1.25/2.5" &&
               half.items.front().remaining == 0.5,
           "R3: direct staging presents 1.25/2.5 at half progress");
    counter.max = 1e30;
    const auto huge = editor::counter_preview_values(counter);
    expect(huge && (*huge)[2] == 1e30,
           "R3: a finite 1e30 maximum survives preview values "
           "unnarrowed");
    const auto top = stage_counter(counter, 2);
    const auto top_slash =
        top.items.empty() ? std::string::npos
                          : top.items.front().value_text.find('/');
    expect(top.items.size() == 1 && top_slash != std::string::npos &&
               top.items.front().value_text.substr(0, top_slash) ==
                   top.items.front().value_text.substr(top_slash + 1) &&
               top.items.front().remaining == 1.0,
           "R3: 1e30 presents identical full-width text on both sides "
           "of the slash at full progress");
    const auto huge_half = stage_counter(counter, 1);
    expect(huge_half.items.size() == 1 &&
               huge_half.items.front().remaining == 0.5,
           "R3: the 1e30 half presents at half progress");
    for (const double invalid_max :
         {std::numeric_limits<double>::quiet_NaN(),
          std::numeric_limits<double>::infinity(), -1.0, 0.0}) {
      counter.max = invalid_max;
      const auto staged = stage_counter(counter, 1);
      expect(!editor::counter_preview_values(counter).has_value() &&
                 staged.state_word == "Unavailable" &&
                 staged.items.size() == 1 &&
                 staged.items.front().unavailable,
             "R3: invalid, nonfinite and negative maxima stage as "
             "Unavailable");
    }
    counter.display = core::CounterDisplay::pips;
    counter.max = 5.0;
    const auto odd = editor::counter_preview_values(counter);
    expect(odd && (*odd)[1] == 2.0,
           "R3: an odd 5-pip maximum halves to 2");
    const auto pip_half = stage_counter(counter, 1);
    expect(pip_half.items.size() == 1 &&
               pip_half.items.front().value_text == "2/5" &&
               pip_half.items.front().pips == 5 &&
               pip_half.items.front().filled_pips == 2 &&
               pip_half.items.front().remaining == 0.4,
           "R3: 5 pips present 2/5 with two filled and 0.4 progress");
    for (const double invalid_pips : {0.0, 9.0, 2.5, -3.0}) {
      counter.max = invalid_pips;
      const auto staged = stage_counter(counter, 1);
      expect(!editor::counter_preview_values(counter).has_value() &&
                 staged.state_word == "Unavailable",
             "R3: pips maxima outside 1..8 or fractional stage as "
             "Unavailable");
    }
  }
  {
    editor::PanelItemDialog dialog(
        active_profile, show_automation, std::nullopt,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    auto *show = control<Fl_Choice>(dialog, "Show");
    std::string active_words[3];
    if (kind && show) {
      kind->value(2);
      kind->do_callback();
      Fl::check();
      for (int state = 0; state < 3; ++state) {
        show->value(state);
        show->do_callback();
        Fl::check();
        active_words[state] = description(dialog);
      }
    }
    expect(contains(active_words[0], "Running") &&
               contains(active_words[1], "Stopped") &&
               contains(active_words[2], "Unavailable"),
           "active timer Show states describe Running, Stopped and "
           "Unavailable");
    dialog.hide();
  }
  {
    const int old_body = kit::body();
    kit::set_body(14);
    editor::PanelItemDialog dialog(
        profile, show_automation, std::nullopt,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *primary = control<Fl_Button>(dialog, "&Add item");
    expect(dialog.w() <= Fl::w() && dialog.h() <= Fl::h() && primary &&
               primary->visible_r(),
           "the item dialog fits at body 14 with its footer visible");
    dialog.hide();
    kit::set_body(old_body);
  }
}
} // namespace

void fltk_kit_preview_states() {
  layerc::test::EditorTestEnvironment fixture("layerc-kit-preview_states", layerc::test::EditorTestScope::widget);
  const auto profile = write_fixture();
  editor::install_editor_style();
  item_preview_contrast(profile);
  item_preview_state(profile);
}
