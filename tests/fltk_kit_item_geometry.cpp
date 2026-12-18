#include "fltk_kit_geometry_fixture.hpp"

namespace {
void item_preview_layout(editor::PanelItemDialog &item) {
  editor::ItemPreview *preview = nullptr;
  std::function<void(Fl_Group &)> find_preview =
      [&](Fl_Group &group) {
        for (int i = 0; i < group.children() && !preview; ++i) {
          auto *child = group.child(i);
          if (auto *candidate =
                  dynamic_cast<editor::ItemPreview *>(child))
            preview = candidate;
          else if (auto *nested = child->as_group())
            find_preview(*nested);
        }
      };
  find_preview(item);
  expect(preview != nullptr,
         "the add overlay item dialog has a live preview well");
  if (preview)
    expect(!preview->paint().ops.empty(),
           "the preview well paints the draft item");
  auto *kind = control<Fl_Choice>(item, "Item type");
  auto *custom = control<Fl_Check_Button>(item, "Custom label");
  std::function<Fl_Input *(Fl_Group &)> find_label_input;
  find_label_input = [&](Fl_Group &group) -> Fl_Input * {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *input = dynamic_cast<Fl_Input *>(child);
          input && input->label() &&
          std::string(input->label()).find("label") != std::string::npos)
        return input;
      if (auto *nested = child->as_group())
        if (auto *found = find_label_input(*nested)) return found;
    }
    return nullptr;
  };
  auto *label = find_label_input(item);
  if (preview && kind) {
    for (int k = 1; k <= 5; ++k) {
      kind->value(k);
      kind->do_callback();
      Fl::check();
      preview->draw();
    }
    kind->value(0);
    kind->do_callback();
    Fl::check();
  }
  const int kind_y = kind ? kind->y() : -1;
  const int custom_y = custom ? custom->y() : -1;
  const int label_y = label ? label->y() : -1;
  if (custom && label) {
    custom->value(1);
    custom->do_callback();
    label->value("Dash");
    custom->do_callback();
    Fl::check();
  }
  if (preview)
    expect(editor::accessibility::accessible_description(*preview)
               .find("Dash") != std::string::npos,
           "the preview description names the draft item");
  expect(kind_y == (kind ? kind->y() : -1) &&
             custom_y == (custom ? custom->y() : -1) &&
             label_y == (label ? label->y() : -1),
         "nothing in the left column moves when the preview changes");
}

