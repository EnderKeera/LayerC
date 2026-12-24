#include "editor_app.hpp"
#include "accessible_widgets.hpp"
#include "profile_edit.hpp"
#include "platform/editor_options.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Multiline_Output.H>
#include "editor_scroll.hpp"
#include "../editor_layout_rules.hpp"
#include "main_layout.hpp"

#include <algorithm>
#include <utility>

namespace layerc::editor {

void EditorApp::show() {
  // Linux loads the saved text size between build() and the first show().
  if (menus) menus->update();
  window.show();
}

bool EditorApp::shown() const {
  return const_cast<EditorWindow &>(window).shown() != 0;
}

bool EditorApp::handle_shortcut(const int key, const int modifiers) {
  return menus && menus->shortcut(key, modifiers);
}

void EditorApp::show_context_menu(const EditorMenuContext context, const bool has_target,
                                  const std::optional<EditorBounds> anchor,
                                  kit::ListBrowser *const source) {
  if (menus) menus->popup(context, has_target, anchor, source);
}

void EditorApp::build(std::optional<AppearanceLoad> startup_appearance) {
  window.begin();
  menus = std::make_unique<EditorMenus>(*this, window);
  content = new EditorScroll(0, 0, window.w(), window.h() - EditorMenus::bar_height());
  content->begin();
  // Fl_Scroll derives its scroll position from the visible children bounds
  // on every draw; this 1x1 marker pins the extent origin to the scroll
  // origin so the position clamps at zero instead of negative top/left
  // margins. It draws nothing (FL_NO_BOX, no label).
  scroll_origin_ = new Fl_Box(0, 0, 1, 1);
  scroll_origin_->box(FL_NO_BOX);
  FormBuilder builder(*this);
  auto button = [&](int x, int y, int width, const char *label, EditorCommand action) {
    return builder.button(x, y, width, label, action);
  };
  auto browser = [&](int x, int y, int width, int height, const char *label,
                     EditorMenuContext context) {
    return builder.browser(x, y, width, height, label, context);
  };
  profiles_heading_ = FormBuilder::heading("Profiles");
  profiles = browser(15, 70, 240, 300, "Profiles", EditorMenuContext::profiles);
  // Long rows clip at the list edge; a horizontal scrollbar never shows.
  profiles->has_scrollbar(Fl_Browser_::VERTICAL);
  // Buttons without a word say their tooltip's (DesignSystem.md, Screen readers).
  const auto name_symbol = [](Fl_Button &symbol, const char *name, const char *tip) {
    accessibility::set_accessible_name(symbol, name);
    accessibility::describe_with_tooltip(symbol, tip);
  };
  new_profile_button_ = button(15, 15, 36, "+", EditorCommand::new_profile);
  new_profile_button_->shortcut(FL_CTRL | 'n');
  name_symbol(*new_profile_button_, "New profile", "New profile (Ctrl+N)");
  delete_profile_button_ = button(55, 15, 36, "−", EditorCommand::delete_profile);
  name_symbol(*delete_profile_button_, "Delete profile", "Delete profile");
  more_profile_button_ =
      new Fl_Button(95, 15, 36, kit::metric(kit::Metric::control_height), "...");
  more_profile_button_->labelsize(FL_NORMAL_SIZE);
  more_profile_button_->callback([](Fl_Widget *widget, void *data) {
    auto &app = *static_cast<EditorApp *>(data);
    app.show_context_menu(EditorMenuContext::profiles, app.profiles->value() > 0,
                          EditorBounds{widget->x(), widget->y(), widget->w(), widget->h()});
  }, this);
  name_symbol(*more_profile_button_, "More profile actions", "More profile actions");

  profile_page_ = std::make_unique<ProfilePage>(*this);
  profile_page_->build(builder);
  profile_tab = profile_page_->group();
  profile_tab->copy_label("");
  cooldown_page_ = std::make_unique<CooldownPage>(*this);
  cooldown_page_->build(builder);
  cooldown_tab = cooldown_page_->group();
  cooldown_tab->copy_label("");
  binding_page_ = std::make_unique<BindingPage>(*this);
  binding_page_->build(builder);
  binding_tab = binding_page_->group();
  binding_tab->copy_label("");
  panel_page_ = std::make_unique<PanelPage>(*this);
  panel_page_->build(builder);
  panel_tab = panel_page_->group();
  panel_tab->copy_label("");
  if (auto *items_group = panel_page_->items().group(); items_group != nullptr &&
      items_group->parent() != nullptr && profiles != nullptr &&
      profiles->parent() != nullptr) {
    items_group->parent()->remove(items_group);
    auto *sidebar_parent = profiles->parent();
    sidebar_parent->insert(*items_group, sidebar_parent->find(more_profile_button_) + 1);
  }
  automation = std::make_unique<LinuxAutomationEditor>(*this);
  visual = std::make_unique<LinuxVisualEditor>(*this);
  preview = new PanelPreview(270, 460, 775, 190, *this);
  // Keep preview and fields outside the list group's clip, immediately
  // after it in focus and accessibility reading order.
  if (preview != nullptr && cooldown_tab != nullptr) {
    content->remove(preview);
    content->insert(*preview, content->find(cooldown_tab) + 1);
    preview_heading_ = FormBuilder::heading("Preview");
    content->insert(*preview_heading_, content->find(preview));
  }
  if (cooldown_page_ && cooldown_page_->fields_group() != nullptr &&
      cooldown_tab != nullptr && preview != nullptr) {
    auto *fields_group = cooldown_page_->fields_group();
    cooldown_tab->remove(fields_group);
    content->insert(*fields_group, content->find(*preview) + 1);
  }
  if (visual && visual->group() != nullptr && binding_tab != nullptr) {
    content->remove(visual->group());
    content->insert(*visual->group(), content->find(binding_tab));
  }
  content->end();
  // Outside the content: the strip never scrolls away.
  status_pane_ = std::make_unique<StatusPane>(*this);
  status_pane_->build();
  content->position(0, EditorMenus::bar_height());
  window.end();
  window.resizable(content);
  // FLTK caches the resizable bounds at the first resize, so this must be set
  // before the first size: only the content below the menu bar should stretch.
  window.size_range(kit::scaled(main_client_min_width), kit::scaled(main_client_min_height));
  // Advanced visibility must be settled before the first size/relayout, or
  // the grow-only pass sizes rows that are about to hide.
  advanced_shown_ = load_editor_advanced_view();
  apply_advanced_view();
  {
    const int want_w = kit::scaled(1200);
    const int want_h = kit::scaled(800);
    window.size(std::min(want_w, Fl::w()), std::min(want_h, Fl::h()));
  }
  fit_main();
  window.callback([](Fl_Widget *, void *data) {
    // FLTK also sends an Esc that nothing used. It must not close the editor.
    if (Fl::callback_reason() == FL_REASON_CANCELLED) return;
    auto &app = *static_cast<EditorApp *>(data);
    app.close_window();
  }, this);
  accessibility = std::make_unique<EditorAccessibility>(*this);
  // The visible line follows every change, including the one that happens
  // while the editor is already open.
  accessibility->set_status_handler([this](const AccessibilityStatus &status) {
    status_pane_->set_accessibility(accessibility_status_line(status),
                                    status.state == AccessibilityStatusState::unavailable);
  });
  set_steady_timer_fault_handler(on_steady_timer_fault, this);
  on_steady_timer_fault(this);
  load_appearance(std::move(startup_appearance));
  if (!session.profiles().profiles.empty()) {
    if (const auto error = session.open(0)) report(StatusKind::failure, *error);
  } else if (session.profiles().error.empty()) {
    session.new_profile(); // an empty store has nothing else to show
  }
  refresh();
  if (session.is_draft())
    report(StatusKind::information, new_profile_status);
  else if (session.has_document())
    report(StatusKind::success, "Profile loaded. Explicit Save applies changes.");
  else
    report(StatusKind::failure,
           "No readable profiles. Press + to add one, or import a pack. " + session.profiles().error);
  query_status();
  if (!appearance_error_.empty()) report(StatusKind::warning, appearance_error_);
}

void EditorApp::redraw_preview() {
  if (preview) preview->redraw();
}

void EditorApp::fill_lists() {
  profiles->clear();
  const auto current = session.current_row();
  for (const auto &row : session.profiles().profiles)
    profiles->add(profile_list_text(row.profile.name,
                                    row.profile.game.executable_name,
                                    row.profile.enabled)
                      .c_str());
  // The open draft comes last, so row numbers still match the stored profiles.
  const bool draft = session.has_document() && session.is_draft();
  if (draft) {
    const auto &name = session.document().profile().name;
    profiles->add(((name.empty() ? "New profile" : name) + " (unsaved)").c_str());
  }
  profiles->value(current ? static_cast<int>(*current + 1) : draft ? profiles->size() : 0);
  panel_page_->clear_list();
  binding_page_->clear_list();
  if (!session.has_document()) {
    // fill_list clears its own browser; clearing here too would relayout twice.
    cooldown_page_->clear_list();
    panel_page_->clear_items();
    return;
  }
  const auto &profile = session.document().profile();
  if (!cooldown_index()) cooldown_id_ = profile.cooldowns.empty() ? "" : profile.cooldowns.front().id;
  if (!panel_index()) {
    panel_id_ = profile.panels.empty() ? "" : profile.panels.front().id;
    follow_cooldown();
  }
  cooldown_page_->fill_list(profile, cooldown_index());
  panel_page_->fill_list(profile, panel_index());
  if (binding_index_ >= static_cast<int>(profile.bindings.size())) binding_index_ = -1;
  binding_page_->fill_list(profile, binding_index_);
}

namespace {
// Fl_Tabs::deactivate cascaded to every tab page; Fl_Group does not, so page
// activation walks the subtree to keep effective (active_r) state identical.
void set_active_recursive(const Fl_Widget *widget, const bool active) {
  if (widget == nullptr) return;
  auto *mutable_widget = const_cast<Fl_Widget *>(widget);
  if (active)
    mutable_widget->activate();
  else
    mutable_widget->deactivate();
  if (const auto *group = widget->as_group())
    for (int i = 0; i < group->children(); ++i) set_active_recursive(group->child(i), active);
}
} // namespace

void EditorApp::update_menus() {
  if (menus) menus->update();
}

void EditorApp::refresh_forms() {
  if (automation) automation->refresh();
  if (visual) visual->refresh();
  if (main_pending_) return;
  if (!session.has_document()) {
    if (cooldown_groups_driven_) {
      cooldown_groups_shown_ = true;
      cooldown_groups_driven_ = false;
      apply_cooldown_group_visibility();
      // Hidden groups were laid out at zero height; returning them on
      // close needs a relayout or they stay zero-sized.
      relayout_main();
    }
    for (auto *page : {profile_tab, cooldown_tab, binding_tab, panel_tab,
                       cooldown_page_ ? cooldown_page_->fields_group() : nullptr})
      set_active_recursive(page, false);
    // The preview corner can hold it, outside its page.
    set_active_recursive(panel_page_->position_control(), false);
    profile_page_->show(nullptr);
    status_pane_->set_modules(StatusKind::information, "No open profile.");
    return;
  }
  for (auto *page : {profile_tab, cooldown_tab, binding_tab, panel_tab,
                     cooldown_page_ ? cooldown_page_->fields_group() : nullptr})
    set_active_recursive(page, true);
  set_active_recursive(panel_page_->position_control(), true);
  const auto &profile = session.document().profile();
  // Cascade activation must not undo fill_list's per-page deactivation
  // (for example the last-item Remove button and its reason).
  cooldown_page_->fill_list(profile, cooldown_index());
  panel_page_->fill_list(profile, panel_index());
  profile_page_->show(profile);
  cooldown_page_->show(profile, cooldown_index());
  panel_page_->show(profile, panel_index());
  // A document change (undo, item edit, load) re-derives the slot groups
  // from the selected panel item while the panel item drives them; typing
  // and list-only refreshes never reach here.
  sync_panel_item_cooldown_view();
  apply_cooldown_group_visibility();
  // A group restored after a close/reopen cycle can still carry the zero
  // height it was laid out with while hidden; recover its real size now.
  const bool stale_fields = cooldown_page_ && cooldown_page_->fields_group() &&
                            cooldown_groups_shown_ &&
                            cooldown_page_->fields_group()->h() == 0;
  const bool stale_visual = visual && visual->group() && cooldown_groups_shown_ &&
                            visual->group()->h() == 0;
  if (stale_fields || stale_visual) relayout_main();
  StatusKind modules_kind = StatusKind::information;
  std::string modules = "Modules and unsupported bindings are preserved.";
  const auto &document = session.document();
  if (document.has_unreadable_module()) {
    modules_kind = StatusKind::failure;
    modules += "\nUnreadable module: Save is blocked, not repaired by discarding data.";
  }
  if (!document.visual_error().empty()) {
    modules_kind = StatusKind::failure;
    modules += "\nVisual: " + document.visual_error();
  }
  if (!session.profiles().warning_text().empty()) {
    modules_kind = most_severe(modules_kind, StatusKind::warning);
    modules += "\n" + session.profiles().warning_text();
  }
  status_pane_->set_modules(modules_kind, modules);
}
} // namespace layerc::editor
