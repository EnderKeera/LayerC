#include "a11y/fltk_semantics.hpp"
#include "accessible_widgets.hpp"
#include "editor_test_environment.hpp"
#include "linux_editor_test_access.hpp"
#include "profile_edit.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/profile_store.hpp"

#ifdef _WIN32
#include "windows_fltk_uia_text_client.hpp"
#include <FL/platform.H>
#include <atomic>
#include <thread>
#endif

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace {
namespace editor = layerc::editor;
namespace core = layerc::core;
using Access = editor::EditorAppTestAccess;
using layerc::test::expect;
using namespace std::chrono_literals;

struct NumberFixture {
  layerc::test::EditorTestEnvironment environment{"layerc-kit-number",
                                                  layerc::test::EditorTestScope::widget};
  editor::EditorApp app;

  bool show() {
    auto profile = editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
    const auto path = layerc::platform::profile_directory() / "fixture.json";
    if (!expect(
            layerc::platform::write_profile_file(path, core::serialize_profile_json(profile)).ok(),
            "seed the private editor profile"))
      return false;
    app.session.rescan();
    app.build();
    Access::window(app).show();
    Fl::check();
    if (!expect(app.session.has_document(), "the editor opens the fixture")) return false;
    select(Access::cooldown_tab(app));
    return true;
  }

  ~NumberFixture() {
    if (Access::window(app).shown()) Access::window(app).hide();
  }

  void select(Fl_Group *page) { Access::show_page(app, page); }

  [[nodiscard]] core::Milliseconds duration() const {
    return app.session.document().profile().cooldowns.front().duration;
  }
};

// Deliver only to the fixture's control and restore FLTK's event attributes.
int dispatch(Fl_Widget &widget, const int event, const int key, const int modifiers = 0,
             const int wheel = 0) {
  const int old_key = Fl::e_keysym, old_state = Fl::e_state, old_dy = Fl::e_dy;
  Fl::e_keysym = key;
  Fl::e_state = modifiers;
  Fl::e_dy = wheel;
  const int handled = widget.handle(event);
  Fl::e_keysym = old_key;
  Fl::e_state = old_state;
  Fl::e_dy = old_dy;
  return handled;
}
} // namespace

