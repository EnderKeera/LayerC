#include "fltk_kit_gallery_fixture.hpp"
#include "automation_editor.hpp"
#include "kit/layout.hpp"

#include <FL/Fl_Choice.H>
#include <algorithm>
#include <functional>

namespace layerc::test::gallery {
std::filesystem::path output_directory() {
#ifdef _WIN32
  constexpr auto variable = L"LAYERC_KIT_GALLERY_DIR";
  const auto size = GetEnvironmentVariableW(variable, nullptr, 0);
  if (size == 0) return {};
  std::wstring value(size, L'\0');
  const auto length = GetEnvironmentVariableW(variable, value.data(), size);
  if (!length || length >= size) return {};
  value.resize(length);
  return value;
#else
  const auto *value = std::getenv("LAYERC_KIT_GALLERY_DIR");
  return value ? std::filesystem::path(value) : std::filesystem::path{};
#endif
}

void caption(const char *text, const EditorBounds &box, std::uint32_t color, Fl_Align align) {
  fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
  fl_color(kit::fl_of(color));
  fl_draw(text, box.x, box.y, box.width, box.height, align | FL_ALIGN_CLIP);
}

struct Sample {
  const char *label;
  kit::ControlState state;
};
constexpr std::array buttons{
    Sample{"Rest", {}}, Sample{"Hover", {.hot = true}}, Sample{"Pressed", {.pressed = true}},
    Sample{"Focus", {.focused = true}}, Sample{"Disabled", {.enabled = false}}};

void controls(const Gallery &gallery) {
  const int margin = metric(Metric::margin), pitch = metric(Metric::row_pitch);
  const int height = metric(Metric::control_height), combo = metric(Metric::combo_height);
  const int column = kit::scaled(114), gap = metric(Metric::gap_dialog);
  const auto ink = kit::control_ink(EditorRole::button);
  const auto field = kit::control_ink(EditorRole::edit);
  gallery.page("Button", "rest,hover,pressed,focus,disabled; neutral and primary",
               2 * margin + 2 * column + gap, 2 * margin + 5 * pitch, [&](auto &) {
                 for (std::size_t i = 0; i < buttons.size(); ++i) {
                   const auto &sample = buttons[i];
                   for (const bool primary : {false, true}) {
                     auto state = sample.state;
                     state.primary = primary;
                     const EditorBounds box{margin + (primary ? column + gap : 0),
                                            margin + static_cast<int>(i) * pitch, column, height};
                     kit::paint_button(box, state, ink);
                     caption(sample.label, box,
                             !state.enabled ? ink.disabled
                             : primary      ? ink.on_accent
                                            : ink.text,
                             FL_ALIGN_CENTER);
                   }
                 }
               });
  gallery.page(
      "Edit", "rest,focus,disabled", 2 * margin + column, 2 * margin + 3 * pitch, [&](auto &) {
        const std::array samples{buttons[0], buttons[3], buttons[4]};
        for (std::size_t i = 0; i < samples.size(); ++i) {
          const auto &sample = samples[i];
          const EditorBounds box{margin, margin + static_cast<int>(i) * pitch, column, height};
          kit::paint_field(box, sample.state, field);
          caption(sample.label, {box.x + gap, box.y, box.width - gap, box.height},
                  sample.state.enabled ? field.text : field.disabled, FL_ALIGN_LEFT);
        }
      });
  gallery.page("DropDown", "rest,hover,open,focus,disabled", 2 * margin + column,
               2 * margin + 5 * pitch, [&](auto &) {
                 const std::array samples{buttons[0], buttons[1], Sample{"Open", {.open = true}},
                                          buttons[3], buttons[4]};
                 for (std::size_t i = 0; i < samples.size(); ++i) {
                   const auto &sample = samples[i];
                   Fl_Label label{};
                   label.value = sample.label;
                   label.font = FL_HELVETICA;
                   label.size = FL_NORMAL_SIZE;
                   label.type = FL_NORMAL_LABEL;
                   kit::paint_dropdown(
                       {margin, margin + static_cast<int>(i) * pitch, column, combo}, sample.state,
                       field, label);
                 }
               });
  gallery.page("NumberField", "isolated control: valid,focused,disabled", 2 * margin + column,
               2 * margin + 3 * pitch, [&](Fl_Image_Surface &surface) {
                 Fl_Window host(column + 2 * margin, 3 * pitch + margin);
                 const kit::NumberFieldDomain domain{1, 86400000, 100, 0, true};
                 kit::NumberField value(margin, margin, column, nullptr, domain,
                                        "Duration in seconds");
                 host.end();
                 editor::apply_editor_window_appearance(host);
                 value.value("1.234");
                 surface.draw(&value, margin, margin);
                 Fl::focus(&value);
                 surface.draw(&value, margin, margin + pitch);
                 Fl::focus(nullptr);
                 value.deactivate();
                 surface.draw(&value, margin, margin + 2 * pitch);
                 expect(value.h() == height, "numeric field uses the shared control height");
               });
  const auto check_ink = kit::control_ink(EditorRole::checkbox);
  gallery.page("CheckBox", "unchecked,checked,hover,pressed,focus,disabled; check and radio",
               2 * margin + 2 * column + gap, 2 * margin + 6 * pitch, [&](auto &) {
                 for (const bool radio : {false, true}) {
                   const std::array states{kit::CheckState{},
                                           kit::CheckState{.checked = true},
                                           kit::CheckState{.hot = true},
                                           kit::CheckState{.checked = true, .pressed = true},
                                           kit::CheckState{.checked = true, .focused = true},
                                           kit::CheckState{.checked = true, .enabled = false}};
                   const std::array names{"Unchecked", "Checked", "Hover",
                                          "Pressed",   "Focus",   "Disabled"};
                   for (std::size_t i = 0; i < states.size(); ++i) {
                     auto state = states[i];
                     state.radio = radio;
                     const EditorBounds row{margin + (radio ? column + gap : 0),
                                            margin + static_cast<int>(i) * pitch, column, height};
                     const auto square = kit::paint_check_box(row, state, check_ink);
                     const int inset = square.width + gap;
                     caption(names[i], {row.x + inset, row.y, row.width - inset, row.height},
                             state.enabled ? check_ink.text : check_ink.disabled, FL_ALIGN_LEFT);
                     if (state.focused) kit::paint_focus_ring(row, check_ink.accent);
                   }
                 }
               });
  gallery.page(
      "ColorButton", "painter specimen: rest,hover,pressed,focus,disabled", 2 * margin + 2 * column,
      2 * margin + 5 * pitch, [&](auto &) {
        for (std::size_t i = 0; i < buttons.size(); ++i) {
          const auto &sample = buttons[i];
          const EditorBounds box{margin, margin + static_cast<int>(i) * pitch, 2 * column, height};
          kit::paint_button(box, sample.state, ink);
          const auto swatch = kit::paint_color_swatch(box, editor::current_editor_tokens().yes,
                                                      sample.state.enabled, ink);
          const int pad = metric(Metric::swatch_inset);
          const int inset = swatch.x + swatch.width - box.x + pad;
          const auto disabled = kit::control_ink(EditorRole::label).disabled;
          caption(sample.label, {box.x + inset, box.y, box.width - inset - pad / 2, box.height},
                  sample.state.enabled ? ink.text : disabled, FL_ALIGN_LEFT);
        }
      });
  if (gallery.scale() == 1.0F) {
    Image image(column, 2 * height, 1.0F);
    image.draw([&](auto &) {
      kit::paint_field({0, 0, column, height}, {}, field);
      kit::paint_field({0, height, column, height}, {.focused = true}, field);
    });
    const auto border = metric(Metric::outline), ring = metric(Metric::focus_width);
    expect(border == 1 && ring == 2 && height == (kit::body() == 12 ? 26 : 30),
           "field outline, focus ring and height follow the Windows token scaling rule");
    expect(image.rgb(border - 1, height / 2) == field.border &&
               image.rgb(border, height / 2) == field.fill &&
               image.rgb(ring - 1, height + height / 2) == field.accent &&
               image.rgb(ring, height + height / 2) == field.fill,
           "edit specimen has exactly the expected outline and focus width");
  }
}

void lists(const Gallery &gallery) {
  const int margin = metric(Metric::margin), gap = metric(Metric::gap_dialog);
  const int width = kit::scaled(200), row = metric(Metric::list_row);
  const auto tokens = editor::current_editor_tokens();
  const auto role = kit::control_ink(EditorRole::list);
  // Resolve the unmodified specimen's selection like ListBrowser does.
  const auto selected_text =
      editor::editor_style_contrast_palette() ? role.on_accent
      : editor::current_editor_style_appearance().theme == EditorTheme::system
          ? kit::rgb_of(fl_contrast(kit::fl_of(role.text), kit::fl_of(tokens.selection)))
          : role.text;
  const kit::ListRowInk ink{role.fill,
                            role.text,
                            kit::painted_neutral_hover_fill(role),
                            tokens.selection,
                            selected_text,
                            role.disabled,
                            role.accent,
                            tokens.selection == role.accent ? role.on_accent : role.accent,
                            role.state_outline};
  gallery.page("ListRow", "rest,hover,selected,focused selection,disabled", 2 * margin + width,
               2 * margin + 5 * row, [&](auto &) {
                 const std::array states{kit::RowState{true, false, false, false, false},
                                         kit::RowState{true, true, false, false, false},
                                         kit::RowState{true, false, true, false, false},
                                         kit::RowState{true, false, true, true, true},
                                         kit::RowState{}};
                 const std::array names{"Ready", "Hover", "Selected", "Focus", "Disabled"};
                 for (std::size_t i = 0; i < states.size(); ++i)
                   kit::paint_list_row({margin, margin + static_cast<int>(i) * row, width, row},
                                       ink, states[i], {names[i], FL_HELVETICA, FL_NORMAL_SIZE});
               });
  gallery.page("EmptyState", "empty profile list", 2 * margin + width, 2 * margin + 4 * row,
               [&](auto &) {
                 const EditorBounds box{margin, margin, width, 4 * row};
                 kit::paint_control_box(box, ink.fill, role.border);
                 editor::draw_editor_empty_state(
                     box, editor::editor_empty_state(editor::EditorMenuContext::profiles),
                     FL_HELVETICA, FL_NORMAL_SIZE);
               });
  const int track = metric(Metric::scrollbar_track), length = 4 * row;
  const auto scroll_ink = kit::scrollbar_ink();
  gallery.page("Scrollbar", "vertical and horizontal; rest and hover",
               2 * margin + length + 2 * (track + gap), 2 * margin + length + 2 * (track + gap),
               [&](auto &) {
                 for (bool hot : {false, true}) {
                   const int delta = hot ? track + gap : 0;
                   for (bool horizontal : {false, true}) {
                     Fl_Scrollbar bar(margin + (horizontal ? 0 : length + gap + delta),
                                      margin + (horizontal ? length + gap + delta : 0),
                                      horizontal ? length : track, horizontal ? track : length);
                     if (horizontal) bar.type(FL_HORIZONTAL);
                     bar.value(12, 22, 0, 80);
                     const auto geo = kit::scrollbar_geometry(bar, true);
                     expect((horizontal ? geo.thumb.height : geo.thumb.width) ==
                                metric(Metric::scrollbar_thumb),
                            "both scrollbar thumbs use the shared cross-axis metric");
                     kit::paint_scrollbar(scroll_ink, geo, hot);
                   }
                 }
               });
  if (gallery.scale() == 1.0F) {
    Image image(width, row, 1.0F);
    image.draw([&](auto &) {
      kit::paint_list_row({0, 0, width, row}, ink, {true, false, true, false, false},
                          {"Selected", FL_HELVETICA, FL_NORMAL_SIZE});
    });
    const int rail = metric(Metric::accent_rail);
    expect(row == (kit::body() == 12 ? 27 : 32) && rail == (kit::body() == 12 ? 3 : 4) &&
               image.rgb(rail - 1, row / 2) == role.accent &&
               image.rgb(rail, row / 2) == tokens.selection,
           "selected row uses the scaled pitch and exactly the scaled rail width");
  }
}

void menus(const Gallery &gallery, Fl_Window &owner) {
  const int margin = metric(Metric::margin), outline = metric(Metric::outline);
  const int width = kit::scaled(220), pitch = metric(Metric::menu_item);
  const auto ink = kit::menu_ink(EditorRole::toolbar);
  const auto label = [&](const char *value) {
    return kit::MenuLabel{value, FL_HELVETICA, FL_NORMAL_SIZE, &owner};
  };
  expect(pitch == (kit::body() == 12 ? 24 : 28) && kit::menu_item_pitch(FL_NORMAL_SIZE) == pitch,
         "menu item pitch follows the 24 px token at body 12 and scales at body 14");
  for (bool cues : {false, true}) {
    if (cues) kit::show_access_key_cues(owner);
    const bool shown = kit::access_key_cues(&owner) == kit::AccessKeyCues::shown;
#ifdef _WIN32
    expect(shown == cues, "menu specimen uses the requested Windows access-key cue state");
#endif
    const auto suffix = cues ? "-cues" : "-default";
    const auto cue_state = shown ? "cues shown" : "cues hidden";
    gallery.page(std::string("MenuBar") + suffix, cue_state, width + 2 * margin,
                 2 * margin + pitch + outline, [&](auto &) {
                   kit::paint_menu_strip({margin, margin, width, pitch + outline}, ink);
                   int left = margin;
                   for (auto title : {"&File", "&Edit", "&Tools", "&Help"}) {
                     const int w = kit::menu_title_width(label(title));
                     kit::paint_menu_title({left, margin, w, pitch}, ink, label(title), true,
                                           left == margin ? kit::MenuHighlight::current
                                                          : kit::MenuHighlight::none);
                     left += w;
                   }
                 });
    for (bool context : {false, true}) {
      const auto state = std::string("illustrative commands; ") + cue_state +
                         "; rest,highlighted,disabled,check,radio,divider";
      gallery.page(std::string(context ? "ContextMenuSpecimen" : "DropDownMenuSpecimen") + suffix,
                   state, width + 2 * margin, 2 * margin + 5 * pitch + 3 * outline, [&](auto &) {
                     const int y = margin + outline;
                     kit::paint_menu_frame({margin, margin, width, 5 * pitch + 3 * outline}, ink);
                     const auto item = [&](int top, const char *text, kit::MenuRow mark) {
                       kit::paint_menu_row({margin + outline, top, width - 2 * outline, pitch}, ink,
                                           label(text), mark);
                     };
                     item(y, context ? "&Rename" : "&Open",
                          {.shortcut = context ? "F2" : "Ctrl+O", .highlighted = true});
                     item(y + pitch, "&Duplicate", {.shortcut = "Ctrl+D", .enabled = false});
                     item(y + 2 * pitch, "&Remove...", {.shortcut = "Del"});
                     kit::paint_menu_divider(
                         {margin + outline, y + 3 * pitch, width - 2 * outline, outline}, ink);
                     item(y + 3 * pitch + outline, "&Enabled",
                          {.mark = kit::MenuMark::check, .mark_slot = true});
                     item(y + 4 * pitch + outline, "&Compact",
                          {.mark = kit::MenuMark::radio, .mark_slot = true});
                   });
    }
  }
  kit::reset_access_key_cues(owner);
}

void status_and_keys(const Gallery &gallery) {
  const int margin = metric(Metric::margin), gap = metric(Metric::gap_dialog);
  const int pitch = metric(Metric::row_pitch), glyph = metric(Metric::status_glyph);
  const auto tokens = editor::current_editor_tokens();
  gallery.page("StatusText", "success,failure,warning,information", 2 * margin + kit::scaled(148),
               2 * margin + 4 * pitch, [&](auto &) {
                 const std::array names{"Profile saved.", "Save failed.", "Check the profile.",
                                        "LayerD is idle."};
                 const std::array kinds{StatusKind::success, StatusKind::failure,
                                        StatusKind::warning, StatusKind::information};
                 for (std::size_t i = 0; i < kinds.size(); ++i) {
                   const int y = margin + static_cast<int>(i) * pitch;
                   kit::paint_status_glyph(kinds[i], margin, y + (pitch - glyph) / 2);
                   caption(names[i], {margin + glyph + gap, y, kit::scaled(130), pitch},
                           tokens.text, FL_ALIGN_LEFT);
                 }
               });
  using Sep = kit::KeyChipSeparator;
  const std::array chord{kit::KeyChip{"Ctrl"}, kit::KeyChip{"Shift", Sep::plus},
                         kit::KeyChip{"S", Sep::plus}};
  const std::array alternative{kit::KeyChip{"Up"}, kit::KeyChip{"Down", Sep::slash}};
  gallery.page("KeyChipSpecimen", "chord,alternatives", 2 * margin + kit::measure_key_chip(chord),
               2 * margin + 2 * pitch, [&](auto &) {
                 kit::paint_key_chip(margin, margin, chord);
                 kit::paint_key_chip(margin, margin + pitch, alternative);
               });
}

void tooltip(const Gallery &gallery, Fl_Window &owner, Fl_Widget &anchor) {
  owner.show();
  Fl_Tooltip::enable();
  Fl_Tooltip::delay(0);
  Fl_Tooltip::hoverdelay(0);
  Fl_Tooltip::enter_area(
      &anchor, 0, 0, anchor.w(), anchor.h(),
      "Choose a profile from the list. The editor keeps your draft until you save it.");
  Fl::check();
  if (auto *tip = Fl_Tooltip::current_window();
      expect(tip && tip->shown(), "native FLTK tooltip is shown")) {
    expect(tip->w() <= metric(Metric::tooltip_max), "tooltip fits the logical width cap");
    gallery.page("Tooltip", "visible,wrapped", tip->w(), tip->h(),
                 [&](auto &surface) { surface.draw(tip); });
  }
  Fl_Tooltip::current(nullptr);
  owner.hide();
}

Fl_Round_Button *find_raw_mode(Fl_Group &group) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *radio = dynamic_cast<Fl_Round_Button *>(child);
        radio && radio->label() && std::string_view(radio->label()) == "Raw &JSON")
      return radio;
    if (auto *nested = dynamic_cast<Fl_Group *>(child))
      if (auto *radio = find_raw_mode(*nested)) return radio;
  }
  return nullptr;
}

