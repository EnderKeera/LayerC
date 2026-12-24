#include "visual_editor.hpp"

#include "main_layout.hpp"

#include "accessible_widgets.hpp"
#include "editor_app.hpp"
#include "editor_popup.hpp"
#include "platform/calibration_service.hpp"
#ifdef _WIN32
#include "platform/editor_options.hpp"
#endif
#include "platform/services.hpp"
#include "profile_edit.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/fl_draw.H>
#include "prompt_dialog.hpp"
#include <FL/platform.H>

#include <algorithm>
#include <array>
#include <bit>
#include <string>
#include <utility>

#include "editor_style.hpp"
#include "kit/check_box.hpp"

namespace layerc::editor {
namespace core = layerc::core;
namespace platform = layerc::platform;

namespace {
// The worker and its cost exist only on Windows; Linux keeps the setting.
constexpr auto isolate_question =
    windows_editor_keys
        ? "Isolated capture starts one bounded layerw.exe for this game window while visual "
          "recognition is active. It improves crash containment but uses additional process "
          "memory. Continue?"
        : "On Windows, isolated capture starts one bounded layerw.exe for this game window while "
          "visual recognition is active. It improves crash containment but uses additional process "
          "memory. Continue?";
} // namespace

namespace detail {

decltype(CalibrationHost::wait) fltk_calibration_pump(Fl_Window &owner) {
  return [&owner](const std::chrono::milliseconds timeout) {
    Fl::wait(std::chrono::duration<double>(timeout).count());
    return !owner.shown();
  };
}

} // namespace detail

struct LinuxVisualEditor::Impl {
  EditorApp &app;
  Fl_Box *heading{};
  Fl_Check_Button *enabled{}, *isolated{};
  Fl_Button *calibrate{}, *remove{};
  Fl_Multiline_Output *summary{}, *hint{};
  // The group edits the cooldown selected in the cooldown list, like the
  // Win32 Visual trigger group (DesignSystem.md, Windows main window slot 2).
  std::string selected_id;

