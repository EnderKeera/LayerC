// A native, offscreen specimen from the same painters the editor uses.
// LAYERC_KIT_GALLERY_DIR optionally saves the rendered device pixels.
#include "appearance_window.hpp"
#include "accessible_widgets.hpp"
#include "diagnostics_window.hpp"
#include "editor_app.hpp"
#include "editor_file_chooser.hpp"
#include "platform/window_chrome.hpp"
#include "editor_menus.hpp"
#include "editor_popup.hpp"
#include "editor_test_environment.hpp"
#include "editor_tools.hpp"
#include "linux_editor_test_access.hpp"
#include "panel_item_dialog.hpp"
#include "prompt_dialog.hpp"
#include <FL/Fl_Input.H>
#include "binding_capture.hpp"
#include "hid_binding_dialog.hpp"
#include "cooldown_groups_window.hpp"
#include "export_selection_window.hpp"
#include "import_review.hpp"
#include "profile_edit.hpp"
#include "shortcuts_window.hpp"
#include "tasks_window.hpp"
#ifndef _WIN32
#include "calibration_window.hpp"
#endif
#include "layerc/core/profile.hpp"
#include "layerc/platform/text.hpp"
#include "layerc/platform/profile_store.hpp"
#include "kit/access_keys.hpp"
#include "kit/check_box.hpp"
#include "kit/color_button.hpp"
#include "kit/key_chip.hpp"
#include "kit/list_browser.hpp"
#include "kit/menus.hpp"
#include "kit/number_field.hpp"
#include "kit/scrollbar.hpp"
#include "kit/status.hpp"
#ifdef _WIN32
#include "layerc/platform/native_theme.hpp"
#include "platform/services.hpp"
#include "layerc/platform/window_query.hpp"
#include "platform/win32/window_chrome.hpp"
#include "platform/win32/window_settings.hpp"
#endif

#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Round_Button.H>
#include <FL/Fl_Scrollbar.H>
#include <FL/Fl_Tooltip.H>
#include <FL/fl_draw.H>
#include <FL/platform.H>
#include <miniz.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace editor = layerc::editor;
namespace kit = editor::kit;
using editor::EditorBounds;
using editor::EditorRole;
using editor::EditorTheme;
using editor::StatusKind;
using kit::Metric;
using kit::metric;
using Access = editor::EditorAppTestAccess;
using layerc::test::expect;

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

class Image {
public:
  Image(int width, int height, float scale)
      : surface_(width, height, 1), width_(width), height_(height), scale_(scale) {}

  template<class Draw> void draw(Draw paint) {
    Fl_Surface_Device::push_current(&surface_);
    paint(surface_);
    Fl_Surface_Device::pop_current();
    pixels_.reset(surface_.image());
    expect(pixels_ && pixels_->d() == 3 &&
               pixels_->data_w() == int(static_cast<float>(width_) * scale_) &&
               pixels_->data_h() == int(static_cast<float>(height_) * scale_),
           "gallery surface contains RGB device pixels at the requested scale");
  }

  std::uint32_t rgb(int x, int y) const {
    if (!pixels_ || x < 0 || y < 0 || x >= pixels_->data_w() || y >= pixels_->data_h())
      return 0x1000000U;
    const auto *p = pixels_->array + y * stride() + x * 3;
    return (static_cast<std::uint32_t>(p[0]) << 16U) |
           (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }

  bool save(const std::filesystem::path &file) const {
    if (!pixels_ || pixels_->d() != 3) return false;
    const int width = pixels_->data_w(), height = pixels_->data_h(), row = width * 3;
    std::vector<unsigned char> tight;
    const unsigned char *data = pixels_->array;
    if (stride() != row) {
      tight.reserve(static_cast<std::size_t>(row) * static_cast<std::size_t>(height));
      for (int y = 0; y < height; ++y)
        tight.insert(tight.end(), data + y * stride(), data + y * stride() + row);
      data = tight.data();
    }
    std::size_t size{};
    const std::unique_ptr<void, decltype(&mz_free)> png(
        tdefl_write_image_to_png_file_in_memory(data, width, height, 3, &size), mz_free);
    if (!png) return false;
    std::ofstream stream(file, std::ios::binary);
    stream.write(static_cast<const char *>(png.get()), static_cast<std::streamsize>(size));
    return stream.good();
  }

private:
  int stride() const { return pixels_->ld() ? pixels_->ld() : pixels_->data_w() * pixels_->d(); }
  Fl_Image_Surface surface_;
  int width_, height_;
  float scale_;
  std::unique_ptr<Fl_RGB_Image> pixels_;
};

class Gallery {
public:
  Gallery(const std::filesystem::path &directory, std::ostream &index, int body, int percent,
          std::string_view theme)
      : dir_(directory), index_(index), body_(body), percent_(percent), theme_(theme),
        scale_(static_cast<float>(percent) / 100.0F) {}

  template<class Draw> void page(std::string_view name, std::string_view states, int width,
                                 int height, Draw paint) const {
    // FLTK sizes the X11 surface pixmap by truncating extent * scale but reads
    // it back through a floor with a 0.001 epsilon. Where the two disagree
    // (710 px at 130%), XGetImage fails and image() returns null, so widen
    // that extent by one logical pixel; every other page keeps its size.
    const auto agree = [this](int extent) {
      const float device = static_cast<float>(extent) * scale_;
      return static_cast<int>(device) == static_cast<int>(device + 0.001F) ? extent : extent + 1;
    };
    width = agree(width);
    height = agree(height);
    Image image(width, height, scale_);
    image.draw([&](Fl_Image_Surface &surface) {
      fl_rectf(0, 0, width, height, kit::fl_of(editor::current_editor_tokens().background));
      paint(surface);
    });
    if (dir_.empty()) return;
    const auto filename = std::string(name) + '-' + std::string(theme_) + '-' +
                          std::to_string(body_) + '-' + std::to_string(percent_) + ".png";
    if (expect(image.save(dir_ / filename), "write gallery PNG " + filename))
      index_ << name << '\t' << theme_ << '\t' << body_ << '\t' << percent_
             << '\t' << states << '\t' << filename << '\n';
  }