void diagnostics(const Gallery &gallery) {
  namespace runtime = layerc::runtime;
  editor::DaemonStatus status;
  status.socket_missing = true;
  editor::DiagnosticsWindow dialog([&] { return status; });
  dialog.show();
  auto *window = Fl::first_window();
  if (!expect(window && window->label() &&
                  std::string_view(window->label()) == "Runtime diagnostics — LayerE",
              "gallery opens the real Runtime diagnostics dialog"))
    return;
  const auto capture = [&](const char *name, const char *state) {
    Fl::check();
    gallery.page(name, state, window->w(), window->h(),
                 [&](auto &surface) { surface.draw(window); });
  };
  capture("DiagnosticsEmpty", "daemon stopped, no snapshot");
  runtime::RuntimeDiagnostics snapshot;
  auto &session = snapshot.sessions.emplace_back();
  session.profile_id = "gallery";
  session.window = 0x10;
  session.foreground = true;
  snapshot.helpers.emplace_back().quarantined = true;
  status.running = true;
  status.socket_missing = false;
  status.payload_json = runtime::serialize_runtime_diagnostics_json(snapshot);
  dialog.refresh();
  capture("DiagnosticsSummary", "fixture snapshot, quarantined worker");
  if (auto *raw = find_raw_mode(*window);
      expect(raw && raw->active_r(), "fixture enables Raw JSON")) {
    raw->setonly();
    raw->do_callback();
    capture("DiagnosticsRaw", "same snapshot in Raw JSON");
  }
  dialog.hide();
  Fl::check();
}