  Impl(EditorApp &owner, Fl_Group &page) : app(owner) {
    page.begin();
    heading = new Fl_Box(290, 85, 730, kit::metric(kit::Metric::control_height), "Visual trigger");
    heading->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    heading->labelfont(FL_HELVETICA_BOLD);
    summary = new EditorField<Fl_Multiline_Output>(290, 165, 730, 90, "Assignment");
    accessibility::set_accessible_name(*summary, "Visual assignment");
    summary->wrap(1);
    summary->align(FL_ALIGN_LEFT);
    enabled = new kit::CheckBox(290, 265, 300, kit::metric(kit::Metric::control_height), "Enabled");
    isolated = new kit::CheckBox(620, 265, 400, kit::metric(kit::Metric::control_height), "Isolate capture");
    calibrate = new Fl_Button(290, 310, 350, kit::metric(kit::Metric::control_height), "Calibrate...");
    remove = new Fl_Button(660, 310, 360, kit::metric(kit::Metric::control_height), "Remove trigger");
    hint = new EditorField<Fl_Multiline_Output>(290, 370, 730, 75, "Details");
    accessibility::set_accessible_name(*hint, "Visual availability / preservation");
    hint->wrap(1);
    hint->align(FL_ALIGN_LEFT);
    hint->textsize(FL_NORMAL_SIZE);
    for (Fl_Widget *w : std::array<Fl_Widget *, 4>{enabled, isolated, calibrate, remove})
      w->callback([](Fl_Widget *widget, void *data) {
        static_cast<Impl *>(data)->handle(widget);
      }, this);
    page.end();
  }
  void refresh() {
    const auto &session = app.session;
    if (!session.has_document()) return;
    const auto &document = session.document();
    const auto &profile = document.profile();
    const auto index = app.cooldown_index();
    selected_id = index ? profile.cooldowns[*index].id : "";
    // Sentence case names the cooldown it edits: "Visual trigger for Dash".
    heading->copy_label(index ? ("Visual trigger for " + profile.cooldowns[*index].name).c_str()
                              : "Visual trigger");
    const auto *trigger = document.visual() ? find_visual_trigger(*document.visual(), selected_id) : nullptr;
    const bool invalid = document.visual_state() == platform::ModuleSidecarState::invalid;
    std::string text = "No visual trigger.";
    if (invalid) text = "Invalid visual settings — preserved; explicit calibration can repair them.\n" + document.visual_error();
    else if (profile.game.global) text = "Unavailable: visual capture is not supported for global profiles.";
    else if (trigger) {
      text = trigger->mode == core::VisualTriggerMode::pixel_only ? "Pixel only" : "Confirm input";
      if (const auto *observation = core::find_observation(*document.visual(), trigger->observation_id)) {
        text += std::holds_alternative<core::PixelRule>(*observation) ? " — Pixel: " : " — Template: ";
        text += std::visit([](const auto &item) { return item.name; }, *observation);
        text += "\nObservation: " + trigger->observation_id;
      }
      if (document.visual_state() == platform::ModuleSidecarState::recovered_backup) text += " (recovered backup)";
    }
    const bool summary_changed =
        std::string_view(summary->value() ? summary->value() : "") != text;
    if (summary_changed) summary->value(text.c_str());
    enabled->value(trigger && trigger->enabled);
    isolated->value(profile.visual_runtime == core::VisualRuntime::isolated);
    if (trigger && !invalid && !profile.game.global) { enabled->activate(); remove->activate(); }
    else { enabled->deactivate(); remove->deactivate(); }
    if (!selected_id.empty() && !profile.game.global && !document.path().empty()) calibrate->activate();
    else calibrate->deactivate();
    if (profile.game.global) isolated->deactivate(); else isolated->activate();
    std::string reason;
    if (selected_id.empty()) reason = "Select or add a cooldown before calibration.\n";
    else if (document.path().empty()) reason = "Save the profile once before calibration.\n";
    if (profile.visual_runtime == core::VisualRuntime::isolated)
      reason += isolated_runtime_note();
    else reason += visual_capture_note();
    reason += "Enabled, Remove and runtime edits are drafts until Save. Calibration Apply validates and commits.\n"
              "Imported modules, shared observations and unsupported data are preserved.";
    const bool hint_changed =
        std::string_view(hint->value() ? hint->value() : "") != reason;
    if (hint_changed) hint->value(reason.c_str());
    // The availability line explains Calibrate, which it also disables
    // (DesignSystem.md, Screen readers).
    accessibility::describe_with(*calibrate, *hint);
    // Reflow only when the wrapped text actually changed; drags and
    // repeated refreshes with the same text must not relayout.
    if (summary_changed || hint_changed) app.relayout_main();
  }
  void changed(const std::optional<std::string> &error) {
    refresh();
    // A draft toggle follows every click; a refusal repeats while its cause
    // stays.
    app.report(error ? StatusKind::failure : StatusKind::information,
               error ? "Not changed: " + *error : "Unsaved visual changes. Save applies them.",
               error ? StatusVoice::changed : StatusVoice::silent);
  }
  auto unchanged_guard() const {
    const auto &document = app.session.document();
    return [this, cooldown = selected_id, path = document.path(),
            generation = app.session.edit_generation(),
            visual_state = document.visual_state(),
            automation_state = document.automation_state()] {
      const auto &session = app.session;
      return session.has_document() && selected_id == cooldown &&
          session.edit_generation() == generation &&
          session.document().path() == path &&
          session.document().visual_state() == visual_state &&
          session.document().automation_state() == automation_state;
    };
  }
  void handle(Fl_Widget *widget) {
    auto &session = app.session;
    if (!session.has_document()) return;
    // A refresh during the question resets the box, so keep the request.
    const bool isolate = isolated->value() != 0;
    // Ask before apply_fields: declining must not commit other edits either.
    if (widget == isolated && isolate) {
      const auto path = session.document().path();
      const auto id = session.document().profile().id;
      if (!confirm_prompt(app.main_window(), "Isolate visual capture", isolate_question,
                          "Isolate capture")) {
        refresh();
        return;
      }
      if (!session.has_document() || session.document().path() != path ||
          session.document().profile().id != id) {
        refresh();
        app.report(StatusKind::failure, "Not changed: the active document changed during confirmation.");
        return;
      }
    }
    if ((widget == isolated || widget == enabled || widget == remove) && !app.apply_fields()) {
      refresh();
      return;
    }
    if (widget == isolated) {
      changed(session.set_visual_runtime(isolate ? core::VisualRuntime::isolated : core::VisualRuntime::inline_process));
      return;
    }
    if (widget == enabled) {
      const bool value = enabled->value() != 0;
      changed(session.edit_visual([&](auto &visual) -> std::optional<std::string> {
        if (!visual) return "No visual assignment.";
        auto *trigger = find_visual_trigger(*visual, selected_id);
        if (!trigger) return "No visual assignment for this cooldown.";
        trigger->enabled = value; return std::nullopt;
      })); return;
    }
    if (widget == remove) {
      const auto cooldown = selected_id;
      const auto unchanged = unchanged_guard();
      if (!confirm_prompt(app.main_window(), "Remove visual trigger",
                          "Remove this cooldown's visual trigger? Shared observations stay in use.",
                          "Remove trigger")) return;
      if (!unchanged()) {
        app.report(StatusKind::failure, "Not removed: the active document or cooldown changed during confirmation."); return;
      }
      changed(session.edit_visual([&](auto &visual) -> std::optional<std::string> {
        if (!visual || !find_visual_trigger(*visual, cooldown)) return "No visual assignment for this cooldown.";
        erase_visual_assignment(*visual, cooldown);
        if (visual->triggers.empty() && visual->observations.empty()) visual.reset();
        return std::nullopt;
      })); return;
    }
    if (widget == calibrate) start_calibration();
  }