  float scale() const { return scale_; }

private:
  const std::filesystem::path &dir_;
  std::ostream &index_;
  int body_, percent_;
  std::string_view theme_;
  float scale_;
};

void caption(const char *text, const EditorBounds &box, std::uint32_t color, Fl_Align align) {
  fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
  fl_color(kit::fl_of(color));
  fl_draw(text, box.x, box.y, box.width, box.height, align | FL_ALIGN_CLIP);
}

struct Sample {
  const char *label;
  kit::ControlState state;
};
constexpr std::array buttons{Sample{"Rest", {}}, Sample{"Hover", {.hot = true}},
  Sample{"Pressed", {.pressed = true}}, Sample{"Focus", {.focused = true}},
  Sample{"Disabled", {.enabled = false}}};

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
        caption(sample.label, box, !state.enabled ? ink.disabled : primary ? ink.on_accent : ink.text,
                FL_ALIGN_CENTER);
      }
    }
  });
  gallery.page("Edit", "rest,focus,disabled", 2 * margin + column, 2 * margin + 3 * pitch,
               [&](auto &) {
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
    const std::array samples{buttons[0], buttons[1], Sample{"Open", {.open = true}}, buttons[3], buttons[4]};
    for (std::size_t i = 0; i < samples.size(); ++i) {
      const auto &sample = samples[i];
      Fl_Label label{};
      label.value = sample.label;
      label.font = FL_HELVETICA;
      label.size = FL_NORMAL_SIZE;
      label.type = FL_NORMAL_LABEL;
      kit::paint_dropdown({margin, margin + static_cast<int>(i) * pitch, column, combo},
                          sample.state, field, label);
    }
  });
  gallery.page("NumberField", "isolated control: valid,focused,disabled", 2 * margin + column,
               2 * margin + 3 * pitch, [&](Fl_Image_Surface &surface) {
    Fl_Window host(column + 2 * margin, 3 * pitch + margin);
    const kit::NumberFieldDomain domain{1, 86400000, 100, 0, true};
    kit::NumberField value(margin, margin, column, nullptr, domain, "Duration in seconds");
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
      const std::array states{kit::CheckState{}, kit::CheckState{.checked = true},
        kit::CheckState{.hot = true}, kit::CheckState{.checked = true, .pressed = true},
        kit::CheckState{.checked = true, .focused = true}, kit::CheckState{.checked = true, .enabled = false}};
      const std::array names{"Unchecked", "Checked", "Hover", "Pressed", "Focus", "Disabled"};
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
  gallery.page("ColorButton", "painter specimen: rest,hover,pressed,focus,disabled", 2 * margin + 2 * column,
               2 * margin + 5 * pitch, [&](auto &) {
    for (std::size_t i = 0; i < buttons.size(); ++i) {
      const auto &sample = buttons[i];
      const EditorBounds box{margin, margin + static_cast<int>(i) * pitch, 2 * column, height};
      kit::paint_button(box, sample.state, ink);
      const auto swatch = kit::paint_color_swatch(box, editor::current_editor_tokens().yes, sample.state.enabled, ink);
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
  const auto selected_text = editor::editor_style_contrast_palette() ? role.on_accent
      : editor::current_editor_style_appearance().theme == EditorTheme::system
          ? kit::rgb_of(fl_contrast(kit::fl_of(role.text), kit::fl_of(tokens.selection))) : role.text;
  const kit::ListRowInk ink{role.fill, role.text, kit::painted_neutral_hover_fill(role),
    tokens.selection, selected_text,
    role.disabled, role.accent, tokens.selection == role.accent ? role.on_accent : role.accent,
    role.state_outline};
  gallery.page("ListRow", "rest,hover,selected,focused selection,disabled", 2 * margin + width,
               2 * margin + 5 * row, [&](auto &) {
    const std::array states{kit::RowState{true, false, false, false, false},
      kit::RowState{true, true, false, false, false}, kit::RowState{true, false, true, false, false},
      kit::RowState{true, false, true, true, true}, kit::RowState{}};
    const std::array names{"Ready", "Hover", "Selected", "Focus", "Disabled"};
    for (std::size_t i = 0; i < states.size(); ++i)
      kit::paint_list_row({margin, margin + static_cast<int>(i) * row, width, row}, ink, states[i],
                          {names[i], FL_HELVETICA, FL_NORMAL_SIZE});
  });
  gallery.page("EmptyState", "empty profile list", 2 * margin + width, 2 * margin + 4 * row, [&](auto &) {
    const EditorBounds box{margin, margin, width, 4 * row};
    kit::paint_control_box(box, ink.fill, role.border);
    editor::draw_editor_empty_state(box, editor::editor_empty_state(editor::EditorMenuContext::profiles),
                                   FL_HELVETICA, FL_NORMAL_SIZE);
  });
  const int track = metric(Metric::scrollbar_track), length = 4 * row;
  const auto scroll_ink = kit::scrollbar_ink();
  gallery.page("Scrollbar", "vertical and horizontal; rest and hover", 2 * margin + length + 2 * (track + gap),
               2 * margin + length + 2 * (track + gap), [&](auto &) {
    for (bool hot : {false, true}) {
      const int delta = hot ? track + gap : 0;
      for (bool horizontal : {false, true}) {
        Fl_Scrollbar bar(margin + (horizontal ? 0 : length + gap + delta),
                         margin + (horizontal ? length + gap + delta : 0),
                         horizontal ? length : track, horizontal ? track : length);
        if (horizontal) bar.type(FL_HORIZONTAL);
        bar.value(12, 22, 0, 80);
        const auto geo = kit::scrollbar_geometry(bar, true);
        expect((horizontal ? geo.thumb.height : geo.thumb.width) == metric(Metric::scrollbar_thumb),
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
               image.rgb(rail - 1, row / 2) == role.accent && image.rgb(rail, row / 2) == tokens.selection,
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
      for (auto title : {"&File", "&Edit", "&View", "&Tools", "&Help"}) {
        const int w = kit::menu_title_width(label(title));
        kit::paint_menu_title({left, margin, w, pitch}, ink, label(title), true, left == margin);
        left += w;
      }
    });
    for (bool context : {false, true}) {
      const auto state = std::string("illustrative commands; ") + cue_state + "; rest,highlighted,disabled,check,radio,divider";
      gallery.page(std::string(context ? "ContextMenuSpecimen" : "DropDownMenuSpecimen") + suffix, state,
                   width + 2 * margin, 2 * margin + 5 * pitch + 3 * outline, [&](auto &) {
        const int y = margin + outline;
        kit::paint_menu_frame({margin, margin, width, 5 * pitch + 3 * outline}, ink);
        const auto item = [&](int top, const char *text, kit::MenuRow mark) {
          kit::paint_menu_row({margin + outline, top, width - 2 * outline, pitch}, ink, label(text), mark);
        };
        item(y, context ? "&Rename" : "&Open", {.shortcut = context ? "F2" : "Ctrl+O", .highlighted = true});
        item(y + pitch, "&Duplicate", {.shortcut = "Ctrl+D", .enabled = false});
        item(y + 2 * pitch, "&Remove...", {.shortcut = "Del"});
        kit::paint_menu_divider({margin + outline, y + 3 * pitch, width - 2 * outline, outline}, ink);
        item(y + 3 * pitch + outline, "&Enabled", {.mark = kit::MenuMark::check, .mark_slot = true});
        item(y + 4 * pitch + outline, "&Compact", {.mark = kit::MenuMark::radio, .mark_slot = true});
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
    const std::array names{"Profile saved.", "Save failed.", "Check the profile.", "LayerD is idle."};
    const std::array kinds{StatusKind::success, StatusKind::failure, StatusKind::warning, StatusKind::information};
    for (std::size_t i = 0; i < kinds.size(); ++i) {
      const int y = margin + static_cast<int>(i) * pitch;
      kit::paint_status_glyph(kinds[i], margin, y + (pitch - glyph) / 2);
      caption(names[i], {margin + glyph + gap, y, kit::scaled(130), pitch}, tokens.text, FL_ALIGN_LEFT);
    }
  });
  using Sep = kit::KeyChipSeparator;
  const std::array chord{kit::KeyChip{"Ctrl"}, kit::KeyChip{"Shift", Sep::plus}, kit::KeyChip{"S", Sep::plus}};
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
  Fl_Tooltip::enter_area(&anchor, 0, 0, anchor.w(), anchor.h(),
                         "Choose a profile from the list. The editor keeps your draft until you save it.");
  Fl::check();
  if (auto *tip = Fl_Tooltip::current_window(); expect(tip && tip->shown(), "native FLTK tooltip is shown")) {
    expect(tip->w() <= metric(Metric::tooltip_max), "tooltip fits the logical width cap");
    gallery.page("Tooltip", "visible,wrapped", tip->w(), tip->h(), [&](auto &surface) { surface.draw(tip); });
  }
  Fl_Tooltip::current(nullptr);
  owner.hide();
}

Fl_Round_Button *find_raw_mode(Fl_Group &group) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    if (auto *radio = dynamic_cast<Fl_Round_Button *>(child); radio && radio->label() &&
        std::string_view(radio->label()) == "Raw &JSON") return radio;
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
  if (!expect(window && window->label() && std::string_view(window->label()) == "Runtime diagnostics — LayerE",
              "gallery opens the real Runtime diagnostics dialog")) return;
  const auto capture = [&](const char *name, const char *state) {
    Fl::check();
    gallery.page(name, state, window->w(), window->h(), [&](auto &surface) { surface.draw(window); });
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
  if (auto *raw = find_raw_mode(*window); expect(raw && raw->active_r(), "fixture enables Raw JSON")) {
    raw->setonly();
    raw->do_callback();
    capture("DiagnosticsRaw", "same snapshot in Raw JSON");
  }
  dialog.hide();
  Fl::check();
}

struct GalleryHidCapture final : editor::HidBindingCapture {
  [[nodiscard]] std::vector<std::string> scan(const bool) override {
    return {"Fixture HID device"};
  }
  [[nodiscard]] std::optional<std::string> start(const std::size_t, Update next) override {
    layerc::core::HidControlBinding binding;
    binding.device.vendor_id = 1;
    binding.device.product_id = 2;
    binding.device.usage_page = 1;
    binding.device.usage = 4;
    binding.device.descriptor_hash.assign(64, 'a');
    binding.usage_page = 1;
    binding.usage = 0x30;
    binding.activation = layerc::core::HidActivationMode::axis_positive;
    binding.threshold = 0.55;
    binding.hysteresis = 0.1;
    next({false, binding, "Captured fixture axis."});
    return std::nullopt;
  }
  void stop() noexcept override {}
  [[nodiscard]] std::optional<std::string> assign_slot(const layerc::core::HidDeviceSelector &,
                                                       const bool) override {
    return std::nullopt;
  }
};

void dialog_and_preview(const Gallery &gallery, Fl_Window &owner, const editor::EditorAppearance &appearance) {
  struct Capture {
    const Gallery &gallery;
    const char *name, *states;
    bool captured{};
    const char *action{};
    const char *prepare{};
    static Fl_Button *button(Fl_Group &group, std::string_view label) {
      for (int i = 0; i < group.children(); ++i) {
        auto *child = group.child(i);
        if (auto *candidate = dynamic_cast<Fl_Button *>(child);
            candidate && candidate->label() && candidate->label() == label)
          return candidate;
        if (auto *nested = child->as_group())
          if (auto *match = button(*nested, label)) return match;
      }
      return nullptr;
    }
    static void modal(void *data) {
      auto &self = *static_cast<Capture *>(data);
      if (auto *dialog = Fl::modal()) {
        struct Close { Fl_Window &window; ~Close() { window.hide(); } } close{*dialog};
        if (self.prepare) {
          auto *first = button(*dialog, self.prepare);
          if (!expect(first && first->active_r(), "gallery dialog has its preparation action"))
            return;
          first->do_callback();
        }
        if (self.action) {
          auto *action = button(*dialog, self.action);
          if (!expect(action && action->active_r(), "gallery dialog has its review action")) return;
          action->do_callback();
        }
        self.gallery.page(self.name, self.states, dialog->w(), dialog->h(),
                          [&](auto &surface) { surface.draw(dialog); });
        self.captured = true;
      }
    }
  } capture{gallery, "AppearanceRoles", "six role parts,theme and accent"};
  Fl::add_timeout(0, Capture::modal, &capture);
  (void)editor::edit_editor_appearance(appearance, owner, nullptr, nullptr);
  Fl::remove_timeout(Capture::modal, &capture);
  expect(capture.captured, "gallery captured the real Appearance role editor");
  Capture failure{gallery, "AppearanceFailure", "a failed save kept the dialog open", false, "Save appearance"};
  Fl::add_timeout(0, Capture::modal, &failure);
  (void)editor::edit_editor_appearance(
      appearance, owner, nullptr, nullptr, nullptr,
      [](const editor::EditorAppearance &) -> std::optional<std::string> {
        return std::string{"Could not save the appearance (gallery fixture)."};
      });
  Fl::remove_timeout(Capture::modal, &failure);
  expect(failure.captured, "gallery captured the real Appearance save failure");
  Capture shortcuts{gallery, "ShortcutsDialog", "production grouped key chips"};
  Fl::add_timeout(0, Capture::modal, &shortcuts);
  editor::show_shortcuts_dialog(owner);
  Fl::remove_timeout(Capture::modal, &shortcuts);
  expect(shortcuts.captured, "gallery captured the real Keyboard shortcuts dialog");
  Capture about{gallery, "About", "production About with build details action"};
  Fl::add_timeout(0, Capture::modal, &about);
  editor::show_about_dialog(owner, "LayerD offline", "Accessibility fixture");
  Fl::remove_timeout(Capture::modal, &about);
  expect(about.captured, "gallery captured the real About dialog");
  {
    Capture confirm{gallery, "PromptConfirm", "Unsaved changes: Save primary, Discard, Cancel"};
    Fl::add_timeout(0, Capture::modal, &confirm);
    editor::PromptRequest request;
    request.owner = &owner;
    request.title = "Unsaved changes";
    request.text = "This profile has unsaved changes.";
    request.buttons = {"Save", "Discard", "Cancel"};
    (void)editor::run_prompt(request);
    Fl::remove_timeout(Capture::modal, &confirm);
    expect(confirm.captured, "gallery captured the shared confirmation prompt");
    Capture input{gallery, "PromptInput", "Save profile as with its focused name input"};
    Fl::add_timeout(0, Capture::modal, &input);
    request.title = "Save profile as";
    request.text = "Save the open profile, with its modules, as a new profile named:";
    request.buttons = {"OK", "Cancel"};
    request.input = "Gallery profile (copy)";
    (void)editor::run_prompt(request);
    Fl::remove_timeout(Capture::modal, &input);
    expect(input.captured, "gallery captured the shared input prompt");
  }
  GalleryHidCapture hid_capture;
  Capture hid_binding{gallery, "HidBinding", "fixture device captured, save ready", false,
                      "Capture"};
  Fl::add_timeout(0, Capture::modal, &hid_binding);
  (void)editor::capture_hid_binding(hid_capture, appearance, &owner,
                                     [](const auto &, bool) { return std::nullopt; });
  Fl::remove_timeout(Capture::modal, &hid_binding);
  expect(hid_binding.captured, "gallery captured the real HID binding dialog");
  Capture hid_failure{gallery, "HidBindingFailure", "a refused save kept the dialog open", false,
                      "Use binding", "Capture"};
  Fl::add_timeout(0, Capture::modal, &hid_failure);
  (void)editor::capture_hid_binding(hid_capture, appearance, &owner,
                                     [](const auto &, bool) {
                                       return std::optional<std::string>{
                                           "This slot belongs to another device. Choose a "
                                           "different slot."};
                                     });
  Fl::remove_timeout(Capture::modal, &hid_failure);
  expect(hid_failure.captured, "gallery captured the real HID binding refusal");
  {
    layerc::core::GameProfile profile;
    layerc::core::CooldownDefinition cooldown;
    cooldown.id = "gallery-cooldown";
    cooldown.name = "Gallery cooldown";
    // The preview presents through CooldownEngine, which needs a valid
    // definition, like a validated profile's.
    cooldown.duration = layerc::core::Milliseconds{5000};
    profile.cooldowns.push_back(cooldown);
    // Panel item previews are still there: force motion off.
    editor::set_preview_motion_override_for_testing(false);
    Capture item_add{gallery, "PanelItemAdd", "add overlay item, live preview"};
    layerc::core::Panel add_panel;
    auto add_dialog = std::make_unique<editor::PanelItemDialog>(
        profile, std::nullopt, std::nullopt,
        [](const auto &) { return std::optional<std::string>{}; }, &owner,
        "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row", add_panel);
    Fl::add_timeout(0, Capture::modal, &item_add);
    add_dialog->show();
    while (add_dialog->shown() && !item_add.captured) Fl::wait();
    Fl::remove_timeout(Capture::modal, &item_add);
    add_dialog->hide();
    expect(item_add.captured, "gallery captured the real Add overlay item dialog");
    layerc::core::OverlayItem current;
    current.content = layerc::core::CooldownItem{"gallery-cooldown"};
    Capture item_edit{gallery, "PanelItemEdit", "edit overlay item, live preview"};
    layerc::core::Panel edit_panel;
    edit_panel.items = std::vector<layerc::core::OverlayItem>{current};
    auto edit_dialog = std::make_unique<editor::PanelItemDialog>(
        profile, std::nullopt, current,
        [](const auto &) { return std::optional<std::string>{}; }, &owner,
        "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row", edit_panel);
    Fl::add_timeout(0, Capture::modal, &item_edit);
    edit_dialog->show();
    while (edit_dialog->shown() && !item_edit.captured) Fl::wait();
    Fl::remove_timeout(Capture::modal, &item_edit);
    edit_dialog->hide();
    expect(item_edit.captured, "gallery captured the real Edit overlay item dialog");
    {
      layerc::core::AutomationVariable count;
      count.id = "count";
      count.type = layerc::core::AutomationValueType::integer;
      count.default_value = layerc::core::AutomationValue(std::int64_t{0});
      layerc::core::AutomationProfile counter_automation;
      counter_automation.variables.push_back(count);
      layerc::core::CounterItem counter_content;
      counter_content.variable = "count";
      counter_content.max = 8.0;
      counter_content.display = layerc::core::CounterDisplay::pips;
      layerc::core::OverlayItem counter_item;
      counter_item.content = counter_content;
      layerc::core::Panel counter_panel;
      counter_panel.items = std::vector<layerc::core::OverlayItem>{counter_item};
      Capture item_counter{gallery, "PanelItemCounter", "edit counter item, live preview"};
      auto counter_dialog = std::make_unique<editor::PanelItemDialog>(
          profile, counter_automation, counter_item,
          [](const auto &) { return std::optional<std::string>{}; }, &owner,
          "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row", counter_panel);
      Fl::add_timeout(0, Capture::modal, &item_counter);
      counter_dialog->show();
      while (counter_dialog->shown() && !item_counter.captured) Fl::wait();
      Fl::remove_timeout(Capture::modal, &item_counter);
      counter_dialog->hide();
      expect(item_counter.captured, "gallery captured the real Edit counter item dialog");
    }
    {
      const auto find_choice = [](Fl_Widget &root, const char *label) {
        Fl_Choice *found = nullptr;
        const std::function<void(Fl_Group &)> visit = [&](Fl_Group &group) {
          for (int i = 0; i < group.children() && !found; ++i) {
            auto *child = group.child(i);
            if (auto *choice = dynamic_cast<Fl_Choice *>(child);
                choice && choice->label() &&
                ::strcmp(label, choice->label()) == 0)
              found = choice;
            else if (auto *nested = child->as_group())
              visit(*nested);
          }
        };
        if (auto *group = root.as_group()) visit(*group);
        return found;
      };
      {
        auto cooling_dialog = std::make_unique<editor::PanelItemDialog>(
            profile, std::nullopt, current,
            [](const auto &) { return std::optional<std::string>{}; }, &owner,
            "Panel “@Gallery & Co” · card · row", edit_panel);
        Capture item_cooling{gallery, "PanelItemCooling",
                             "edit overlay item, Cooling shown"};
        Fl::add_timeout(0, Capture::modal, &item_cooling);
        cooling_dialog->show();
        if (auto *show = find_choice(*cooling_dialog, "Show")) {
          show->value(1);
          show->do_callback();
        }
        while (cooling_dialog->shown() && !item_cooling.captured) Fl::wait();
        Fl::remove_timeout(Capture::modal, &item_cooling);
        cooling_dialog->hide();
        expect(item_cooling.captured,
               "gallery captured the real Edit overlay item dialog (Cooling)");
      }
      {
        auto bright_dialog = std::make_unique<editor::PanelItemDialog>(
            profile, std::nullopt, current,
            [](const auto &) { return std::optional<std::string>{}; }, &owner,
            "Panel “@Gallery & Co” · card · row", edit_panel);
        Capture item_bright{gallery, "PanelItemBright",
                            "edit overlay item, Bright backdrop"};
        Fl::add_timeout(0, Capture::modal, &item_bright);
        bright_dialog->show();
        if (auto *backdrop = find_choice(*bright_dialog, "Backdrop")) {
          backdrop->value(1);
          backdrop->do_callback();
        }
        while (bright_dialog->shown() && !item_bright.captured) Fl::wait();
        Fl::remove_timeout(Capture::modal, &item_bright);
        bright_dialog->hide();
        expect(item_bright.captured,
               "gallery captured the real Edit overlay item dialog (Bright)");
      }
    }
    {
      // The README example's pale text on its teal fill: the dialog paints
      // the explicit panel, so the gallery profile needs no panel of its own.
      layerc::core::Panel readability_panel;
      readability_panel.style = layerc::core::PanelStyle::bar;
      readability_panel.bar.text_color = 0xF1F5F7U;
      readability_panel.bar.fill_color = 0x50BAC8U;
      readability_panel.items =
          std::vector<layerc::core::OverlayItem>{current};
      Capture item_readability{gallery, "PanelItemReadability",
                               "edit overlay item, readability lines"};
      auto readability_dialog = std::make_unique<editor::PanelItemDialog>(
          profile, std::nullopt, current,
          [](const auto &) { return std::optional<std::string>{}; }, &owner,
          "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row",
          readability_panel);
      Fl::add_timeout(0, Capture::modal, &item_readability);
      readability_dialog->show();
      while (readability_dialog->shown() && !item_readability.captured)
        Fl::wait();
      Fl::remove_timeout(Capture::modal, &item_readability);
      readability_dialog->hide();
      expect(item_readability.captured,
             "gallery captured the real Edit overlay item dialog "
             "(readability)");
    }
    layerc::core::OverlayItem indicator;
    indicator.content = layerc::core::IndicatorItem{"flag", 1.0};
    Capture item_failure{gallery, "PanelItemFailure", "a refused edit kept the dialog open", false, "&Save item"};
    layerc::core::AutomationProfile item_automation;
    layerc::core::AutomationVariable flag;
    flag.id = "flag";
    flag.type = layerc::core::AutomationValueType::boolean;
    item_automation.variables.push_back(flag);
    layerc::core::Panel failure_panel;
    failure_panel.items = std::vector<layerc::core::OverlayItem>{indicator};
    auto failure_dialog = std::make_unique<editor::PanelItemDialog>(
        profile, item_automation, indicator,
        [](const auto &) { return std::optional<std::string>{}; }, &owner,
        "Panel \u201C@Gallery & Co\u201D \u00B7 card \u00B7 row", failure_panel);
    std::function<void(Fl_Group &)> find_flash = [&](Fl_Group &group) {
      for (int i = 0; i < group.children(); ++i) {
        auto *child = group.child(i);
        if (auto *input = dynamic_cast<Fl_Input *>(child);
            input && input->label() && std::string_view(input->label()) == "Flash Hz (0 = off)")
          input->value("9");
        if (auto *nested = child->as_group()) find_flash(*nested);
      }
    };
    find_flash(*failure_dialog);
    Fl::add_timeout(0, Capture::modal, &item_failure);
    failure_dialog->show();
    while (failure_dialog->shown() && !item_failure.captured) Fl::wait();
    Fl::remove_timeout(Capture::modal, &item_failure);
    failure_dialog->hide();
    expect(item_failure.captured, "gallery captured the real overlay item refusal");
  }
#ifndef _WIN32
  Capture options{gallery, "OptionsUnavailable", "Linux restrictions with no editable options"};
  Fl::add_timeout(0, Capture::modal, &options);
  editor::show_text_dialog(owner, "Options — LayerE", editor::options_text());
  Fl::remove_timeout(Capture::modal, &options);
  expect(options.captured, "gallery captured the Linux Options information");
#endif

  editor::EditorApp app;
  // The isolated preview needs a draft, not the shell's autosave/status wiring.
  app.session.set_change_listener({});
  const auto input = app.session.directory().parent_path() / "gallery.json";
  if (expect(app.session.export_json(input, 0).ok, "export a copy of the disposable gallery profile")) {
    auto review = app.session.plan_import(input);
    if (auto *plan = std::get_if<editor::ImportPlan>(&review);
        expect(plan && plan->rows.size() == 1 && plan->rows[0].collides, "gallery import has a collision")) {
      Capture imported{gallery, "ImportReview", "reviewed copy destination, original preserved", false, "&Review"};
      Fl::add_timeout(0, Capture::modal, &imported);
      const bool accepted = editor::review_profile_import(owner, app.session, *plan, nullptr);
      Fl::remove_timeout(Capture::modal, &imported);
      expect(imported.captured && !accepted, "gallery captures and cancels the real import review");
    }
  }
#ifdef _WIN32
  app.build();
  {
    const auto existing =
        std::filesystem::temp_directory_path() / "layerc-filepath-gallery.json";
    std::ofstream(existing, std::ios::binary) << "{}\n";
    const auto existing_text =
        layerc::platform::path_to_utf8(existing).value_or(std::string{});
    editor::EditorFileRequest request{app, editor::EditorFileRequest::Mode::save, "Save profile",
                                      "Save", "LayerC profile", {"json"}};
    editor::set_native_file_presenter_for_test(
        [](const auto &, const std::string &) { return std::nullopt; });
    struct AffinityProbe {
      static bool &allowed() {
        static bool value{};
        return value;
      }
      static bool set(const HWND window, const bool enabled) {
        return allowed() && layerc::platform::apply_capture_exclusion(window, enabled);
      }
      static BOOL WINAPI read(const HWND window, LPDWORD out) {
        return GetWindowDisplayAffinity(window, out);
      }
    };
    editor::WindowsWindowDecorator decorator(AffinityProbe::set, AffinityProbe::read);
    AffinityProbe::allowed() = true;
    const auto capture_page = [&](const char *name, const char *state,
                                  const editor::FilePromptView &view) {
      Fl::check();
      gallery.page(name, state, view.window.w(), view.window.h(),
                   [&](auto &surface) { surface.draw(&view.window); });
    };
    bool verified_shot{}, refused_shot{}, invalid_shot{}, replace_shot{};
    editor::set_editor_capture_exclusion(true);
    editor::set_file_prompt_observer_for_test(
        [&](const editor::FilePromptView &view, const editor::FilePromptStage stage) {
          if (stage == editor::FilePromptStage::shown_and_verified) {
            capture_page("FilePathVerified", "verified, empty path", view);
            verified_shot = true;
            view.input.value("x");
            view.primary.do_callback();
            if (view.window.shown()) view.cancel.do_callback();
          } else if (stage == editor::FilePromptStage::error) {
            capture_page("FilePathInvalid", "typed path refused inline", view);
            invalid_shot = true;
            if (view.window.shown()) view.cancel.do_callback();
          }
        });
    (void)editor::choose_editor_file(request);
    AffinityProbe::allowed() = false;
    editor::set_file_prompt_observer_for_test(
        [&](const editor::FilePromptView &view, const editor::FilePromptStage stage) {
          if (stage != editor::FilePromptStage::shown_and_verified) return;
          capture_page("FilePathRefused", "capture exclusion refused, Cancel focused", view);
          refused_shot = true;
          view.cancel.do_callback();
        });
    (void)editor::choose_editor_file(request);
    AffinityProbe::allowed() = true;
    editor::set_file_prompt_observer_for_test(
        [&](const editor::FilePromptView &view, const editor::FilePromptStage stage) {
          if (stage == editor::FilePromptStage::shown_and_verified) {
            view.input.value(existing_text.c_str());
            view.primary.do_callback();
            if (view.window.shown()) view.cancel.do_callback();
          } else if (stage == editor::FilePromptStage::confirm_replace) {
            capture_page("FilePathReplace", "existing file, Replace confirmation", view);
            replace_shot = true;
            view.primary.do_callback();
          }
        });
    (void)editor::choose_editor_file(request);
    editor::set_file_prompt_observer_for_test({});
    editor::set_native_file_presenter_for_test({});
    editor::set_editor_capture_exclusion(false);
    std::filesystem::remove(existing);
    expect(verified_shot && refused_shot && invalid_shot && replace_shot,
           "gallery captured the real file prompt states");
  }
#endif
  {
    std::vector<layerc::platform::StoredProfile> entries(3);
    entries[0].profile.name = "Weekend raids";
    entries[0].profile.id = "weekend-raids";
    entries[1].profile.name = "Farm @ home & away";
    entries[1].profile.id = "farm-away";
    entries[2].profile.name = "Long-distance tournament practice evenings";
    entries[2].profile.id = "tournament-practice";
    auto dialog = std::make_unique<editor::ExportSelectionDialog>(entries, 1, &owner);
    dialog->show(); Fl::check();
    gallery.page("ExportChecklist", "production checklist, selected profile checked and literal '@' and '&' names",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    for (auto *profile : dialog->profiles) profile->value(0);
    if (auto *export_button = Capture::button(*dialog, "&Export")) export_button->do_callback();
    expect(dialog->shown(), "gallery export refusal keeps the production dialog open");
    gallery.page("ExportChecklistRefusal", "empty selection refused in place with its reason",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    dialog->hide();
  }
  {
    app.session.new_profile();
    auto dialog = std::make_unique<editor::CooldownGroupsDialog>(app.session, &owner);
    dialog->show(); Fl::check();
    gallery.page("CooldownGroups", "production groups dialog as opened",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    if (auto *add_button = Capture::button(*dialog, "&Add group")) add_button->do_callback();
    dialog->mode->value(1); dialog->mode->do_callback();
    dialog->name->value("Gallery pool");
    gallery.page("CooldownGroupsSharedPool", "shared pool fields enabled with the subtext hint",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    dialog->duration->value("nan");
    if (auto *save_button = Capture::button(*dialog, "&Save groups")) save_button->do_callback();
    expect(dialog->shown(), "gallery groups refusal keeps the production dialog open");
    gallery.page("CooldownGroupsRefusal", "invalid seconds refused in place with its field focused",
                 dialog->w(), dialog->h(), [&](auto &surface) { surface.draw(dialog.get()); });
    dialog->hide();
  }
  {
    struct BindingCapture {
      const Gallery &gallery;
      bool captured{};
      static void drive(void *data) {
        auto &self = *static_cast<BindingCapture *>(data);
        auto *dialog = Fl::modal();
        if (!dialog) return;
        const auto shot = [&](const char *name, const char *state) {
          self.gallery.page(name, state, dialog->w(), dialog->h(),
                            [&](auto &surface) { surface.draw(dialog); });
        };
        shot("BindingCapture", "initial capture instruction with the mouse area ready");
        editor::binding_capture_record_gallery_key(*dialog);
        Fl::check();
        shot("BindingCaptureCaptured", "captured chord enables Use chord");
        editor::binding_capture_refuse_gallery_pointer(*dialog);
        Fl::check();
        expect(dialog->shown(), "gallery binding refusal keeps the production dialog open");
        shot("BindingCaptureRefusal", "uncodable pointer button refused in place with its reason");
        self.captured = true;
        dialog->hide();
      }
    } driver{gallery};
    Fl::add_timeout(0, BindingCapture::drive, &driver);
    (void)editor::capture_focused_binding(&owner);
    Fl::remove_timeout(BindingCapture::drive, &driver);
    expect(driver.captured, "gallery captured the real binding capture dialog");
  }
  {
    auto find_window = [] {
      for (auto *window = Fl::first_window(); window; window = Fl::next_window(window))
        if (window->label() != nullptr &&
            std::string_view(window->label()) == "Detected Tasks \u2014 LayerE")
          return window;
      return static_cast<Fl_Window *>(nullptr);
    };
    auto find_rows = [](auto &&self, Fl_Group &group) -> Fl_Hold_Browser * {
      for (int index = 0; index < group.children(); ++index) {
        auto *child = group.child(index);
        if (auto *rows = dynamic_cast<Fl_Hold_Browser *>(child)) return rows;
        if (auto *nested = child->as_group())
          if (auto *rows = self(self, *nested)) return rows;
      }
      return nullptr;
    };
    {
      editor::TasksWindow::Actions actions;
      actions.scan = [](std::string &) {
        editor::TaskCandidate game;
        game.window = 101; game.title = "Fixture game";
        game.executable_name = "fixture.exe"; game.executable_path = "/opt/games/fixture.exe";
        game.pid = 4242; game.width = 1920; game.height = 1080; game.active = true;
        auto storm = game;
        storm.window = 102; storm.title = "@b storm\ttab";
        storm.executable_name = "storm"; storm.pid = 4243; storm.active = false;
        return std::vector{game, storm};
      };
      auto tasks = std::make_unique<editor::TasksWindow>(std::move(actions));
      tasks->show();
      Fl::check();
      if (auto *window = find_window()) {
        if (auto *rows = find_rows(find_rows, *window)) { rows->value(1); rows->do_callback(); }
        Fl::check();
        gallery.page("DetectedTasks", "production chooser with scanned windows and the selected detail",
                     window->w(), window->h(), [&](auto &surface) { surface.draw(window); });
        if (auto *rows = find_rows(find_rows, *window)) rows->deselect();
        if (auto *calibrate = Capture::button(*window, "&Calibrate...")) calibrate->do_callback();
        Fl::check();
        expect(window->shown(), "gallery tasks refusal keeps the production chooser open");
        gallery.page("DetectedTasksRefusal", "acting with no selection refused under the failure mark",
                     window->w(), window->h(), [&](auto &surface) { surface.draw(window); });
      }
      tasks->hide();
    }
    {
      editor::TasksWindow::Actions actions;
      actions.scan = [](std::string &) { return std::vector<editor::TaskCandidate>{}; };
      auto tasks = std::make_unique<editor::TasksWindow>(std::move(actions));
      tasks->show();
      Fl::check();
      if (auto *window = find_window())
        gallery.page("DetectedTasksEmpty", "no eligible windows detected",
                     window->w(), window->h(), [&](auto &surface) { surface.draw(window); });
      tasks->hide();
    }
  }
#ifndef _WIN32
  {
    struct CalibrationCapture {
      const Gallery &gallery;
      bool captured{};
      static void drive(void *data) {
        auto &self = *static_cast<CalibrationCapture *>(data);
        auto *dialog = Fl::modal();
        if (!dialog) return;
        const auto shot = [&](const char *name, const char *state) {
          self.gallery.page(name, state, dialog->w(), dialog->h(),
                            [&](auto &surface) { surface.draw(dialog); });
        };
        shot("VisualCalibration", "production calibration dialog as opened, no capture session");
        if (auto *apply = Capture::button(*dialog, "&Apply calibration")) apply->do_callback();
        Fl::check();
        expect(dialog->shown(), "gallery calibration refusal keeps the production dialog open");
        shot("VisualCalibrationRefusal", "unsampled Apply refused in place under the failure mark");
        self.captured = true;
        dialog->hide();
      }
    } driver{gallery};
    const auto &profile = app.session.document().profile();
    auto seed = editor::CalibrationModel::open(profile, profile.cooldowns.front().id, std::nullopt);
    if (expect(seed.has_value(), "gallery calibration has a selected cooldown")) {
      Fl::add_timeout(0, CalibrationCapture::drive, &driver);
      (void)editor::run_x11_calibration({}, std::move(*seed),
                                        [](const auto &) { return std::string("Not used"); }, {}, &owner);
      Fl::remove_timeout(CalibrationCapture::drive, &driver);
      expect(driver.captured, "gallery captured the real visual calibration dialog");
    }
  }
#endif
  app.session.new_profile();
  const int w = kit::scaled(320), h = kit::scaled(120);
  owner.begin();
  editor::PanelPreview preview(0, 0, w, h, app);
  owner.end();
  gallery.page("OverlayPreview", "default draft panel", w, h, [&](auto &surface) { surface.draw(&preview); });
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

  struct PopupCapture {
    const Gallery &gallery;
    Fl_Window &document;
    bool captured{};
    static void run(void *data) {
      auto &self = *static_cast<PopupCapture *>(data);
      auto *popup = Fl::grab();
      auto *owner = editor::popup_owner();
      if (!popup || !owner) { self.document.hide(); return; }
      const int first = owner->find_index("&New profile");
      if (expect(first >= 0 && owner->menu()[first].active() &&
                   owner->menu()[first].shortcut() == 0 && editor::popup_item_bounds(*owner, first),
                 "tracked Profiles context contains its real command without a fabricated shortcut")) {
        self.gallery.page("ContextMenu", "production Profiles commands", popup->w(), popup->h(),
                          [&](auto &surface) { surface.draw(popup); });
        self.captured = true;
      }
      const int key = Fl::e_keysym;
      Fl::e_keysym = FL_Escape;
      popup->handle(FL_KEYBOARD);
      Fl::e_keysym = key;
    }
  } popup{gallery, window};
  Fl::add_timeout(0, PopupCapture::run, &popup);
  app.show_context_menu(editor::EditorMenuContext::profiles, false, EditorBounds{70, 72, 0, 0});
  Fl::remove_timeout(PopupCapture::run, &popup);
  expect(popup.captured && !Fl::grab(), "production Profiles popup is captured and dismissed");

  Access::show_page(app, Access::panel_tab(app));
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
                 std::string_view(Access::status(app)->value()).starts_with(
                     "Not autosaved — finish the invalid field."),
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
      if (!dialog || !dialog->label() || std::string_view(dialog->label()) != "Choose color") return;
      struct Close { Fl_Window &window; ~Close() { window.hide(); } } close{*dialog};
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
      struct Close { Fl_Window &window; ~Close() { window.hide(); } } close{*dialog};
      auto *button = dynamic_cast<kit::ColorButton *>(labeled(*dialog, "Choose Fill..."));
      auto *fill = dynamic_cast<Fl_Input *>(labeled(*dialog, "Fill #RRGGBB"));
      auto *ok = dynamic_cast<Fl_Button *>(labeled(*dialog, "OK"));
      if (!expect(button && fill && ok, "production panel color controls are present")) return;
      const auto ink = kit::control_ink(EditorRole::button, kit::rgb_of(button->color()));
      if (!expect(button->swatch() == self.swatch && self.swatch != ink.accent,
                  "production color button shows its profile swatch, not the accent")) return;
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
  const auto result = editor::edit_panel_colors(window, {{swatch, tokens.input, tokens.border, tokens.text}},
                                                "panel gallery", true);
  Fl::remove_timeout(ColorCapture::run, &color);
  expect(color.captured && color.picker_captured && !result,
         "production Panel colors and its picker are captured without changing the profile");
  window.hide();
}

void gallery_contracts() {
  const layerc::test::EditorTestEnvironment isolated("layerc-fltk-kit-gallery", layerc::test::EditorTestScope::widget);
  layerc::test::require_fltk_editor_window();
  auto profile = editor::make_new_profile();
  profile.game.executable_name = "gallery.exe";
  const auto path = layerc::platform::profile_directory() / "gallery.json";
  if (!expect(layerc::platform::write_profile_file(path, layerc::core::serialize_profile_json(profile)).ok(),
              "seed the isolated gallery profile")) return;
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
  if (!directory.empty()) { index.close(); expect(index.good(), "write gallery index"); }
}

} // namespace

int main() {
#ifdef _WIN32
  layerc::test::disable_ime_off_input_desktop();
#endif
  return layerc::test::run({LAYERC_TEST_CASE(gallery_contracts)});
}