// The gallery runs at both body sizes and both screen scales. Place the
// real content exactly at its measured minimum, then refit at that width.
void automation_boundary(Fl_Group &page) {
  auto *content = dynamic_cast<kit::DialogContent *>(&page);
  Fl_Choice *view = nullptr;
  for (int i = 0; i < page.children(); ++i) {
    auto *child = page.child(i);
    if (child->label() && std::string_view(child->label()) == "Automation view")
      view = dynamic_cast<Fl_Choice *>(child);
  }
  if (!expect(content && view, "Automation exposes a measurable view")) return;
  using Bounds = std::array<int, 4>;
  std::vector<Bounds> boxes;
  const std::function<void(Fl_Group &)> collect = [&](Fl_Group &group) {
    for (int i = 0; i < group.children(); ++i) {
      auto *child = group.child(i);
      if (!child->visible_r()) continue;
      boxes.push_back({child->x(), child->y(), child->w(), child->h()});
      expect(child->x() >= page.x() && child->x() + child->w() <= page.x() + page.w(),
             "Automation contains each control at its measured minimum");
      if (auto *nested = child->as_group()) collect(*nested);
    }
  };
  for (const int mode : {0, 1, 2, 3}) {
    view->value(mode);
    view->do_callback();
    const int width = content->minimum_width();
    const int height = content->height_for(width);
    page.resize(page.x(), page.y(), width, height);
    boxes.clear();
    collect(page);
    const auto first = boxes;
    page.resize(page.x(), page.y(), width + 1, content->height_for(width + 1));
    page.resize(page.x(), page.y(), width, height);
    boxes.clear();
    collect(page);
    expect(view->value() == mode && !boxes.empty() && first == boxes &&
               width == content->minimum_width() && height == content->height_for(width),
           "Automation refits reproduce the same boundary layout in every view");
  }
}