void fltk_kit_number_field_contracts() {
  layerc::test::require_fltk_editor_window();
  NumberFixture fixture;
  if (!fixture.show()) return;
  auto &app = fixture.app;
  auto *field = Access::duration(app);
  auto *neighbour = Access::cooldown_name(app);
  if (!expect(field && neighbour && field->visible_r() && field->active_r(),
              "the Duration and name fields are available"))
    return;
  if (!expect(neighbour->take_focus() && Fl::focus() == neighbour, "focus the neighbouring field"))
    return;
  const auto initial = fixture.duration();
  (void)dispatch(*field, FL_MOUSEWHEEL, 0, 0, -1);
  expect(fixture.duration() == initial, "the wheel does not step an unfocused number field");
  if (!expect(field->take_focus() && Fl::focus() == field, "focus Duration")) return;
  expect(initial == 5s && dispatch(*field, FL_KEYDOWN, FL_Up) && fixture.duration() == 5100ms,
         "Duration Up steps one tenth on both platforms");
  expect(dispatch(*field, FL_MOUSEWHEEL, 0, FL_SHIFT, 1) && fixture.duration() == 4100ms,
         "a Shift wheel notch steps one second in the wheel's direction");
  app.command(editor::EditorCommand::undo);
  expect(fixture.duration() == 5100ms, "each explicit step forms a separate undo entry");
  app.command(editor::EditorCommand::undo);
  expect(fixture.duration() == initial, "the preceding step remains independently undoable");

  field->value("nan");
  field->do_callback();
  const auto durable = layerc::test::read_file(app.session.document().path());
  expect(std::string_view(field->value()) == "nan" && fixture.duration() == initial &&
             !editor::a11y::range_of(*field),
         "invalid text stays editable without publishing a number");
  expect(!app.flush_autosave() &&
             layerc::test::read_file(app.session.document().path()) == durable &&
             std::string_view(Access::status(app)->value())
                 .starts_with("Not autosaved — finish the invalid field.") &&
             editor::accessibility::accessible_description(*field).ends_with("Use 0.001–86400 s."),
         "a rejected numeric buffer exposes its reason and never reaches the durable profile");
  if (!expect(field->take_focus() && Fl::focus() == field,
              "refocus Duration to correct invalid text"))
    return;
  expect(dispatch(*field, FL_KEYDOWN, FL_Up) && fixture.duration() == 200ms,
         "explicit stepping with no usable number starts at the stepping minimum");
  expect(editor::accessibility::accessible_description(*field) == field->tooltip(),
         "a valid step clears the numeric error and retains the step description");
  expect(dispatch(*field, FL_KEYDOWN, FL_Down, FL_SHIFT) && fixture.duration() == 100ms,
         "Duration clamps at its stepping minimum");
  field->value("0.001");
  field->do_callback();
  expect(fixture.duration() == 1ms, "ordinary typing still accepts the full millisecond range");
  field->value("86400");
  field->do_callback();
  expect(dispatch(*field, FL_KEYDOWN, FL_Up) && fixture.duration() == core::max_cooldown_duration &&
             std::string_view(field->value()) == "86400",
         "Duration clamps at the core maximum");

  fixture.select(Access::panel_tab(app));
  auto *width = Access::bar_width(app);
  auto *height = Access::bar_height(app);
  if (!expect(width && height && width->visible_r() && height->visible_r(),
              "the bar dimension fields are available"))
    return;
  const auto bar = [&] { return app.session.document().profile().panels.front().bar; };
  const auto original = bar();
  expect(width->tooltip() &&
             std::string_view(width->tooltip()) ==
                 "Up / Down or the mouse wheel step 1 px (Shift: 10 px)" &&
             editor::a11y::description({width, editor::a11y::TargetKind::widget}) ==
                 width->tooltip(),
         "bar step and multiplier also appear in its accessible description");
  if (!expect(width->take_focus() && Fl::focus() == width, "focus Bar width")) return;
  expect(dispatch(*width, FL_KEYDOWN, FL_Up, FL_SHIFT) && bar().width == original.width + 10,
         "Shift Up adds ten pixels to Bar width");
  const auto steps_to = [&](const std::uint32_t from, const int key, const int modifiers,
                            const std::uint32_t to) {
    width->value(std::to_string(from).c_str());
    width->do_callback();
    return expect(bar().width == from, "the typed Bar width is accepted") &&
           dispatch(*width, FL_KEYDOWN, key, modifiers) && bar().width == to &&
           std::string_view(width->value()) == std::to_string(to);
  };
  static_assert(core::min_bar_width == 40 && core::max_bar_width == 1200);
  expect(steps_to(1200U, FL_Up, 0, 1200U) && steps_to(1199U, FL_Up, FL_SHIFT, 1200U) &&
             steps_to(40U, FL_Down, 0, 40U),
         "Bar width steps inside 40-1200");
  if (!expect(height->take_focus() && Fl::focus() == height, "focus Bar height")) return;
  expect(dispatch(*height, FL_MOUSEWHEEL, 0, 0, 1) && bar().height == original.height - 1,
         "a wheel notch steps Bar height by one pixel");
  height->value(std::to_string(core::min_bar_height).c_str());
  height->do_callback();
  expect(dispatch(*height, FL_KEYDOWN, FL_Down) && bar().height == core::min_bar_height &&
             std::string_view(height->value()) == std::to_string(core::min_bar_height),
         "Bar height clamps at the core minimum");
}