  void start_calibration(const TaskCandidate *task = nullptr) {
    if (!app.begin_calibration()) return;
    calibrate_cooldown(task);
    app.end_calibration();
  }

  void calibrate_cooldown(const TaskCandidate *task) {
    auto &session = app.session;
    if (!session.has_document() || !app.apply_fields()) return;
    session.end_text_edit();
    const auto &document = session.document();
    if (document.path().empty()) {
      app.report(StatusKind::failure, "Save the profile once before calibration.");
      return;
    }
    if (document.profile().game.global) {
      app.report(StatusKind::failure, "Unavailable: visual capture is not supported for global profiles.");
      return;
    }
    if (task && !task_matches(*task, document.profile().game)) {
      app.report_task_mismatch();
      return;
    }
    // An autosave owed now would change the document while calibration runs and
    // so refuse its result.
    if (!app.flush_autosave()) return;
    const auto cooldown = selected_id;
    const auto unchanged = unchanged_guard();
    auto seed = CalibrationModel::open(session.document().profile(), cooldown,
                                       session.document().visual());
    if (!seed) { app.report(StatusKind::failure, "Unavailable: the selected cooldown no longer exists."); return; }
#ifdef _WIN32
    if (editor_capture_exclusion_requested()) {
      if (!confirm_prompt(app.main_window(), "Open calibration",
                          "Calibration opens in a separate window that screen capture can show.",
                          "Open calibration...")) return;
    }
#endif
    const auto chooser = [&] {
      PromptRequest request;
      request.title = "Shared observation";
      request.text = "Other cooldowns share this observation. Update all or clone for this cooldown?";
      request.buttons = {"Update shared", "Clone for cooldown", "Cancel"};
      const auto answer = run_prompt(request).button;
      return answer == 0 ? SharedObservationChoice::update_shared :
             answer == 1 ? SharedObservationChoice::clone : SharedObservationChoice::cancel;
    };
    // Apply prepares the complete typed merge and asset preflight while the
    // dialog keeps its draft, so a refusal never discards the calibration.
    const CalibrationAccept accept = [&](const CalibrationDraft &draft) -> CalibrationAcceptance {
      if (!unchanged())
        return std::string("The active document changed during calibration.");
      auto accepted = session.prepare_calibration(cooldown, draft.visual, draft.images, chooser);
      if (!unchanged())
        return std::string("The active document or cooldown changed during calibration.");
      return accepted;
    };
    auto &owner = *app.main_window();
    bool tasks_hidden = false;
    const CalibrationHost host{
        .report = [&](const StatusKind kind, const std::string &text) { app.report(kind, text); },
        .resolve_target = [&]() -> std::optional<TaskCandidate> {
          const bool placed = !task && app.placement_active() &&
                              task_matches(*app.placement(), session.document().profile().game);
          auto target = task     ? std::optional(*task)
                        : placed ? app.placement()
                                 : app.window_target(TaskRequest::calibrate);
          // Detected tasks may lie over the window that is about to be captured.
          if (target) tasks_hidden = app.hide_tasks();
          return target;
        },
        .owner_window = owner.shown() ? std::bit_cast<std::uintptr_t>(fl_xid(&owner)) : 0,
        .wait = detail::fltk_calibration_pump(owner),
        .owner = owner.shown() ? &owner : nullptr,
        .accessibility = app.accessibility_ptr(),
    };
    Fl_Widget_Tracker focus(Fl::focus());
    auto result = run_platform_calibration(host, session.document(), cooldown,
                                           std::move(*seed), accept, session.owned_template_assets());
    if (auto *widget = focus.widget(); widget && owner.contains(widget)) (void)widget->take_focus();
    if (const auto *end = std::get_if<CalibrationEnd>(&result)) {
      if (*end == CalibrationEnd::cancelled)
        app.report(StatusKind::information, "Calibration cancelled. No calibration data or assets were written.");
      // It did not take place, so the user can choose again.
      if (tasks_hidden && *end != CalibrationEnd::closed) app.restore_tasks();
      return;
    }
    if (!unchanged()) { app.report(StatusKind::failure, "Not applied: the active document changed during calibration."); return; }
    // The session owns the prepared template bytes; Save publishes them with
    // the profile and sidecars in one durable transaction.
    if (const auto error = session.apply_calibration(std::get<AcceptedCalibration>(std::move(result)))) {
      app.report(StatusKind::failure, "Not applied: " + *error); return;
    }
    // A refused durable Save keeps the complete calibration in the document
    // for retry; it never claims reload acknowledgement or publishes assets.
    // Pending automation text still waits for its own Apply or Save.
    app.refresh(); (void)app.save(false);
  }
};
LinuxVisualEditor::LinuxVisualEditor(EditorApp &app)
    : app_(app), page_(new Fl_Group(270, 45, 775, 405, "Visual")) {
  page_->end();
}
LinuxVisualEditor::~LinuxVisualEditor() = default;
Fl_Group *LinuxVisualEditor::group() const { return page_; }
void LinuxVisualEditor::ensure_impl() {
  if (impl_) return;
  auto *previous = Fl_Group::current();
  const int x = page_->x(), y = page_->y();
  // Lazy controls use the authored page origin; the page may already have
  // moved with the main scroll host (including its menu-bar offset).
  page_->position(270, 45);
  impl_ = std::make_unique<Impl>(app_, *page_);
  if (!advanced_shown_) impl_->isolated->hide();
  {
    RowFlow flow(page_->x(), page_->y(), page_->w(), page_->h());
    place(flow);
  }
  page_->position(x, y);
  Fl_Group::current(previous);
  app_.relayout_main();
}
void LinuxVisualEditor::show_advanced(const bool shown) {
  advanced_shown_ = shown;
  if (impl_) {
    if (shown) impl_->isolated->show();
    else impl_->isolated->hide();
  }
}
int wrapped_text_height(const Fl_Multiline_Output *widget, const int width) {
  if (widget == nullptr)
    return 0;
  fl_font(widget->textfont(), widget->textsize());
  // Literal multiline text at the real inner width (box + 2px padding,
  // matching Fl_Input_ wrapping); draw_symbols stays 0 so @ is text.
  int w = std::max(1, width - Fl::box_dw(widget->box()) - 2);
  int h = 0;
  fl_measure(widget->value(), w, h, 0);
  return h + Fl::box_dh(widget->box());
}

void LinuxVisualEditor::place(RowFlow &flow) {
  // Build the lazy controls on first layout with a document open
  // (including the measure pass) so visual_h is real instead of zero;
  // without a document they stay unbuilt. ensure_impl sets impl_ before
  // its own inner place(), so this cannot recurse.
  if (app_.session.has_document())
    ensure_impl();
  if (!impl_)
    return;
  auto &im = *impl_;
  const int gap = kit::metric(kit::Metric::gap_dialog);
  const int ch = kit::metric(kit::Metric::control_height);
  const int pitch = kit::metric(kit::Metric::row_pitch);
  flow.place(im.heading, flow.x(), flow.y(), flow.width(), ch);
  flow.skip(pitch);
  flow.label_column({im.summary, im.hint});
  const auto output = [&](Fl_Multiline_Output *field) {
    const int width = flow.width() - flow.label_width();
    const int height = std::max(ch, wrapped_text_height(field, width));
    flow.place(field, flow.x() + flow.label_width(), flow.y(), width, height);
    flow.skip(height + gap);
  };
  output(im.summary);
  const int half = std::max(0, (flow.width() - gap) / 2);
  flow.place(im.enabled, flow.x(), flow.y(), half, ch);
  flow.place(im.isolated, flow.x() + half + gap, flow.y(), flow.width() - half - gap, ch);
  flow.skip(pitch);
  flow.place(im.calibrate, flow.x(), flow.y(), half, ch);
  flow.place(im.remove, flow.x() + half + gap, flow.y(), flow.width() - half - gap, ch);
  flow.skip(pitch);
  output(im.hint);
}

void LinuxVisualEditor::refresh() {
  if (!app_.session.has_document()) { page_->deactivate(); return; }
  page_->activate();
  ensure_impl();
  impl_->refresh();
}
void LinuxVisualEditor::calibrate_task(const TaskCandidate &task) {
  if (!app_.session.has_document()) return;
  ensure_impl();
  impl_->refresh();
  impl_->start_calibration(&task);
}
} // namespace layerc::editor