void production_samples(const Gallery &gallery, const editor::EditorAppearance &appearance) {
  // Open the disposable profile through the normal editor. Its edits never
  // publish or autosave; capture the real widgets, not replicas.
  editor::EditorApp app;
  app.session.set_change_listener({});
  app.session.rescan();
  app.build(editor::AppearanceLoad{appearance, {}});
  if (!expect(app.session.has_document(), "the editor opens the isolated gallery profile")) return;
  auto &window = Access::window(app);
  window.position(20, 20);
  window.show();
  Fl::check();
  gallery.page("MainWindow", "stored profile and three settings slots", window.w(), window.h(),
               [&](auto &surface) { surface.draw(&window); });
  Access::automation(app)->show();
  Fl::check();
  if (auto *tool = Access::automation_window(app);
      expect(tool && tool->shown(), "Automation opens"))
    gallery.page("Automation", "measured Automation window at its opening size", tool->w(),
                 tool->h(), [&](auto &surface) { surface.draw(tool); });
  automation_boundary(*Access::automation(app)->group());
  Access::automation(app)->hide();

  struct PopupCapture {
    const Gallery &gallery;
    Fl_Window &document;
    bool row{};
    bool captured{};
    static void run(void *data) {
      auto &self = *static_cast<PopupCapture *>(data);
      auto *popup = Fl::grab();
      auto *owner = editor::popup_owner();
      if (!popup || !owner) {
        self.document.hide();
        return;
      }
      const auto visible = [&](const char *label, int shortcut) {
        const int i = owner->find_index(label);
        return i >= 0 && owner->menu()[i].active() && owner->menu()[i].shortcut() == shortcut &&
               editor::popup_item_bounds(*owner, i).has_value();
      };
      if (expect(visible("&New profile", FL_CTRL | 'n') &&
                     visible("&Import pack or JSON...", FL_CTRL | 'o') &&
                     (self.row ? visible("R&ename", FL_F + 2) : owner->size() == 3),
                 "tracked Profiles context shows the real shortcuts for its target")) {
        self.gallery.page(self.row ? "ContextMenu" : "EmptyProfileContextMenu",
                          self.row ? "production Profiles commands" : "empty profile space",
                          popup->w(), popup->h(), [&](auto &surface) { surface.draw(popup); });
        self.captured = true;
      }
      const int key = Fl::e_keysym;
      Fl::e_keysym = FL_Escape;
      popup->handle(FL_KEYBOARD);
      Fl::e_keysym = key;
    }
  } popup{gallery, window};
  for (const bool row : {false, true}) {
    popup.row = row;
    popup.captured = false;
    Fl::add_timeout(0, PopupCapture::run, &popup);
    app.show_context_menu(editor::EditorMenuContext::profiles, row, EditorBounds{70, 72, 0, 0});
    Fl::remove_timeout(PopupCapture::run, &popup);
    expect(popup.captured && !Fl::grab(), "production Profiles popup is captured and dismissed");
  }

  Access::show_page(app, Access::panel_tab(app));
  struct ItemPopupCapture {
    const Gallery &gallery;
    Fl_Window &document;
    bool captured{};
    static void run(void *data) {
      auto &self = *static_cast<ItemPopupCapture *>(data);
      auto *popup = Fl::grab();
      auto *owner = editor::popup_owner();
      if (!popup || !owner) {
        self.document.hide();
        return;
      }
      const auto labels = {"&Add...",  "&Edit...",   "Au&tomate...",
                           "Move u&p", "Move &down", "Remo&ve..."};
      // FLTK includes the null terminator in size().
      bool ordered = owner->size() == static_cast<int>(labels.size()) + 1;
      int index = 0;
      for (const char *label : labels) ordered = ordered && owner->find_index(label) == index++;
      if (expect(ordered && owner->menu()[0].active() && owner->menu()[1].active() &&
                     owner->menu()[2].active() && !owner->menu()[3].active() &&
                     !owner->menu()[4].active() && !owner->menu()[5].active(),
                 "a single cooldown offers Add, Edit and Automate but not Move or Remove")) {
        self.gallery.page("PanelItemContextMenu", "production panel item commands", popup->w(),
                          popup->h(), [&](auto &surface) { surface.draw(popup); });
        self.captured = true;
      }
      const int key = Fl::e_keysym;
      Fl::e_keysym = FL_Escape;
      popup->handle(FL_KEYBOARD);
      Fl::e_keysym = key;
    }
  } item_popup{gallery, window};
  if (auto *list = Access::items(app);
      expect(list && list->size() > 0, "the gallery panel lists its items")) {
    list->value(1);
    list->do_callback();
    list->take_focus();
    Fl::add_timeout(0, ItemPopupCapture::run, &item_popup);
    const int key = Fl::e_keysym, state = Fl::e_state;
    Fl::e_keysym = FL_F + 10;
    Fl::e_state = FL_SHIFT;
    list->handle(FL_KEYDOWN);
    Fl::e_keysym = key;
    Fl::e_state = state;
    Fl::remove_timeout(ItemPopupCapture::run, &item_popup);
    expect(item_popup.captured && !Fl::grab(),
           "production panel item popup is captured and dismissed");
  }
  auto *field = Access::bar_height(app);
  if (expect(field && field->visible_r(), "production Bar height is visible")) {
    field->take_focus();
    const auto before = app.session.document().profile().panels.front().bar.height;
    field->value("0");
    field->do_callback();
    const auto description = editor::accessibility::accessible_description(*field);
    auto &group = *field->parent();
    const auto reason = std::to_string(layerc::core::min_bar_height) + "–" +
                        std::to_string(layerc::core::max_bar_height) + " px.";
    const Fl_Widget *line = nullptr;
    for (int i = 0; i < group.children(); ++i) {
      const auto *child = group.child(i);
      if (child->visible_r() && child->label() && child->label() == reason) line = child;
    }
    if (expect(line && line->x() == field->x() && line->y() == field->y() + field->h() &&
                   description.ends_with(reason) && std::string_view(field->value()) == "0" &&
                   app.session.document().profile().panels.front().bar.height == before &&
                   std::string_view(Access::status(app)->value())
                       .starts_with("Not autosaved — finish the invalid field."),
               "production invalid number keeps its buffer and shows an accessible reason below")) {
      const int top = field->y() - FL_NORMAL_SIZE - metric(Metric::outline);
      const int pad = metric(Metric::gap_dialog);
      const int height = line->y() + line->h() - top;
      gallery.page("NumberFieldRefusal", "production invalid Bar height and associated reason",
                   field->w() + 2 * pad, height + 2 * pad, [&](auto &surface) {
                     surface.draw(&group, group.x() - field->x() + pad, group.y() - top + pad);
                     // The neighboring labels are outside this specimen. Mask the margin
                     // after FLTK draws; a clip set before its surface translation moves.
                     const auto ground = kit::fl_of(editor::current_editor_tokens().background);
                     fl_rectf(0, pad + height, field->w() + 2 * pad, pad, ground);
                   });
    }
    field->value(std::to_string(before).c_str());
    field->do_callback();
    expect(!line || !line->visible(), "correcting the number hides its reason");
  }
  // The Profile group with everything that can narrow its match.
  const auto match_page = [&](const char *name, const char *state) {
    Fl::check();
    auto *group = Access::profile_tab(app);
    gallery.page(name, state, group->w(), group->h(), [&](auto &surface) { surface.draw(group); });
  };
  const bool advanced = app.advanced_shown();
  if (expect(!app.session.edit([](auto &profile) {
        profile.game.executable_name = "Foo.exe";
        profile.game.executable_path = "D:\\Steam\\steamapps\\common\\Foo\\Foo.exe";
        profile.game.executable_path_contains = "steamapps/common/Foo";
      }),
             "the gallery profile takes a folder and an exact path")) {
    app.refresh();
    app.set_advanced_shown(false);
    match_page("ProfileMatchBasic", "stored exact path and the folder note in the basic view");
    app.set_advanced_shown(true);
    match_page("ProfileMatchAdvanced", "Folder contains beside the window fields, exact path kept");
    auto *folder = Access::folder(app);
    folder->value("steamapps/../Foo");
    folder->do_callback();
    auto *application = Access::application(app);
    application->value("Bar.exe");
    application->do_callback();
    match_page("ProfileMatchRefusal", "both matcher fields refused with their reasons below");
    application->value("Foo.exe");
    folder->value("steamapps/common/Foo");
    folder->do_callback();
    expect(!Access::pending(app), "the corrected matcher fields are accepted");
    app.command(editor::EditorCommand::undo);
    app.set_advanced_shown(advanced);
  }
  window.hide();

  struct ColorCapture {
    const Gallery &gallery;
    std::uint32_t swatch;
    bool captured{}, picker_captured{};

    static Fl_Widget *labeled(Fl_Group &group, std::string_view name) {
      for (int i = 0; i < group.children(); ++i) {
        auto *child = group.child(i);
        const auto *buddy = editor::accessibility::accessible_label(*child);
        const auto *label = buddy ? buddy->label() : child->label();
        if (label && name == label && !dynamic_cast<Fl_Box *>(child)) return child;
        if (auto *nested = child->as_group())
          if (auto *match = labeled(*nested, name)) return match;
      }
      return nullptr;
    }

    static void picker(void *data) {
      auto &self = *static_cast<ColorCapture *>(data);
      auto *dialog = Fl::modal();
      if (!dialog || !dialog->label() ||
          std::string_view(dialog->label()) != "Choose color — LayerE")
        return;
      struct Close {
        Fl_Window &window;
        ~Close() { window.hide(); }
      } close{*dialog};
      auto *hex = dynamic_cast<Fl_Input *>(labeled(*dialog, "He&x"));
      if (!expect(hex != nullptr, "production picker exposes its Hex field")) return;
      hex->value("#50BAC8");
      hex->do_callback();
      self.gallery.page("ColorPicker", "production panel picker, samples and advisory contrast",
                        dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog); });
      hex->value("#50B");
      hex->do_callback();
      self.gallery.page("ColorPickerRefusal", "invalid Hex retains the candidate and disables OK",
                        dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog); });
      self.picker_captured = true;
    }
    static void run(void *data) {
      auto &self = *static_cast<ColorCapture *>(data);
      auto *dialog = Fl::modal();
      if (!dialog) return;
      struct Close {
        Fl_Window &window;
        ~Close() { window.hide(); }
      } close{*dialog};
      auto *button = dynamic_cast<kit::ColorButton *>(labeled(*dialog, "Choose Fill..."));
      auto *fill = dynamic_cast<Fl_Input *>(labeled(*dialog, "Fill #RRGGBB"));
      auto *ok = dynamic_cast<Fl_Button *>(labeled(*dialog, "OK"));
      if (!expect(button && fill && ok, "production panel color controls are present")) return;
      const auto ink = kit::control_ink(EditorRole::button, kit::rgb_of(button->color()));
      if (!expect(button->swatch() == self.swatch && self.swatch != ink.accent,
                  "production color button shows its profile swatch, not the accent"))
        return;
      self.gallery.page("PanelColorButtons", "production chooser buttons and authored swatches",
                        dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog); });
      self.captured = true;
      Fl::add_timeout(0, picker, &self);
      button->do_callback();
      Fl::remove_timeout(picker, &self);
      fill->value("#50B");
      fill->do_callback();
      ok->do_callback();
      if (expect(dialog->shown(), "invalid panel color does not close its dialog"))
        self.gallery.page("PanelColorRefusal", "invalid Fill, focused field and visible refusal",
                          dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog); });
    }
  };
  const auto tokens = editor::current_editor_tokens();
  const auto swatch = tokens.yes != tokens.accent ? tokens.yes : tokens.input;
  ColorCapture color{gallery, swatch};
  window.show();
  Fl::check();
  Fl::add_timeout(0, ColorCapture::run, &color);
  const auto result = editor::edit_panel_colors(
      window, {{swatch, tokens.input, tokens.border, tokens.text}}, "panel gallery", true);
  Fl::remove_timeout(ColorCapture::run, &color);
  expect(color.captured && color.picker_captured && !result,
         "production Panel colors and its picker are captured without changing the profile");
  window.hide();
}

