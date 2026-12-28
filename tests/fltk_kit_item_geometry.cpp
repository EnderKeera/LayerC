#include "fltk_kit_geometry_fixture.hpp"
#include "fltk_pixel_capture.hpp"
#include "kit/text_scale.hpp"

#include <cmath>
#include <cstdlib>

using layerc::test::fltk_pixels::Pixels;

namespace {
void item_preview_layout(editor::PanelItemDialog &item) {
  editor::ItemPreview *preview = nullptr;
  std::function<void(Fl_Group &)> find_preview = [&](Fl_Group &group) {
    for (int i = 0; i < group.children() && !preview; ++i) {
      auto *child = group.child(i);
      if (auto *candidate = dynamic_cast<editor::ItemPreview *>(child))
        preview = candidate;
      else if (auto *nested = child->as_group())
        find_preview(*nested);
    }
  };
  find_preview(item);
  expect(preview != nullptr, "the add overlay item dialog has a live preview well");
  if (preview) expect(!preview->paint().ops.empty(), "the preview well paints the draft item");
  auto *kind = control<Fl_Choice>(item, "Item type");
  auto *custom = control<Fl_Check_Button>(item, "Custom label");
  std::function<Fl_Input *(Fl_Group &)> find_label_input;
  find_label_input = [&](Fl_Group &group) -> Fl_Input * {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *input = dynamic_cast<Fl_Input *>(child);
          input && input->label() && std::string(input->label()).find("label") != std::string::npos)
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
    expect(editor::accessibility::accessible_description(*preview).find("Dash") !=
               std::string::npos,
           "the preview description names the draft item");
  expect(kind_y == (kind ? kind->y() : -1) && custom_y == (custom ? custom->y() : -1) &&
             label_y == (label ? label->y() : -1),
         "nothing in the left column moves when the preview changes");
}

void item_preview_description(const core::GameProfile &profile) {
  const auto description_of = [&](const core::OverlayItem &current) {
    editor::PanelItemDialog dialog(profile, std::nullopt, current,
                                   [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    const editor::ItemPreview *found = nullptr;
    const std::function<void(Fl_Group &)> find_preview = [&](Fl_Group &group) {
      for (int i = 0; i < group.children(); ++i) {
        auto *child = group.child(i);
        if (auto *candidate = dynamic_cast<const editor::ItemPreview *>(child)) found = candidate;
        if (auto *nested = child->as_group()) find_preview(*nested);
      }
    };
    find_preview(dialog);
    const auto text = found ? editor::accessibility::accessible_description(*found) : std::string{};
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

// The preview shows a whole target in a small frame. A bar's text shrinks with the
// bar, and is left out where it could only smear over it.
void preview_text_stays_on_its_bar() {
  constexpr std::uint32_t backdrop = 0x202020;
  constexpr int left = 20, top = 40, bar_width = 360, bar_height = 30;
  editor::OverlayPreviewPaint paint;
  paint.ops.push_back({.kind = editor::OverlayPreviewOp::Kind::text,
                       .width = bar_width,
                       .height = bar_height,
                       .rgb = 0xffffff,
                       .text = "Ready gyp",
                       .font_px = 19});
  const auto ink_rows = [&](const double scale) {
    const Pixels pixels(400, 120, [&](Fl_Image_Surface &) {
      fl_color(fl_rgb_color(backdrop >> 16U, (backdrop >> 8U) & 0xffU, backdrop & 0xffU));
      fl_rectf(0, 0, 400, 120);
      editor::draw_overlay_paint(paint, left, top, scale);
    });
    std::pair<int, int> rows{120, -1};
    for (int y = 0; y < pixels.height(); ++y)
      for (int x = 0; x < pixels.width(); ++x)
        if (pixels.at(x, y) != pixels.at(0, 0))
          rows = {std::min(rows.first, y), std::max(rows.second, y)};
    return rows;
  };
  // A 1920 px target in a frame 260 px wide leaves this bar 4 px high.
  expect(ink_rows(260.0 / 1920.0).second < 0, "text too small to read is not drawn over its bar");
  for (const double scale : {.4, .6, 1.0}) {
    const auto rows = ink_rows(scale);
    expect(rows.second >= 0 && rows.first >= top &&
               rows.second < top + static_cast<int>(std::ceil(bar_height * scale)),
           "text stays inside its bar at scale " + std::to_string(scale) + ": rows " +
               std::to_string(rows.first) + " to " + std::to_string(rows.second));
  }
}

// LayerD's bars do not follow the editor's text size, so the preview draws them
// smaller by the same zoom that enlarges its own units.
void actual_size_ignores_the_text_zoom() {
  constexpr int well = 400, panel = 260, bar_height = 26;
  editor::OverlayPreviewPaint paint;
  auto &bar = paint.ops.emplace_back();
  bar.width = panel;
  bar.height = bar_height;
  bar.rgb = 0xff00ff;
  const int previous = editor::current_editor_text_scale();
  for (const int percent : {100, 130}) {
    editor::kit::apply_text_scale(percent);
    editor::ItemPreview preview(0, 0, well, 60);
    preview.set_paint(paint, panel, bar_height, 1.0, 0.0);
    const Pixels pixels(well, 60, [&](Fl_Image_Surface &) { preview.draw(); });
    int columns = 0;
    for (int x = 0; x < pixels.width(); ++x) columns += pixels.at(x, 5) == 0xff00ffU;
    const int expected = panel * 100 / percent;
    expect(std::abs(columns - expected) <= 1 &&
               std::abs(preview.paint_origin().first - (well - expected)) <= 1,
           "a bar keeps its size on the screen at " + std::to_string(percent) +
               " percent text: " + std::to_string(columns) + " of " + std::to_string(expected));
  }
  editor::kit::apply_text_scale(previous);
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
    const auto staged =
        editor::stage_item_preview(profile, std::nullopt, row, draft, true, 0, now, now, false);
    expect(staged.draft_rect.has_value() && staged.width > kit::scaled(300),
           "a long card row stages the draft's own rectangle");
    editor::ItemPreview well(0, 0, 300, 150);
    well.set_paint(staged.paint, staged.width, staged.height, staged.panel.anchor_x,
                   staged.panel.anchor_y, staged.draft_rect);
    const auto [left, top] = well.paint_origin();
    if (staged.draft_rect)
      expect(left + staged.draft_rect->left >= 0 && left + staged.draft_rect->right <= well.w() &&
                 left <= 0 && left + staged.width >= well.w(),
             "the last card of a long row is framed inside the 300 px "
             "well, which stays covered by the panel");
    editor::ItemPreview anchored(0, 0, 300, 150);
    anchored.set_paint(staged.paint, staged.width, staged.height, staged.panel.anchor_x,
                       staged.panel.anchor_y);
    expect(anchored.paint_origin().first == 0,
           "without a focus rectangle an oversized panel starts at the "
           "well's left edge (the old framing)");
  }
  const auto description_for = [&](const core::Panel &panel, const core::OverlayItem &current) {
    editor::PanelItemDialog dialog(
        profile, std::nullopt, current, [](const auto &) { return std::nullopt; }, nullptr, "",
        panel);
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
    const auto text = found ? editor::accessibility::accessible_description(*found) : std::string{};
    dialog.hide();
    return text;
  };
  {
    // Two bars share a label; only the first has a light, unreadable fill.
    core::Panel bars;
    bars.id = "framing-bars";
    bars.style = core::PanelStyle::bar;
    bars.items = std::vector<core::OverlayItem>{item_at(0, "Same", 0xF0F0F0U),
                                                item_at(1, "Same", 0x202020U)};
    const auto text = description_for(bars, bars.items->back());
    expect(text.find("Same") != std::string::npos && text.find("#F0F0F0") == std::string::npos,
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
    quiet.items = std::vector<core::OverlayItem>{item_at(0, std::nullopt, 0x2A3038U)};
    const auto text = description_for(quiet, quiet.items->front());
    expect(text.find("Mark #2A3038 is only") != std::string::npos,
           "a low-contrast mark warns with the label turned off");
  }
}

void item_dialog_opens_centred(const core::GameProfile &profile) {
  int area_x{}, area_y{}, area_w{}, area_h{};
  Fl::screen_work_area(area_x, area_y, area_w, area_h, 0);
  Fl_Window owner(area_x + area_w / 2 - 200, area_y + area_h / 2 - 150, 400, 300);
  owner.end();
  editor::PanelItemDialog dialog(
      profile, std::nullopt, std::nullopt, [](const auto &) { return std::nullopt; }, &owner);
  // A screen too small for the dialog keeps it on screen instead of centred.
  constexpr int frame_room = 80;
  expect((dialog.w() + frame_room > area_w ||
          std::abs((2 * dialog.x() + dialog.w()) - (2 * owner.x() + owner.w())) <= 1) &&
             (dialog.h() + frame_room > area_h ||
              std::abs((2 * dialog.y() + dialog.h()) - (2 * owner.y() + owner.h())) <= 1),
         "the overlay item dialog opens centred on its owner");
}

void add_item_field_layout(const core::GameProfile &profile) {
  editor::PanelItemDialog add_item(
      profile, std::nullopt, std::nullopt, [](const auto &) { return std::nullopt; }, nullptr,
      "Panel \u201C@Test & Co\u201D \u00B7 card \u00B7 row");
  add_item.show();
  Fl::check();
  auto *primary = control<Fl_Button>(add_item, "&Add item");
  auto *cancel = control<Fl_Button>(add_item, "&Cancel");
  expect(primary && cancel && primary->visible_r() && cancel->visible_r() &&
             primary->x() < cancel->x() && primary->y() + primary->h() <= add_item.h() &&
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
      if (auto *text = dynamic_cast<kit::WrappedText *>(child); text && text->label()) {
        const std::string_view label(text->label());
        if (label.find("\xE2\x80\x9C") != std::string_view::npos &&
            label.find("\xC2\xB7") != std::string_view::npos)
          curly_caption = true;
      }
      if (auto *nested = child->as_group()) find_curly(*nested);
    }
  };
  find_curly(add_item);
  expect(curly_caption, "the panel caption keeps U+201C quotes and U+00B7 middle dots");
  auto *kind_choice = control<Fl_Choice>(add_item, "Item type");
  auto *source_choice = control<Fl_Choice>(add_item, "Source");
  auto *label_input = control<Fl_Input>(add_item, "Item label");
  auto *maximum_input = control<Fl_Input>(add_item, "Counter maximum (optional)");
  auto *display_choice = control<Fl_Choice>(add_item, "Counter display");
  auto *flash_input = control<Fl_Input>(add_item, "Flash Hz (0 = off)");
  auto *interval_input = control<Fl_Input>(add_item, "Preset seconds");
  expect(kind_choice && source_choice && label_input && maximum_input && display_choice &&
             flash_input && interval_input,
         "the add overlay item dialog exposes every labeled field");
  if (kind_choice && source_choice && label_input && maximum_input && display_choice &&
      flash_input && interval_input) {
    auto *show_choice = control<Fl_Choice>(add_item, "Show");
    auto *backdrop_choice = control<Fl_Choice>(add_item, "Backdrop");
    fl_font(FL_HELVETICA, kit::body());
    const auto check_side_label = [&](Fl_Widget *field, const bool shown) {
      auto *row_label =
          dynamic_cast<kit::RowLabel *>(editor::accessibility::accessible_label(*field));
      bool ok = row_label && field->labeltype() == FL_NO_LABEL &&
                std::string_view(row_label->label() ? row_label->label() : "") ==
                    std::string_view(field->label() ? field->label() : "") &&
                (row_label->visible_r() != 0) == shown && (field->visible_r() != 0) == shown;
      if (ok && shown) {
        int w = 0, h = 0;
        fl_measure(field->label(), w, h, FL_ALIGN_LEFT);
        ok = row_label->y() == field->y() && row_label->h() == field->h() &&
             row_label->x() < field->x() && row_label->x() + row_label->w() <= field->x() &&
             w <= row_label->w();
      }
      return ok;
    };
    expect(!label_input->active_r() && check_side_label(label_input, true) && show_choice &&
               backdrop_choice && check_side_label(show_choice, true) &&
               check_side_label(backdrop_choice, true),
           "readable aligned left buddy labels sit beside their fields, "
           "including Show and Backdrop and a disabled Item label");
    for (int kind_index = 0; kind_index < 7; ++kind_index) {
      kind_choice->value(kind_index);
      kind_choice->do_callback();
      Fl::check();
      const bool ok =
          check_side_label(kind_choice, true) && check_side_label(source_choice, true) &&
          check_side_label(label_input, true) && check_side_label(maximum_input, kind_index == 3) &&
          check_side_label(display_choice, kind_index == 3) &&
          check_side_label(flash_input, kind_index == 4) &&
          check_side_label(interval_input, kind_index == 6);
      std::vector<Fl_Widget *> shown_fields{kind_choice, source_choice, label_input, show_choice,
                                            backdrop_choice};
      if (kind_index == 3) shown_fields.insert(shown_fields.end(), {maximum_input, display_choice});
      if (kind_index == 4) shown_fields.push_back(flash_input);
      if (kind_index == 6) shown_fields.push_back(interval_input);
      std::string outside;
      bool no_overlap = true;
      for (std::size_t i = 0; i < shown_fields.size(); ++i) {
        auto *a = shown_fields[i];
        auto *buddy = editor::accessibility::accessible_label(*a);
        const auto inside = [&](const Fl_Widget *widget) {
          if (!widget) return false;
          const Fl_Widget *bounds = widget;
          while (bounds->parent() != nullptr && bounds->parent() != &add_item)
            bounds = bounds->parent();
          return widget->x() >= bounds->x() && widget->y() >= bounds->y() &&
                 widget->x() + widget->w() <= bounds->x() + bounds->w() &&
                 widget->y() + widget->h() <= bounds->y() + bounds->h();
        };
        if (!inside(a)) outside += " field:" + std::string(a->label() ? a->label() : "?");
        if (!inside(buddy)) outside += " buddy:" + std::string(a->label() ? a->label() : "?");
        for (std::size_t j = i + 1; j < shown_fields.size(); ++j) {
          auto *b = shown_fields[j];
          no_overlap = no_overlap && !(a->x() < b->x() + b->w() && b->x() < a->x() + a->w() &&
                                       a->y() < b->y() + b->h() && b->y() < a->y() + a->h());
        }
      }
      expect(ok, "every field keeps a readable aligned left buddy label and "
                 "kind-conditional labels hide with their fields for kind " +
                     std::to_string(kind_index));
      expect(outside.empty(), "every shown field and its buddy label stay inside the dialog "
                              "for kind " +
                                  std::to_string(kind_index) + outside);
      expect(no_overlap, "shown rows do not overlap for kind " + std::to_string(kind_index));
    }
    kind_choice->value(0);
    kind_choice->do_callback();
    Fl::check();
    core::OverlayItem edit_current;
    edit_current.id = "edit-row";
    edit_current.content = core::CooldownItem{profile.cooldowns.front().id};
    editor::PanelItemDialog edit_item(profile, std::nullopt, edit_current,
                                      [](const auto &) { return std::nullopt; });
    edit_item.show();
    Fl::check();
    expect(check_side_label(control<Fl_Choice>(edit_item, "Item type"), true) &&
               check_side_label(control<Fl_Choice>(edit_item, "Source"), true) &&
               check_side_label(control<Fl_Input>(edit_item, "Item label"), true) &&
               check_side_label(control<Fl_Choice>(edit_item, "Show"), true) &&
               check_side_label(control<Fl_Choice>(edit_item, "Backdrop"), true),
           "the edit overlay item dialog keeps readable aligned left buddy labels");
    edit_item.hide();
  }
  add_item.hide();
}

void input_item_descriptions(core::GameProfile profile) {
  const auto &id = profile.cooldowns.front().id;
  core::OverlayItem current;
  current.id = "input-row";
  current.content = core::InputItem{id};
  const auto check = [&](const char *notice) {
    editor::PanelItemDialog dialog(profile, std::nullopt, current,
                                   [](const auto &) { return std::nullopt; });
    dialog.show();
    Fl::check();
    auto *kind = control<Fl_Choice>(dialog, "Item type");
    expect(kind && kind->text() && std::string_view(kind->text()) == "Key or button",
           "the input row opens as Key or button");
    for (const auto *name : {"Item type", "Source", "Show"}) {
      auto *field = control<Fl_Choice>(dialog, name);
      expect(field && field->visible_r() &&
                 editor::accessibility::accessible_description(*field).find(notice) !=
                     std::string::npos,
             std::string(name) + " exposes the input notice to UIA and AT-SPI");
    }
    dialog.hide();
  };
  profile.game.global = false;
  profile.bindings.clear();
  check("No key or button is bound");
  const core::InputToken key{core::InputDevice::keyboard, 0x12, 0};
  profile.bindings.push_back({.cooldown_id = id, .chord = {{key}}});
  check("screen or stream");
  profile.game.global = true;
  check("A global profile cannot show");
}

void preserved_color_edit_refusal(const core::GameProfile &profile) {
  const std::function<Fl_Input *(Fl_Group &)> find_hex = [&](Fl_Group &group) -> Fl_Input * {
    Fl_Input *found = nullptr;
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (auto *input = dynamic_cast<Fl_Input *>(child);
          input && input->value() && input->value()[0] == '#')
        found = input;
      if (auto *nested = child->as_group())
        if (auto *inner = find_hex(*nested)) found = inner;
    }
    return found;
  };
  core::OverlayItem current;
  current.id = "preserved-row";
  current.content = core::CooldownItem{profile.cooldowns.front().id};
  current.extra_fields.emplace("color", core::json::Value(true));
  std::optional<editor::PanelItemDraft> saved;
  editor::PanelItemDialog dialog(profile, std::nullopt, current, [&](const auto &draft) {
    saved = draft;
    return std::nullopt;
  });
  dialog.show();
  Fl::check();
  auto *primary = control<Fl_Button>(dialog, "&Save item");
  auto *custom = control<Fl_Check_Button>(dialog, "Custom label");
  auto *label_input = control<Fl_Input>(dialog, "Item label");
  auto *use_fill = control<Fl_Check_Button>(dialog, "&Use panel fill");
  expect(primary && custom && label_input && use_fill,
         "the edit dialog exposes Save item, Custom label, Item label and "
         "Use panel fill");
  if (!primary || !custom || !label_input || !use_fill) {
    dialog.hide();
    return;
  }
  custom->value(1);
  custom->do_callback();
  label_input->value("Dash");
  label_input->do_callback();
  Fl::check();
  primary->do_callback();
  Fl::check();
  expect(saved && saved->item.label == "Dash" && !saved->item.color &&
             saved->item.extra_fields.contains("color") &&
             saved->item.extra_fields.at("color").is_bool() &&
             saved->item.extra_fields.at("color").as_bool(),
         "an unrelated edit preserves the non-RGB colour extension exactly");
  if (!saved) {
    dialog.hide();
    return;
  }
  std::optional<editor::PanelItemDraft> saved_after;
  std::string announced_text;
  editor::PanelItemDialog second(
      profile, std::nullopt, saved->item,
      [&](const auto &draft) {
        saved_after = draft;
        return std::nullopt;
      },
      nullptr, {}, {}, [&](Fl_Widget *, const std::string &message) { announced_text = message; });
  second.show();
  Fl::check();
  auto *primary2 = control<Fl_Button>(second, "&Save item");
  auto *use_fill2 = control<Fl_Check_Button>(second, "&Use panel fill");
  auto *color_button = control<kit::ColorButton>(second);
  expect(primary2 && use_fill2 && color_button,
         "the second edit dialog exposes Save item, Use panel fill and the "
         "colour button");
  if (!primary2 || !use_fill2 || !color_button) {
    second.hide();
    return;
  }
  {
    ModalProbe probe("Choose color \u2014 LayerE", [&](Fl_Window &modal) {
      // The chooser's RGB channel inputs precede the Hex field; pick the
      // input already holding a #RRGGBB value.
      auto *hex = find_hex(modal);
      auto *ok = control<Fl_Button>(modal, "OK");
      if (!expect(hex && ok, "the color chooser exposes its Hex field and OK button")) {
        modal.hide();
        return;
      }
      hex->value("#112233");
      hex->do_callback();
      ok->do_callback();
    });
    color_button->do_callback();
  }
  Fl::check();
  expect(color_button->swatch() == 0x112233U,
         "the entered #112233 is really pinned on the item color button before Save");
  primary2->do_callback();
  Fl::check();
  std::string status_label;
  const std::function<void(Fl_Group &)> find_reason = [&](Fl_Group &group) {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (child->visible_r() && child->label() &&
          std::string_view(child->label()).find("non-RGB color data") != std::string_view::npos)
        status_label = child->label();
      if (auto *nested = child->as_group()) find_reason(*nested);
    }
  };
  find_reason(second);
  const bool announced = !status_label.empty();
  expect(second.shown(), "pinning an RGB colour over the preserved extension keeps the "
                         "edit dialog open");
  expect(!saved_after, "pinning an RGB colour over the preserved extension does not apply");
  expect(Fl::focus() == use_fill2, "the preserved-extension refusal focuses Use panel fill");
  expect(announced, "the preserved-extension refusal announces its reason inline");
  expect(announced_text.find("non-RGB color data") != std::string::npos,
         "the refusal announces its reason through the Announce callback");
  expect(!status_label.empty() && status_label == announced_text,
         "the visible status label matches the announced refusal");
  use_fill2->value(1);
  use_fill2->do_callback();
  Fl::check();
  status_label.clear();
  find_reason(second);
  expect(status_label.empty(), "checking Use panel fill clears the stale conflict message");
  primary2->do_callback();
  Fl::check();
  expect(saved_after && !saved_after->item.color &&
             saved_after->item.extra_fields.contains("color") &&
             saved_after->item.extra_fields.at("color").is_bool() &&
             saved_after->item.extra_fields.at("color").as_bool(),
         "checking Use panel fill saves with the extension unchanged");
  second.hide();
}

void edit_item_refusal(const core::GameProfile &profile) {
  bool applied = false;
  core::OverlayItem current;
  current.content = core::IndicatorItem{"flag", 1.0};
  editor::PanelItemDialog edit_item(profile, std::nullopt, current, [&](const auto &) {
    applied = true;
    return std::nullopt;
  });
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
    expect(Fl::focus() == flash, "a refused overlay item edit focuses the Flash Hz field");
  }
  edit_item.hide();
}
} // namespace

void fltk_kit_item_geometry() {
  layerc::test::EditorTestEnvironment fixture("layerc-kit-item_geometry",
                                              layerc::test::EditorTestScope::widget);
  const auto profile = write_fixture();
  editor::install_editor_style();
  editor::PanelItemDialog item(profile, std::nullopt, std::nullopt,
                               [](const auto &) { return std::nullopt; });
  show_and_inspect(item);
  item_preview_layout(item);
  item_preview_description(profile);
  preview_text_stays_on_its_bar();
  actual_size_ignores_the_text_zoom();
  item_preview_framing(profile);
  item_dialog_opens_centred(profile);
  add_item_field_layout(profile);
  input_item_descriptions(profile);
  edit_item_refusal(profile);
  preserved_color_edit_refusal(profile);
}
