#include "fltk_kit_geometry_fixture.hpp"

class RecordingWrappedText final : public kit::WrappedText {
public:
  using kit::WrappedText::WrappedText;
  int drawn_w = -1;
  void draw() override {
    drawn_w = w();
    kit::WrappedText::draw();
  }
};

void wrapped_text_draws_at_measured_width() {
  // FLTK insets a left/right-aligned plain label by 3 px per side, so a
  // plain Fl_Box wraps at width - 6 while kit::WrappedText draws at the
  // full width the layout measured.
  const char *text = "Alpha bravo charlie delta echo foxtrot golf hotel india juliet kilo lima";
  int width = -1;
  for (int w = 80; w <= 400; ++w)
    if (kit::wrapped_height(text, w - 6) > kit::wrapped_height(text, w)) {
      width = w;
      break;
    }
  expect(width > 11, "wrapped text: found a width where the plain-box inset adds a line");
  if (width <= 11) return;
  const int height = kit::wrapped_height(text, width);
  expect(kit::wrapped_height(text, width - 6) > height,
         "wrapped text: a plain Fl_Box would wrap one more line at this width");
  const int margin = kit::metric(kit::Metric::margin);
  Fl_Window window(0, 0, width + 2 * margin, height + 2 * margin);
  auto *box = new RecordingWrappedText(margin, margin, width, height, text);
  box->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
  window.show();
  // X11 maps and exposes asynchronously: wait for the first paint on a
  // monotonic deadline rather than a single event pass.
  for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
       box->drawn_w < 0 && std::chrono::steady_clock::now() < end;)
    Fl::wait(0.01);
  expect(box->drawn_w == width, "wrapped text: draws at the full measured width");
  expect(box->h() == kit::wrapped_height(text, box->drawn_w),
         "wrapped text: the reserved height fits the drawn width");
  window.hide();
}

void fltk_kit_main_control_geometry() {
  layerc::test::EditorTestEnvironment fixture("layerc-kit-main",
                                              layerc::test::EditorTestScope::widget);
  (void)write_fixture();
  editor::install_editor_style();
  editor::EditorApp app;
  app.build();
  app.show();
  Fl::check();
  expect(kit::body() == FL_NORMAL_SIZE, "desktop font installation sets the kit body");
  Fl_Group *pages[]{Access::profile_tab(app), Access::cooldown_tab(app), Access::binding_tab(app),
                    Access::panel_tab(app), Access::visual(app)->group()};
  bool all_pages = true;
  for (auto *page : pages) all_pages = all_pages && page != nullptr;
  if (!expect(all_pages, "metric fixture owns the editor pages")) return;
  for (auto *page : pages) {
    Access::show_page(app, page);
    Fl::check();
    expect(page->visible_r(), "the page under inspection is visible");
    inspect_surface(*app.main_window(), name(*page));
  }
  // The binding capture buttons share the cooldown slot's right edge (the
  // name field) and never overlap, with HID visible at default and body-14
  // sizes.
  const auto check_capture_buttons = [&](const char *what) {
    Access::show_page(app, Access::cooldown_tab(app));
    Fl::check();
    auto *capture = Access::capture_key_button(app);
    auto *hid = Access::capture_hid_button(app);
    auto *name_field = Access::cooldown_name(app);
    const bool overlap = capture && hid && capture->x() < hid->x() + hid->w() &&
                         hid->x() < capture->x() + capture->w() &&
                         capture->y() < hid->y() + hid->h() &&
                         hid->y() < capture->y() + capture->h();
    // The HID capture button exists only in HID builds; where it does, it
    // must be visible, inside the slot, and clear of Capture key.
    const bool hid_ok =
        hid == nullptr ||
        (hid->visible_r() && hid->x() + hid->w() <= name_field->x() + name_field->w());
    expect(capture && name_field && capture->visible_r() &&
               capture->x() + capture->w() <= name_field->x() + name_field->w() && hid_ok &&
               !overlap,
           what);
  };
  check_capture_buttons("capture buttons stay inside the cooldown slot at the default size");
  kit::set_body(14);
  check_capture_buttons("capture buttons stay inside the cooldown slot at body 14");
  kit::set_body(FL_NORMAL_SIZE);
  // Tools > Automation... hosts the automation controls in a tool window.
  app.command(editor::EditorCommand::automation);
  Fl::check();
  if (auto *automation = Access::automation(app)->group();
      expect(automation != nullptr && automation->visible_r(),
             "the Automation tool window is visible")) {
    inspect_surface(*automation->window(), "Automation");
    automation->window()->hide();
  }
  // Showing the binding page turned advanced settings on; Linux caches that
  // choice per process, so restore it before later cases in this binary.
  app.set_advanced_shown(false);
  app.main_window()->hide();
}