// Below scale 1 a line still covers a pixel, inside its box on every side.
void outlines_at_90_percent() {
  Fl::screen_scale(0, 0.9F);
  constexpr float scale = 0.9F;
  constexpr std::uint32_t ground = 0x102030U, fill = 0x405060U, line = 0xE0A15AU;
  const auto device = [](const int logical) {
    return static_cast<int>(static_cast<float>(logical) * scale + 0.001F);
  };
  bool boxes = true, rects = true, lines = true, units = true;
  // Ten offsets cover every rounding of 0.9.
  for (int offset = 0; offset < 10; ++offset) {
    const EditorBounds box{10 + offset, 10 + offset, 60 + offset, 26};
    // Drivers round differently: an outline belongs on the edge pixels of a
    // fill of the same rectangle.
    Image filled(100, 100, scale);
    filled.draw([&](Fl_Image_Surface &) {
      fl_color(kit::fl_of(ground));
      fl_rectf(0, 0, 100, 100);
      fl_color(kit::fl_of(line));
      fl_rectf(box.x, box.y, box.width, box.height);
    });
    int left = 90, top = 90, right = -1, bottom = -1;
    for (int y = 0; y < 90; ++y)
      for (int x = 0; x < 90; ++x)
        if (filled.rgb(x, y) == line) {
          left = std::min(left, x);
          top = std::min(top, y);
          right = std::max(right, x);
          bottom = std::max(bottom, y);
        }
    if (!expect(right > left && bottom > top, "the reference fill is drawn at 90 %")) return;
    const auto framed = [&](const auto &paint) {
      Image image(100, 100, scale);
      image.draw([&](Fl_Image_Surface &) {
        fl_color(kit::fl_of(ground));
        fl_rectf(0, 0, 100, 100);
        paint();
      });
      const int middle_x = (left + right) / 2, middle_y = (top + bottom) / 2;
      return image.rgb(left, middle_y) == line && image.rgb(right, middle_y) == line &&
             image.rgb(middle_x, top) == line && image.rgb(middle_x, bottom) == line &&
             image.rgb(left - 1, middle_y) == ground && image.rgb(right + 1, middle_y) == ground &&
             image.rgb(middle_x, top - 1) == ground && image.rgb(middle_x, bottom + 1) == ground;
    };
    boxes = framed([&] { kit::paint_control_box(box, fill, line); }) && boxes;
    rects = framed([&] {
              fl_rectf(box.x, box.y, box.width, box.height, kit::fl_of(fill));
              kit::paint_rect(box, line);
            }) &&
            rects;
    Image image(100, 100, scale);
    image.draw([&](Fl_Image_Surface &) {
      fl_color(kit::fl_of(ground));
      fl_rectf(0, 0, 100, 100);
      kit::paint_rule({10, 10 + offset, 70, 1}, line);
      kit::paint_rule({10 + offset, 40, 1, 40}, line, true);
    });
    int across = 0, down = 0;
    for (int at = 0; at < 34; ++at) {
      across += image.rgb(device(45), at) == line;
      down += image.rgb(at, device(60)) == line;
    }
    lines = across == 1 && down == 1 && lines;
    // A unit may cover no pixel; its rectangle must not spill across the image.
    Image unit(100, 100, scale);
    unit.draw([&](Fl_Image_Surface &) {
      fl_color(kit::fl_of(ground));
      fl_rectf(0, 0, 100, 100);
      kit::paint_rect({20 + offset, 20 + offset, 1, 1}, line);
    });
    int inked = 0;
    for (int y = 0; y < 90; ++y)
      for (int x = 0; x < 90; ++x) inked += unit.rgb(x, y) != ground;
    units = inked <= 4 && units;
  }
  expect(boxes, "control outlines keep all four edges inside the box at 90 %");
  expect(rects, "a painted rectangle keeps all four edges on its fill at 90 %");
  expect(lines, "straight lines stay one pixel wide at 90 %");
  expect(units, "a one-unit rectangle stays that small at 90 %");
}