#ifdef _WIN32
void windows_fltk_number_field_range() {
  namespace uia = layerc::test::uia_text;
  uia::Apartment sta(COINIT_APARTMENTTHREADED);
  if (!uia::ok(sta.result, "initialize editor COM STA")) return;
  NumberFixture fixture;
  if (!fixture.show()) return;
  auto *field = Access::duration(fixture.app);
  if (!expect(field && field->visible_r() && field->active_r(), "the Duration field is available"))
    return;
  field->value("1.234");
  field->do_callback();
  if (!expect(fixture.app.sync_accessibility(), "publish the editor's native UIA provider")) return;
  if (!expect(Fl::lock() == 0, "initialize FLTK for the UIA client thread")) return;
  const HWND hwnd = fl_xid(&Access::window(fixture.app));
  std::atomic<bool> done{};
  std::jthread client([&] {
    struct NotifyDone {
      std::atomic<bool> &flag;
      ~NotifyDone() { flag.store(true); }
    } notify{done};
    uia::Client api;
    const auto root = api.root(hwnd);
    if (!expect(api && root, "UIA exposes the editor window")) return;
    const auto number = uia::find(*api.automation, *root, L"Duration (seconds)");
    if (!number) return;
    CONTROLTYPEID kind{};
    expect(SUCCEEDED(number->get_CurrentControlType(&kind)) && kind == UIA_SpinnerControlTypeId,
           "UIA identifies the number field as a Spinner");
    uia::Ref<IUIAutomationRangeValuePattern> range;
    if (!uia::ok(number->GetCurrentPatternAs(UIA_RangeValuePatternId,
                                             IID_IUIAutomationRangeValuePattern,
                                             reinterpret_cast<void **>(range.put())),
                 "UIA RangeValue") ||
        !expect(static_cast<bool>(range), "Duration exposes a UIA RangeValue pattern"))
      return;
    double minimum{}, maximum{}, step{}, large_step{}, current{};
    expect(SUCCEEDED(range->get_CurrentMinimum(&minimum)) && minimum == 0.001 &&
               SUCCEEDED(range->get_CurrentMaximum(&maximum)) && maximum == 86400.0 &&
               SUCCEEDED(range->get_CurrentSmallChange(&step)) && step == 0.1 &&
               SUCCEEDED(range->get_CurrentLargeChange(&large_step)) && large_step == 1.0 &&
               SUCCEEDED(range->get_CurrentValue(&current)) && current == 1.234,
           "UIA publishes Duration bounds, ordinary and Shift steps, and exact milliseconds");

    uia::Ref<IUIAutomationTreeWalker> walker;
    uia::Ref<IUIAutomationElement> edit;
    if (!uia::ok(api.automation->get_ControlViewWalker(walker.put()), "UIA control walker") ||
        !walker ||
        !uia::ok(walker->GetFirstChildElement(number.get(), edit.put()),
                 "walk the Spinner child") ||
        !expect(static_cast<bool>(edit), "the Spinner contains an Edit"))
      return;
    expect(SUCCEEDED(edit->get_CurrentControlType(&kind)) && kind == UIA_EditControlTypeId,
           "the Spinner child is an Edit control");
    const auto text = uia::text_of(*edit);
    uia::Ref<IUIAutomationValuePattern> edit_value;
    if (!text ||
        !uia::ok(edit->GetCurrentPatternAs(UIA_ValuePatternId, IID_IUIAutomationValuePattern,
                                           reinterpret_cast<void **>(edit_value.put())),
                 "the Edit owns the text Value") ||
        !expect(static_cast<bool>(edit_value), "Duration's child is editable"))
      return;
    const auto buffer_is = [&](std::wstring_view expected) {
      const auto doc = uia::document_of(*text);
      return doc && uia::range_text(*doc) == expected;
    };
    expect(buffer_is(L"1.234"), "the child holds the field's original text");
    uia::Ref<IUnknown> pattern;
    (void)number->GetCurrentPattern(UIA_TextPatternId, pattern.put());
    expect(!pattern, "the Spinner does not also own the text pattern");
    (void)edit->GetCurrentPattern(UIA_RangeValuePatternId, pattern.put());
    expect(!pattern, "the child does not also own the numeric range");
    if (!uia::ok(edit->SetFocus(), "set focus through the Edit child")) return;
    expect(uia::wait_for([&] {
             BOOL edit_focus{}, spinner_focus{};
             return SUCCEEDED(edit->get_CurrentHasKeyboardFocus(&edit_focus)) && edit_focus &&
                    SUCCEEDED(number->get_CurrentHasKeyboardFocus(&spinner_focus)) &&
                    !spinner_focus;
           }),
           "only the Edit child reports the real input focus");

    const uia::String invalid(L"nan"), corrected(L"1.234");
    if (!uia::ok(edit_value->SetValue(invalid.value),
                 "enter an invalid numeric buffer through the Edit"))
      return;
    expect(uia::wait_for([&] { return buffer_is(L"nan"); }),
           "the same Edit preserves invalid text");
    // The platform may return a default through a client pattern obtained
    // earlier. It must not report the last accepted value as the current one.
    expect(FAILED(range->get_CurrentValue(&current)) || current == 0.0,
           "a previously obtained pattern does not report the old value for an invalid buffer");
    expect(uia::wait_for([&] {
             (void)number->GetCurrentPattern(UIA_RangeValuePatternId, pattern.put());
             return !pattern;
           }),
           "the invalid Spinner no longer exposes a new RangeValue pattern");
    if (!uia::ok(edit_value->SetValue(corrected.value),
                 "correct the invalid buffer through the same Edit"))
      return;
    expect(uia::wait_for([&] {
             return buffer_is(L"1.234") && SUCCEEDED(range->get_CurrentValue(&current)) &&
                    current == 1.234;
           }),
           "correcting the buffer restores the range without replacing either accessible node");
    expect(range->SetValue(0.0) == E_INVALIDARG, "UIA rejects an out-of-range Duration");
    if (!uia::ok(range->SetValue(2.751), "set Duration through UIA RangeValue")) return;
    expect(uia::wait_for([&] {
             return SUCCEEDED(range->get_CurrentValue(&current)) && current == 2.751 &&
                    buffer_is(L"2.751");
           }),
           "a RangeValue write updates the numeric parent and the Edit child");
  });
  while (!done.load()) Fl::wait(.01);
  client.join();
  Fl::check();
  Fl::unlock();
  expect(fixture.duration() == 2751ms && std::string_view(field->value()) == "2.751",
         "UIA writes pass through the real field's document callback");
}
#endif