void item_preview_description(const core::GameProfile &profile) {
  const auto description_of = [&](const core::OverlayItem &current) {
    editor::PanelItemDialog dialog(
        profile, std::nullopt, current,
        [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    const editor::ItemPreview *found = nullptr;
    const std::function<void(Fl_Group &)> find_preview =
        [&](Fl_Group &group) {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            if (auto *candidate =
                    dynamic_cast<const editor::ItemPreview *>(child))
              found = candidate;
            if (auto *nested = child->as_group()) find_preview(*nested);
          }
        };
    find_preview(dialog);
    const auto text = found ? editor::accessibility::accessible_description(*found)
                            : std::string{};
    dialog.hide();
    return text;
  };
  core::OverlayItem known;
  known.content = core::CooldownItem{profile.cooldowns.front().id};
  expect(description_of(known).find("Ready") != std::string::npos,
         "the item preview describes a known cooldown as Ready");
  core::OverlayItem unknown;
  unknown.content = core::CooldownItem{"missing-cooldown"};
  expect(description_of(unknown).find("Unavailable") != std::string::npos,
         "the item preview describes an unknown cooldown as Unavailable");
  const auto before = editor::overlay_paint_draw_call_count();
  editor::ItemPreview preview(0, 0, 10, 10);
  expect(editor::accessibility::accessible_role(preview) == editor::a11y::Role::image,
         "the item preview is exposed as a noninteractive image");
  preview.draw();
  expect(editor::overlay_paint_draw_call_count() > before,
         "the item preview draws through the shared overlay painter");
}

// N8: the item being edited is framed in the well and its readability
// lines come from its own paint, never a same-labelled neighbour, with
// mark checks even when no label is drawn.
void item_preview_framing(const core::GameProfile &profile) {
  const auto item_at = [&](const int index, std::optional<std::string> label,
                           std::optional<std::uint32_t> color) {
    core::OverlayItem item;
    item.id = "framing-" + std::to_string(index);
    item.label = std::move(label);
    item.color = color;
    item.content = core::CooldownItem{profile.cooldowns.front().id};
    return item;
  };
  {
    core::Panel row;
    row.id = "framing-row";
    row.style = core::PanelStyle::card;
    row.layout = core::PanelLayout::row;
    row.items = std::vector<core::OverlayItem>{};
    for (int index = 0; index < 8; ++index)
      row.items->push_back(item_at(index, std::nullopt, std::nullopt));
    const auto draft = row.items->back();
    const auto now = std::chrono::steady_clock::now();
    const auto staged = editor::stage_item_preview(
        profile, std::nullopt, row, draft, true, 0, now, now, false);
    expect(staged.draft_rect.has_value() && staged.width > kit::scaled(300),
           "a long card row stages the draft's own rectangle");
    editor::ItemPreview well(0, 0, 300, 150);
    well.set_paint(staged.paint, staged.width, staged.height,
                   staged.panel.anchor_x, staged.panel.anchor_y,
                   staged.draft_rect);
    const auto [left, top] = well.paint_origin();
    if (staged.draft_rect)
      expect(left + staged.draft_rect->left >= 0 &&
                 left + staged.draft_rect->right <= well.w() &&
                 left <= 0 && left + staged.width >= well.w(),
             "the last card of a long row is framed inside the 300 px "
             "well, which stays covered by the panel");
    editor::ItemPreview anchored(0, 0, 300, 150);
    anchored.set_paint(staged.paint, staged.width, staged.height,
                       staged.panel.anchor_x, staged.panel.anchor_y);
    expect(anchored.paint_origin().first == 0,
           "without a focus rectangle an oversized panel starts at the "
           "well's left edge (the old framing)");
  }
  const auto description_for = [&](const core::Panel &panel,
                                    const core::OverlayItem &current) {
    editor::PanelItemDialog dialog(
        profile, std::nullopt, current,
        [](const auto &) { return std::nullopt; }, nullptr, "", panel);
    dialog.show();
    Fl::check();
    const editor::ItemPreview *found = nullptr;
    const std::function<void(Fl_Group &)> visit = [&](Fl_Group &group) {
      for (int i = 0; i < group.children() && !found; ++i) {
        auto *child = group.child(i);
        if (auto *candidate = dynamic_cast<const editor::ItemPreview *>(child))
          found = candidate;
        else if (auto *nested = child->as_group())
          visit(*nested);
      }
    };
    visit(dialog);
    const auto text = found
                          ? editor::accessibility::accessible_description(*found)
                          : std::string{};
    dialog.hide();
    return text;
  };
  {
    // Two bars share a label; only the first has a light, unreadable fill.
    core::Panel bars;
    bars.id = "framing-bars";
    bars.style = core::PanelStyle::bar;
    bars.items = std::vector<core::OverlayItem>{
        item_at(0, "Same", 0xF0F0F0U), item_at(1, "Same", 0x202020U)};
    const auto text = description_for(bars, bars.items->back());
    expect(text.find("Same") != std::string::npos &&
               text.find("#F0F0F0") == std::string::npos,
           "a duplicate label never reports the neighbouring item's fill");
    const auto first = description_for(bars, bars.items->front());
    expect(first.find("on the fill #F0F0F0") != std::string::npos,
           "the light-filled item itself still reports its fill contrast");
  }
  {
    // Text off: the mark is still checked against the background.
    core::Panel quiet;
    quiet.id = "framing-quiet";
    quiet.style = core::PanelStyle::bar;
    quiet.bar.show_text = false;
    quiet.items = std::vector<core::OverlayItem>{
        item_at(0, std::nullopt, 0x2A3038U)};
    const auto text = description_for(quiet, quiet.items->front());
    expect(text.find("Mark #2A3038 is only") != std::string::npos,
           "a low-contrast mark warns with the label turned off");
  }
}

void add_item_field_layout(const core::GameProfile &profile) {
  editor::PanelItemDialog add_item(profile, std::nullopt, std::nullopt,
                                   [](const auto &) { return std::nullopt; },
                                   nullptr, "Panel \u201C@Test & Co\u201D \u00B7 card \u00B7 row");
  add_item.show();
  Fl::check();
  auto *primary = control<Fl_Button>(add_item, "&Add item");
  auto *cancel = control<Fl_Button>(add_item, "&Cancel");
  expect(primary && cancel && primary->visible_r() && cancel->visible_r() &&
             primary->x() < cancel->x() &&
             primary->y() + primary->h() <= add_item.h() &&
             cancel->y() + cancel->h() <= add_item.h(),
         "the add overlay item dialog keeps Add item before Cancel in a visible footer");
  bool literal_caption = false;
  const std::function<void(Fl_Group &)> find_caption = [&](Fl_Group &group) {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *text = dynamic_cast<kit::WrappedText *>(child);
          text && text->label() &&
          std::string_view(text->label()).find("@@Test & Co") != std::string_view::npos)
        literal_caption = true;
      if (auto *nested = child->as_group()) find_caption(*nested);
    }
  };
  find_caption(add_item);
  expect(literal_caption, "the panel caption shows a user panel name literally");
  bool curly_caption = false;
  const std::function<void(Fl_Group &)> find_curly = [&](Fl_Group &group) {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *text = dynamic_cast<kit::WrappedText *>(child);
          text && text->label()) {
        const std::string_view label(text->label());
        if (label.find("\xE2\x80\x9C") != std::string_view::npos &&
            label.find("\xC2\xB7") != std::string_view::npos)
          curly_caption = true;
      }
      if (auto *nested = child->as_group()) find_curly(*nested);
    }
  };
  find_curly(add_item);
  expect(curly_caption,
         "the panel caption keeps U+201C quotes and U+00B7 middle dots");
  auto *kind_choice = control<Fl_Choice>(add_item, "Item type");
  auto *source_choice = control<Fl_Choice>(add_item, "Source");
  auto *label_input = control<Fl_Input>(add_item, "Item label");
  auto *maximum_input =
      control<Fl_Input>(add_item, "Counter maximum (optional)");
  auto *display_choice = control<Fl_Choice>(add_item, "Counter display");
  auto *flash_input = control<Fl_Input>(add_item, "Flash Hz (0 = off)");
  auto *interval_input = control<Fl_Input>(add_item, "Preset seconds");
  expect(kind_choice && source_choice && label_input && maximum_input &&
             display_choice && flash_input && interval_input,
         "the add overlay item dialog exposes every labeled field");
  if (kind_choice && source_choice && label_input && maximum_input &&
      display_choice && flash_input && interval_input) {
    fl_font(FL_HELVETICA, kit::body());
    const int label_h = fl_height();
    for (int kind_index = 0; kind_index < 6; ++kind_index) {
      kind_choice->value(kind_index);
      kind_choice->do_callback();
      Fl::check();
      std::vector<Fl_Widget *> labeled{kind_choice, source_choice,
                                       label_input};
      if (kind_index == 3) {
        labeled.push_back(maximum_input);
        labeled.push_back(display_choice);
      }
      if (kind_index == 4) labeled.push_back(flash_input);
      if (kind_index == 5) labeled.push_back(interval_input);
      int previous_bottom = labeled.front()->parent()->y();
      bool reserved = true;
      for (auto *widget : labeled) {
        if (!widget->visible_r() || !widget->label() || !widget->label()[0])
          reserved = false;
        // Without FL_ALIGN_TOP_LEFT the label draws left of the column
        // (FLTK's Fl_Input/Fl_Choice default) and is clipped away, even
        // though the strip above is reserved.
        if (!(widget->align() & FL_ALIGN_TOP) ||
            (widget->align() & FL_ALIGN_INSIDE))
          reserved = false;
        if (widget->y() - label_h < previous_bottom) reserved = false;
        previous_bottom = widget->y() + widget->h();
      }
      expect(reserved,
             "the add overlay item dialog reserves a visible label strip "
             "above every field (top-aligned label) for kind " +
                 std::to_string(kind_index));
    }
    kind_choice->value(0);
    kind_choice->do_callback();
    Fl::check();
  }
  add_item.hide();
}