void gallery_contracts() {
  const layerc::test::EditorTestEnvironment isolated("layerc-fltk-kit-gallery",
                                                     layerc::test::EditorTestScope::widget);
  layerc::test::require_fltk_editor_window();
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "gallery.exe";
  const auto path = layerc::platform::profile_directory() / "gallery.json";
  if (!expect(
          layerc::platform::write_profile_file(path, layerc::core::serialize_profile_json(profile))
              .ok(),
          "seed the isolated gallery profile"))
    return;
  fl_open_display();
  editor::install_editor_style();
  const auto directory = output_directory();
  std::ofstream index;
  if (!directory.empty()) {
    index.open(directory / "index.tsv");
    if (!expect(index.good(), "gallery output directory is writable")) return;
    index << "component\ttheme\tbody_px\tscale_percent\tstates\tfile\n";
  }
  Fl_Window context(280, 85, "Kit gallery tooltip target");
  Fl_Box anchor(8, 8, 180, 40, "Profiles");
  context.end();
  kit::set_access_key_cue_query_for_test([]() noexcept { return false; });
  outlines_at_90_percent();
  for (const int body : {12, 14}) {
    FL_NORMAL_SIZE = body;
    kit::set_body(body);
    for (const int percent : {100, 130}) {
      // FLTK may wait for an expose when scaling a mapped native window.
      // All of our windows (including the real tooltip) are hidden here.
      Fl::screen_scale(0, static_cast<float>(percent) / 100.0F);
      const auto sample = [&](EditorTheme theme, std::string_view name, bool contrast) {
#ifdef _WIN32
        layerc::platform::set_native_high_contrast_override(contrast);
#else
        (void)contrast;
#endif
        editor::EditorAppearance appearance;
        appearance.theme = theme;
        editor::apply_editor_appearance(appearance, context);
        const Gallery gallery(directory, index, body, percent, name);
        controls(gallery);
        lists(gallery);
        menus(gallery, context);
        status_and_keys(gallery);
        tooltip(gallery, context, anchor);
        dialog_and_preview(gallery, context, appearance);
        diagnostics(gallery);
        production_samples(gallery, appearance);
      };
      sample(EditorTheme::dark, "slate", false);
      sample(EditorTheme::copper, "copper", false);
      sample(EditorTheme::system, "system", false);
#ifdef _WIN32
      sample(EditorTheme::system, "contrast", true);
#endif
    }
  }
  if (!directory.empty()) {
    index.close();
    expect(index.good(), "write gallery index");
  }
}

} // namespace layerc::test::gallery

int main() {
  using layerc::test::gallery::gallery_contracts;
#ifdef _WIN32
  layerc::test::disable_ime_off_input_desktop();
#endif
  return layerc::test::run({LAYERC_TEST_CASE(gallery_contracts)});
}