void edit_item_refusal(const core::GameProfile &profile) {
  bool applied = false;
  core::OverlayItem current;
  current.content = core::IndicatorItem{"flag", 1.0};
  editor::PanelItemDialog edit_item(
      profile, std::nullopt, current,
      [&](const auto &) { applied = true; return std::nullopt; });
  edit_item.show();
  Fl::check();
  auto *primary = control<Fl_Button>(edit_item, "&Save item");
  auto *flash = control<Fl_Input>(edit_item, "Flash Hz (0 = off)");
  expect(primary && flash, "the edit overlay item dialog has Save item and Flash Hz");
  if (primary && flash) {
    flash->value("9");
    primary->do_callback();
    expect(edit_item.shown() && !applied,
           "a refused overlay item edit keeps the dialog open without applying");
    expect(Fl::focus() == flash,
           "a refused overlay item edit focuses the Flash Hz field");
  }
  edit_item.hide();
}
} // namespace

void fltk_kit_item_geometry() {
  layerc::test::EditorTestEnvironment fixture("layerc-kit-item_geometry", layerc::test::EditorTestScope::widget);
  const auto profile = write_fixture();
  editor::install_editor_style();
  editor::PanelItemDialog item(profile, std::nullopt, std::nullopt,
                               [](const auto &) { return std::nullopt; });
  show_and_inspect(item);
  item_preview_layout(item);
  item_preview_description(profile);
  item_preview_framing(profile);
  add_item_field_layout(profile);
  edit_item_refusal(profile);
}
