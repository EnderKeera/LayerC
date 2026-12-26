#include "editor_commands.hpp"
#include "appearance_window.hpp"
#include "binding_capture.hpp"
#include "cooldown_groups_window.hpp"
#include "diagnostics_window.hpp"
#include "shortcuts_window.hpp"
#include "editor_accessibility.hpp"
#include "editor_app.hpp"
#include "editor_menus.hpp"
#include "editor_scroll.hpp"
#include "editor_tools.hpp"
#include "options_window.hpp"
#include "platform/editor_appearance_store.hpp"
#include "hid_binding_dialog.hpp"
#include "profile_edit.hpp"
#include "profile_mutations.hpp"
#include "prompt_dialog.hpp"
#include "literal_text.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Menu_Item.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace layerc::editor {

void EditorApp::accept_capture(const std::string &id, const core::InputChord &chord) {
  std::size_t replaced = 0;
  const auto error = edit_fields([&](auto &profile) {
    // Ordinary capture never compacts generic HID bindings, on any
    // platform; the explicit HID command owns that path.
    replaced = replace_binding(profile, id, chord, BindingScope::keyboard_mouse);
  });
  changed(error);
  if (error) return;
  const bool gamepad = std::ranges::any_of(chord.tokens, [](const core::InputToken &token) {
    return token.device == core::InputDevice::controller;
  });
  const std::string kind = gamepad ? "gamepad" : "keyboard and mouse";
  const auto scope = replaced == 0 ? "Binding added; no earlier " + kind + " binding to replace. "
      : replaced == 1 ? "Binding replaced the earlier " + kind + " binding; other bindings kept. "
      : "Binding replaced " + std::to_string(replaced) + " earlier " + kind +
            " bindings; other bindings kept. ";
  report(StatusKind::success, scope + edit_status());
}

namespace {

using Context = EditorMenuContext;
constexpr unsigned profiles = context_bit(Context::profiles);
constexpr unsigned cooldowns = context_bit(Context::cooldowns);
constexpr unsigned bindings = context_bit(Context::bindings);
constexpr unsigned panels = context_bit(Context::panels);

constexpr std::size_t row_count =
    static_cast<std::size_t>(EditorCommand::count);

// A View command is an explicit navigation request, even when the target
// still owns focus after the user scrolled it out of the viewport.
bool focus_and_reveal(Fl_Widget &widget) {
  if (!widget.take_focus())
    return false;
  for (auto *parent = widget.parent(); parent; parent = parent->parent()) {
    if (auto *scroll = dynamic_cast<EditorScroll *>(parent))
      scroll->reveal(widget);
  }
  return true;
}

// Focus the first visible, editable control in a page group (recursing into
// nested field groups). Read-only outputs are skipped.
bool focus_first_input(Fl_Group *group) {
  if (group == nullptr)
    return false;
  for (int index = 0; index < group->children(); ++index) {
    auto *child = group->child(index);
    if (child == nullptr)
      continue;
    if (!child->visible())
      continue;
    if (auto *nested = child->as_group()) {
      if (focus_first_input(nested))
        return true;
      continue;
    }
    if (dynamic_cast<Fl_Output *>(child) != nullptr ||
        dynamic_cast<Fl_Multiline_Output *>(child) != nullptr)
      continue;
    if (dynamic_cast<Fl_Input *>(child) != nullptr ||
        dynamic_cast<Fl_Hold_Browser *>(child) != nullptr ||
        dynamic_cast<Fl_Choice *>(child) != nullptr ||
        dynamic_cast<Fl_Check_Button *>(child) != nullptr ||
        dynamic_cast<Fl_Button *>(child) != nullptr) {
      if (focus_and_reveal(*child))
        return true;
    }
  }
  return false;
}

std::optional<EditorRowTarget> confirm_removal(EditorApp &app, Context context) {
  if (!app.apply_fields()) return std::nullopt;
  app.session.end_text_edit();
  const auto target = EditorRowTarget::selected(app, context);
  if (!target) return std::nullopt;
  const auto &profile = app.session.document().profile();
  const bool panel = context == Context::panels;
  const auto name = review_text(panel ? profile.panels[*app.panel_index()].name
                                      : profile.cooldowns[*app.cooldown_index()].name);
  if (!confirm_prompt(app.main_window(), panel ? "Remove panel" : "Remove cooldown",
                      panel ? "Remove panel “" + name + "”? Module references can block this edit."
                            : "Remove cooldown “" + name + "”, its bindings and memberships?",
                      "Remove"))
    return std::nullopt;
  if (!target->current(app)) {
    app.report(StatusKind::warning, "The profile or selection changed. Nothing was removed.");
    return std::nullopt;
  }
  return target;
}

} // namespace

std::optional<EditorRowTarget>
EditorRowTarget::selected(const EditorApp &app, const EditorMenuContext context) {
  if (!app.session.has_document()) return std::nullopt;
  const auto &document = app.session.document();
  if (context == EditorMenuContext::panels) {
    if (const auto index = app.panel_index())
      return EditorRowTarget{context, document.path(), app.session.edit_generation(),
                             document.profile().panels[*index].id};
  } else if (context == EditorMenuContext::cooldowns) {
    if (const auto index = app.cooldown_index())
      return EditorRowTarget{context, document.path(), app.session.edit_generation(),
                             document.profile().cooldowns[*index].id};
  }
  return std::nullopt;
}

bool EditorRowTarget::current(const EditorApp &app) const {
  return selected(app, context) == *this;
}

// The single command table. Each row's lambdas are captureless so they decay to
// the plain function pointers the spec stores; being members of this friend
// struct lets them use EditorApp's private state.
struct EditorCommandRegistry {
  // Panel item actions mirror their sidebar buttons: the button's own
  // active_r() already encodes boundary, full, opaque and last-row state.
  template <auto PanelItemsControls::*button>
  static bool item_action_enabled(const EditorApp &app);
  static const std::array<EditorCommandSpec, row_count> &rows();
};

template <auto PanelItemsControls::*button>
bool EditorCommandRegistry::item_action_enabled(const EditorApp &app) {
  if (!app.panel_page_ || !app.session.has_document()) return false;
  const auto *action = app.panel_page_->items().*button;
  return action && action->active_r();
}

const std::array<EditorCommandSpec, row_count> &EditorCommandRegistry::rows() {
  static const std::array<EditorCommandSpec, row_count> table{{
      {EditorCommand::new_profile, "&File/&New profile", "&New profile",
       FL_CTRL | 'n', 0, 0, profiles, 0,
       +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         if (!app.may_leave()) return;
         app.session.new_profile();
         app.cooldown_id_.clear();
         app.panel_id_.clear();
         app.refresh();
         app.report(StatusKind::information, new_profile_status);
       }},
      {EditorCommand::duplicate, "&File/&Duplicate profile", "&Duplicate profile",
       windows_editor_keys ? 0 : (FL_CTRL | 'd'), 0, 0, profiles, profiles,
       +[](const EditorApp &app) {
         return app.session.has_document() && app.session.current_row().has_value();
       },
       +[](EditorApp &app) {
         if (!app.may_leave()) return;
         app.changed(app.session.duplicate_current());
       }},
      {EditorCommand::rename_profile, "&File/&Rename profile", "&Rename profile",
       0, 0, 0, profiles, profiles,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) { app.profile_page_->focus_name(); }},
      {EditorCommand::toggle_enabled, "&File/Turn &on profile",
       "Turn &on profile", 0, 0, 0, profiles, profiles,
       +[](const EditorApp &app) {
         return app.session.has_document() && app.session.current_row().has_value();
       },
       +[](EditorApp &app) {
         // Asking to save could not help: the field blocks that too.
         if (app.apply_field_buffers()) {
           app.report(StatusKind::failure,
                      "Finish the invalid field before turning the profile on or off.");
           return;
         }
         if (!app.may_leave(true)) return;
         const auto row = app.session.current_row();
         if (!row) {
           app.report(StatusKind::failure, "Save this draft before toggling it on disk.");
           return;
         }
         const auto outcome = app.session.set_enabled(
             *row, !app.session.document().profile().enabled,
             confirm_profile_upgrade);
         app.refresh();
         app.report(outcome.kind, outcome.text);
         app.query_status();
       }},
      {EditorCommand::delete_profile, "&File/De&lete profile...", "De&lete profile...", 0, 0,
       FL_MENU_DIVIDER, profiles, profiles,
       +[](const EditorApp &app) {
         return app.session.has_document() &&
                (app.session.is_draft() || app.session.current_row().has_value());
       },
       +[](EditorApp &app) {
         const bool draft = app.session.is_draft();
         if (!app.may_leave()) return;
         if (draft) {
           // Choosing Save kept the draft as a profile, so nothing is deleted.
           if (app.session.has_document() && !app.session.is_draft()) return;
           if (app.session.is_draft()) app.session.close_document();
           app.open_first_profile();
           app.report(StatusKind::success, "Draft discarded.");
           return;
         }
         if (!app.session.has_document()) return;
         if (!confirm_prompt(app.main_window(), "Delete profile",
                             recycle_bin_supported()
                                 ? "Move '" + app.session.document().profile().name +
                                       "' to the Recycle Bin?"
                                 : "Delete this profile, all modules and recovery copies?\n"
                                   "This cannot be undone.",
                             "Delete"))
           return;
         const auto outcome = app.session.delete_current();
         app.open_first_profile();
         app.report(outcome.kind, outcome.text);
         app.query_status();
       }},
      {EditorCommand::save, "&File/&Save", "&Save", FL_CTRL | 's', 0, 0,
       profiles, 0,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) { (void)app.save(); }},
      {EditorCommand::save_as, "&File/Save &as...", "Save &as...",
       FL_CTRL | FL_SHIFT | 's', 0, FL_MENU_DIVIDER, 0, 0,
       +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Open a profile before Save As.");
           return;
         }
         if (!app.apply_fields() || !app.automation_text_accepted()) return;
         const auto current = app.session.document().profile().name;
         PromptRequest request;
         request.owner = app.main_window();
         request.title = "Save profile as";
         request.text = "Save the open profile, with its modules, as a new profile named:";
         request.buttons = {"OK", "Cancel"};
         request.input = current + " (copy)";
         const auto answer = run_prompt(request);
         if (answer.button != 0) return;
         const std::string &chosen_name = answer.input;
         if (chosen_name.empty()) {
           app.report(StatusKind::failure, "Save As needs a profile name.");
           return;
         }
         const std::string chosen(chosen_name);
         // Only now: Cancel must leave the pending automation text pending.
         if (!app.apply_fields(false, true)) return;
         if (const auto error = app.session.duplicate_current()) {
           app.report(StatusKind::failure, *error);
           app.refresh();
           return;
         }
         if (const auto error =
                 app.session.edit([&](auto &profile) { profile.name = chosen; })) {
           app.report(StatusKind::failure, *error);
           app.refresh();
           return;
         }
         app.refresh();
         (void)app.save();
       }},
      {EditorCommand::import_profiles, "&File/&Import pack or JSON...", "&Import pack or JSON...",
       FL_CTRL | 'o', 0, 0, profiles, 0,
       +[](const EditorApp &) { return true; },
       +[](EditorApp &app) { app.import_profiles(); }},
      {EditorCommand::export_json, "&File/Export &JSON...", "Export &JSON...",
       FL_CTRL | FL_SHIFT | 'e', 0, 0, profiles, 0,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Create or select a profile first.");
           return;
         }
         app.export_profile(false);
       }},
      {EditorCommand::export_pack, "&File/Export &pack...", "Export &pack...",
       FL_CTRL | FL_ALT | FL_SHIFT | 'e', 0, FL_MENU_DIVIDER, profiles, 0,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Create or select a profile first.");
           return;
         }
         app.export_profile(true);
       }},
      {EditorCommand::open_folder, "&File/Open profiles &folder",
       "Open profiles &folder", 0, 0, FL_MENU_DIVIDER, 0, 0,
       +[](const EditorApp &) { return true; },
       +[](EditorApp &app) { app.open_profiles_folder(); }},
      {EditorCommand::close, "&File/E&xit", "E&xit", FL_CTRL | 'q', 0, 0, 0, 0,
       +[](const EditorApp &) { return true; },
       +[](EditorApp &app) { app.close_window(); }},
      {EditorCommand::undo, "&Edit/&Undo", "&Undo", FL_CTRL | 'z', 0, 0, 0, 0,
       +[](const EditorApp &app) {
         return app.session.has_document() &&
                (app.pending_fields() || app.session.can_undo());
       },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Create or select a profile first.");
           return;
         }
         if (app.pending_fields()) {
           app.discard_fields();
           app.report(StatusKind::failure, "Invalid field edit discarded.");
           return;
         }
         app.session.end_text_edit();
         const bool done = app.session.undo();
         app.refresh();
         app.report(done ? StatusKind::success : StatusKind::information,
                    done ? "History restored. " + app.edit_status()
                         : "No history in that direction.");
       }},
      {EditorCommand::redo, "&Edit/&Redo", "&Redo", FL_CTRL | FL_SHIFT | 'z',
       FL_CTRL | 'y', FL_MENU_DIVIDER, 0, 0,
       +[](const EditorApp &app) {
         return app.session.has_document() && !app.pending_fields() &&
                app.session.can_redo();
       },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Create or select a profile first.");
           return;
         }
         if (app.pending_fields()) {
           app.discard_fields();
           app.report(StatusKind::failure, "Invalid field edit discarded.");
           return;
         }
         app.session.end_text_edit();
         const bool done = app.session.redo();
         app.refresh();
         app.report(done ? StatusKind::success : StatusKind::information,
                    done ? "History restored. " + app.edit_status()
                         : "No history in that direction.");
       }},
      {EditorCommand::rename, nullptr, "Rename", FL_F + 2, 0, 0, 0, 0,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) {
         const auto *focus = Fl::focus();
         const bool profile = focus == app.profiles || app.profile_page_->owns(focus);
         if (!profile && app.cooldown_index())
           app.cooldown_page_->focus_name();
         else
           app.profile_page_->focus_name();
       }},
      {EditorCommand::add_cooldown, "&Edit/&Add cooldown", "&Add cooldown", 0,
       0, 0, cooldowns, 0,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Create or select a profile first.");
           return;
         }
         if (!app.apply_fields()) return;
         app.session.end_text_edit();
         std::string id;
         const auto error =
             app.session.edit([&](auto &profile) { id = add_cooldown(profile); });
         if (!error) {
           app.cooldown_id_ = std::move(id);
           app.follow_cooldown();
           app.cooldown_selection_explicit();
         }
         app.changed(error);
         if (!error)
           app.report(StatusKind::success,
               "Cooldown added with an unused keyboard binding; Capture key can change it.");
       }},
      {EditorCommand::duplicate_cooldown, "&Edit/Duplicate &cooldown",
       "Duplicate &cooldown", windows_editor_keys ? (FL_CTRL | 'd') : 0, 0, 0,
       cooldowns, cooldowns,
       +[](const EditorApp &app) { return app.cooldown_index().has_value(); },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Create or select a profile first.");
           return;
         }
         if (!app.apply_fields()) return;
         app.session.end_text_edit();
         std::string id;
         const auto error = app.session.edit(
             [&](auto &profile) { id = duplicate_cooldown(profile, app.cooldown_id_); });
         if (!error && id.empty()) {
           app.report(StatusKind::failure, "Select a cooldown to duplicate.");
           return;
         }
         if (!error) {
           app.cooldown_id_ = std::move(id);
           app.follow_cooldown();
           app.cooldown_selection_explicit();
         }
         app.changed(error);
         if (!error)
           app.report(StatusKind::success,
               "Cooldown duplicated with an unused key; Capture key can change it.");
       }},
      {EditorCommand::rename_cooldown, "&Edit/Re&name cooldown", "Re&name cooldown",
       0, 0, 0, cooldowns, cooldowns,
       +[](const EditorApp &app) { return app.cooldown_index().has_value(); },
       +[](EditorApp &app) { app.cooldown_page_->focus_name(); }},
      {EditorCommand::delete_cooldown, "&Edit/Re&move cooldown...",
       "Re&move cooldown...", 0, 0, 0, cooldowns, cooldowns,
       +[](const EditorApp &app) {
         return app.cooldown_index().has_value() &&
                !*cooldown_removal_reason(app.session.document().profile().cooldowns.size());
       },
       +[](EditorApp &app) {
         const auto target = confirm_removal(app, Context::cooldowns);
         if (!target) return;
         const auto row = app.cooldown_index();
         const auto error = app.session.remove_cooldown(target->id);
         const auto &left = app.session.document().profile().cooldowns;
         if (!error && row && !left.empty()) {
           // The row above the removed one, or the new first row.
           app.cooldown_id_ = left[std::min(*row > 0 ? *row - 1 : 0, left.size() - 1)].id;
           app.follow_cooldown();
         }
         app.changed(error);
       }},
      {EditorCommand::cooldown_groups, "&Edit/Edit gr&oups...",
       "Edit gr&oups...", 0, 0, FL_MENU_DIVIDER, cooldowns, 0,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) {
         if (!app.session.has_document() || !app.apply_fields()) return;
         Fl_Widget_Tracker focus(Fl::focus());
         bool applied{};
         {
           CooldownGroupsDialog dialog(app.session, &app.window, app.accessibility.get());
           dialog.run();
           applied = dialog.applied;
         }
         if (auto *widget = focus.widget(); widget && app.window.contains(widget))
           (void)widget->take_focus();
         if (applied)
           app.changed(std::nullopt);
         else
           app.report(StatusKind::information, "Cooldown groups unchanged.");
       }},
      {EditorCommand::add_item, "&Edit/Add &item...", "&Add...",
       0, 0, 0, context_bit(EditorMenuContext::panel_items), 0,
       &item_action_enabled<&PanelItemsControls::add_>,
       +[](EditorApp &app) {
         if (app.panel_page_) app.panel_page_->items().edit(true);
       }},
      {EditorCommand::edit_item, "&Edit/&Edit item...", "&Edit...",
       0, 0, 0, context_bit(EditorMenuContext::panel_items),
       context_bit(EditorMenuContext::panel_items),
       &item_action_enabled<&PanelItemsControls::edit_>,
       +[](EditorApp &app) {
         if (app.panel_page_) app.panel_page_->items().edit(false);
       }},
      {EditorCommand::move_item_up, "&Edit/Move u&p", "Move u&p",
       0, 0, 0, context_bit(EditorMenuContext::panel_items),
       context_bit(EditorMenuContext::panel_items),
       &item_action_enabled<&PanelItemsControls::up_>,
       +[](EditorApp &app) {
         if (app.panel_page_) app.panel_page_->items().move(-1);
       }},
      {EditorCommand::move_item_down, "&Edit/Move &down", "Move &down",
       0, 0, 0, context_bit(EditorMenuContext::panel_items),
       context_bit(EditorMenuContext::panel_items),
       &item_action_enabled<&PanelItemsControls::down_>,
       +[](EditorApp &app) {
         if (app.panel_page_) app.panel_page_->items().move(1);
       }},
      {EditorCommand::remove_item, "&Edit/Remo&ve item...", "Remo&ve...",
       0, 0, FL_MENU_DIVIDER, context_bit(EditorMenuContext::panel_items),
       context_bit(EditorMenuContext::panel_items),
       &item_action_enabled<&PanelItemsControls::remove_>,
       +[](EditorApp &app) {
         if (app.panel_page_) app.panel_page_->items().remove();
       }},
      {EditorCommand::split_bars, "&Edit/Split grouped &bars",
       "Split grouped &bars", 0, 0, FL_MENU_DIVIDER, 0, 0,
       +[](const EditorApp &app) {
         return app.session.has_document() &&
                std::ranges::any_of(app.session.document().profile().panels,
                    [](const auto &panel) { return can_split_grouped_bar(panel); });
       },
       +[](EditorApp &app) {
         if (!app.apply_fields()) return;
         std::optional<std::size_t> first;
         const auto error = app.session.edit([&](auto &profile) {
           first = split_grouped_bars(profile, app.preview->h());
         });
         if (error) {
           app.changed(error);
           return;
         }
         if (!first) {
           app.report(StatusKind::information, "Bars are already independent; nothing was split.");
           return;
         }
         app.panel_id_ = app.session.document().profile().panels[*first].id;
         app.follow_panel();
         app.changed(std::nullopt);
         app.report(StatusKind::success, "Split grouped bars into independently positioned cooldown "
                    "bars. " +
                    app.edit_status());
       }},
      {EditorCommand::add_keyboard, "&Edit/Bindin&gs/Add &key", "Add &key", 0, 0, 0,
       bindings, 0,
       +[](const EditorApp &app) {
         return app.binding_tab && app.binding_tab->visible() && app.cooldown_index().has_value();
       },
       +[](EditorApp &app) {
         const auto selected = app.cooldown_index();
         if (!selected) return;
         const auto &items = app.session.document().profile().cooldowns;
         if (*selected >= items.size()) return;
         const auto id = items[*selected].id;
         core::InputChord chord;
         const auto code = parse_count(app.binding_page_->key_code(), 1,
                                       std::numeric_limits<std::uint16_t>::max());
         if (!code) {
           app.report(StatusKind::failure, "Use a physical scan code from 1 to 65535, or focused capture.");
           return;
         }
         chord.tokens.push_back(
             core::InputToken{core::InputDevice::keyboard,
                              static_cast<std::uint16_t>(*code), 0});
         app.changed(app.edit_fields(
             [&](auto &profile) { add_binding(profile, id, std::move(chord)); }));
       }},
      {EditorCommand::add_mouse, "&Edit/Bindin&gs/Add &mouse", "Add &mouse", 0, 0, 0,
       bindings, 0,
       +[](const EditorApp &app) {
         return app.binding_tab && app.binding_tab->visible() && app.cooldown_index().has_value();
       },
       +[](EditorApp &app) {
         const auto selected = app.cooldown_index();
         if (!selected) return;
         const auto &items = app.session.document().profile().cooldowns;
         if (*selected >= items.size()) return;
         const auto id = items[*selected].id;
         core::InputChord chord;
         static constexpr std::uint16_t codes[]{1, 2, 3, 4, 5, 6, 7};
         const auto button = app.binding_page_->mouse();
         if (button < 0 || button >= 7) return;
         chord.tokens.push_back(
             core::InputToken{core::InputDevice::mouse, codes[button], 0});
         app.changed(app.edit_fields(
             [&](auto &profile) { add_binding(profile, id, std::move(chord)); }));
       }},
      {EditorCommand::capture_binding, "&Edit/Bindin&gs/&Capture key...",
       "&Capture key...", 0, 0, 0, bindings, 0,
       +[](const EditorApp &app) {
         return app.session.has_document() && app.cooldown_index().has_value();
       },
       +[](EditorApp &app) {
         const auto selected = app.cooldown_index();
         if (!selected) return;
         const auto &items = app.session.document().profile().cooldowns;
         if (*selected >= items.size()) return;
         const auto id = items[*selected].id;
         Fl_Widget_Tracker focus(Fl::focus());
         const auto captured = capture_focused_binding(&app.window, app.accessibility.get());
         if (auto *widget = focus.widget(); widget && app.window.contains(widget))
           (void)widget->take_focus();
         if (captured) app.accept_capture(id, *captured);
       }},
      {EditorCommand::capture_hid_binding,
       hid_binding_capture_available() ? "&Edit/Bindin&gs/&HID binding..." : nullptr,
       "&HID binding...", 0, 0, 0, hid_binding_capture_available() ? bindings : 0U, 0,
       +[](const EditorApp &app) {
         return hid_binding_capture_available() && app.session.has_document() &&
                app.cooldown_index().has_value();
       },
       +[](EditorApp &app) {
         if (!app.apply_fields()) return;
         const auto selected = app.cooldown_index();
         if (!selected) return;
         const auto &profile = app.session.document().profile();
         if (*selected >= profile.cooldowns.size()) return;
         if (profile.hid_bindings.size() >= core::max_hid_bindings) {
           app.report(StatusKind::failure,
                      "This profile already has the maximum number of HID bindings.");
           return;
         }
         const auto id = profile.cooldowns[*selected].id;
         const auto generation = app.session.edit_generation();
         auto capture = make_hid_binding_capture();
         if (!capture) return;
         const bool accepted = capture_hid_binding(*capture, app.appearance_,
             app.main_window(),
             [&](const core::HidControlBinding &binding, const bool replace)
                 -> std::optional<std::string> {
               if (app.session.edit_generation() != generation)
                 return "The profile changed while this dialog was open. Cancel and reopen it.";
               return app.session.add_hid_binding(id, binding, [&] {
                 return capture->assign_slot(binding.device, replace);
               });
             },
             [&](Fl_Widget *source, const std::string &message) {
               if (app.accessibility) app.accessibility->announce(source, message);
             });
         if (accepted) {
           app.refresh();
           app.report(StatusKind::success, "HID binding added. " + app.edit_status());
         }
       }},
      {EditorCommand::delete_binding, "&Edit/Bindin&gs/&Remove binding",
       "&Remove binding", 0, 0, 0, bindings, bindings,
       +[](const EditorApp &app) {
         return app.binding_tab && app.binding_tab->visible() && app.session.has_document() &&
                app.binding_index_ >= 0 &&
                static_cast<std::size_t>(app.binding_index_) <
                    app.session.document().profile().bindings.size();
       },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Create or select a profile first.");
           return;
         }
         if (app.binding_index_ >= 0)
           app.changed(app.edit_fields([&](auto &profile) {
             (void)remove_binding(profile, static_cast<std::size_t>(app.binding_index_));
           }));
       }},
      {EditorCommand::add_panel, "&Edit/Pane&ls/&Add panel", "&Add panel", 0, 0, 0,
       panels, 0,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Create or select a profile first.");
           return;
         }
         if (!app.apply_fields()) return;
         app.session.end_text_edit();
         std::string id;
         const auto error =
             app.session.edit([&](auto &profile) { id = add_panel(profile); });
         if (!error) {
           app.panel_id_ = std::move(id);
           app.follow_panel();
         }
         app.changed(error);
       }},
      {EditorCommand::delete_panel, "&Edit/Pane&ls/&Remove panel...",
       "&Remove panel...", 0, 0, 0, panels, panels,
       +[](const EditorApp &app) { return app.panel_index().has_value(); },
       +[](EditorApp &app) {
         if (const auto target = confirm_removal(app, Context::panels))
           app.changed(app.session.edit(
               [&](auto &profile) { (void)remove_panel(profile, target->id); }));
       }},
      {EditorCommand::panel_colors, "&Edit/Pane&ls/Choose &colors...",
       "Choose &colors...", 0, 0, 0, panels, panels,
       +[](const EditorApp &app) { return app.panel_index().has_value(); },
       +[](EditorApp &app) { app.panel_page_->choose_colors(); }},
      {EditorCommand::position, "&Edit/Pane&ls/&Position on window",
       "&Position on window", 0, 0, 0, panels, 0,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) {
         if (!app.session.has_document()) {
           app.report(StatusKind::failure, "Create or select a profile first.");
           return;
         }
         app.position_command();
       }},
      {EditorCommand::profile_page, nullptr, "Focus profile", FL_CTRL | '1',
       0, 0, 0, 0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         // The profile starts the form: show the headings and the preview's
         // button above it too, not just the field.
         app.content->scroll_to(app.content->xposition(), 0);
         focus_first_input(app.profile_tab);
       }},
      {EditorCommand::cooldown_page, nullptr, "Focus cooldowns",
       FL_CTRL | '2', 0, 0, 0, 0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         app.cooldown_selection_explicit();
         if (!focus_first_input(app.cooldown_page_->fields_group()))
           focus_first_input(app.cooldown_tab);
       }},
      {EditorCommand::binding_page, nullptr, "Focus bindings",
       FL_CTRL | '3', 0, 0, 0, 0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         app.cooldown_selection_explicit();
         if (!app.advanced_shown()) {
           app.report(StatusKind::information,
                      "Show advanced settings to edit the binding list.");
           focus_and_reveal(*app.cooldown_page_->capture_key_button());
           return;
         }
         focus_first_input(app.binding_tab);
       }},
      {EditorCommand::panel_page, nullptr, "Focus panels", FL_CTRL | '4', 0,
       0, 0, 0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) { focus_first_input(app.panel_tab); }},
      {EditorCommand::visual_page, nullptr, "Focus visual", FL_CTRL | '6', 0,
       0, 0, 0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         if (app.visual) {
           app.cooldown_selection_explicit();
           app.visual->refresh();
           focus_first_input(app.visual->group());
         }
       }},
      {EditorCommand::advanced_view, "&View/Show &advanced settings",
       "Show &advanced settings", FL_CTRL | FL_SHIFT | 'a', 0,
       FL_MENU_TOGGLE | FL_MENU_DIVIDER, 0, 0,
       +[](const EditorApp &) { return true; },
       +[](EditorApp &app) { app.set_advanced_shown(!app.advanced_shown()); }},
      {EditorCommand::options, "&Tools/&Options...", "&Options...", FL_CTRL | ',',
       0, 0, 0, 0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         if (editor_options_supported()) show_options_dialog(app);
         else show_text_dialog(*app.main_window(), "Options — LayerE", options_text());
       }},
      {EditorCommand::appearance, "&Tools/A&ppearance...", "A&ppearance...", 0, 0,
       0, 0, 0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         const bool replace = !app.appearance_error_.empty();
         if (replace) {
           if (!confirm_prompt(app.main_window(), "Editor appearance",
                               app.appearance_error_ + "\n" + appearance_replacement_prompt(),
                               "Continue"))
             return;
         }
         const auto chosen = edit_editor_appearance(
             app.appearance_, app.window, app.profiles, app.preview, app.accessibility.get(),
             [replace, &app](const EditorAppearance &appearance) -> std::optional<std::string> {
               auto failure = save_platform_appearance(appearance, replace);
               if (!failure) return std::nullopt;
               if (failure->unreadable) app.appearance_error_ = failure->text;
               return failure->text;
             });
         if (!chosen) {
           app.report(StatusKind::information, "Appearance unchanged.");
           return;
         }
         app.appearance_ = *chosen;
         app.appearance_error_.clear();
         app.relayout_main();
         app.report(StatusKind::success, "Appearance saved: " +
                    std::string(theme_label(app.appearance_.theme)) + ".");
       }},
      {EditorCommand::automation, "&Tools/&Automation...", "&Automation...", 0, 0,
       FL_MENU_DIVIDER, 0, 0,
       +[](const EditorApp &app) { return app.session.has_document(); },
       +[](EditorApp &app) {
         if (app.automation) app.automation->show();
       }},
      {EditorCommand::tasks, "&Tools/Detected &tasks...", "Detected &tasks...",
       FL_CTRL | 't', 0, 0, 0, 0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) { app.show_tasks(); }},
      {EditorCommand::refresh, "&Tools/LayerD &status", "LayerD &status", 0, 0, 0,
       0, 0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) { app.query_status(); }},
      {EditorCommand::diagnostics, "&Tools/Runtime &diagnostics...",
       "Runtime &diagnostics...", 0, 0, 0, 0, 0,
       +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         if (!app.diagnostics) app.diagnostics = std::make_unique<DiagnosticsWindow>();
         app.diagnostics->show();
       }},
      {EditorCommand::shortcuts_help, "&Help/&Keyboard shortcuts",
       "&Keyboard shortcuts", FL_F + 1, 0, FL_MENU_DIVIDER, 0, 0,
       +[](const EditorApp &) { return true; },
       +[](EditorApp &app) { show_shortcuts_dialog(*app.main_window()); }},
      {EditorCommand::about, "&Help/&About LayerC Editor", "&About LayerC Editor", 0, 0, 0, 0,
       0, +[](const EditorApp &) { return true; },
       +[](EditorApp &app) {
         if (show_about_dialog(*app.main_window(), app.daemon_report(),
                               app.status_pane_->accessibility_text()))
           app.report(StatusKind::information, "Version and diagnostics details copied.");
       }},
  }};
  return table;
}

std::span<const EditorListShortcut> editor_list_shortcuts() {
  static constexpr unsigned lists = profiles | cooldowns | bindings | context_bit(Context::panels) |
                                    context_bit(Context::panel_items);
  static constexpr EditorListShortcut table[]{
      {FL_Delete, "Delete", "Delete the selected profile", profiles, EditorCommand::delete_profile},
      {FL_Delete, "Delete", "Remove the selected cooldown", cooldowns, EditorCommand::delete_cooldown},
      {FL_SHIFT | (FL_F + 10), "Shift+F10", "Open the focused list's context menu", lists, std::nullopt},
      {FL_Menu, "Menu", "Open the focused list's context menu", lists, std::nullopt},
  };
  const std::span<const EditorListShortcut> shortcuts{table};
  // Only Windows offers the two Delete shortcuts at the start of the table.
  return windows_editor_keys ? shortcuts : shortcuts.subspan(2);
}

std::span<const EditorCommandSpec> editor_command_specs() {
  return EditorCommandRegistry::rows();
}

const EditorCommandSpec &command_spec(const EditorCommand command) {
  const auto &rows = EditorCommandRegistry::rows();
  const auto index = static_cast<std::size_t>(command);
  if (index < rows.size()) return rows[index];
  return rows.front();
}

bool command_enabled(const EditorApp &app, const EditorCommand command) {
  const auto &spec = command_spec(command);
  return spec.enabled == nullptr || spec.enabled(app);
}

void run_command(EditorApp &app, const EditorCommand command) {
  const auto &spec = command_spec(command);
  if (!command_enabled(app, command) || spec.run == nullptr) return;
  spec.run(app);
}

std::vector<ShortcutHelpRow> shortcut_help() {
  using Group = ShortcutGroup;
  std::vector<ShortcutHelpRow> rows;
  for (const auto &spec : editor_command_specs()) {
    if (!spec.shortcut && !spec.alternate_shortcut) continue;
    const std::string_view path = spec.menu_path ? spec.menu_path : "";
    const auto menu = path.substr(0, path.find('/'));
    // F2 and the group focus shortcuts have no menu row.
    Group group = Group::view_tools_help;
    if (menu == "&File") group = Group::file;
    else if (menu == "&Edit" || spec.command == EditorCommand::rename) group = Group::edit;
    std::string action = spec.label ? spec.label : "";
    std::erase(action, '&');
    for (const int key : {spec.shortcut, spec.alternate_shortcut})
      if (key) rows.push_back({group, fl_shortcut_label(static_cast<unsigned>(key)), action});
  }
  for (const auto &item : editor_list_shortcuts())
    rows.push_back({Group::list, item.keys, item.label});
  rows.insert(rows.end(), {
      {Group::list, "Arrow keys", "Move the selection in a list"},
      {Group::list, "Page Up", "Move up a page in a list"},
      {Group::list, "Page Down", "Move down a page in a list"},
      {Group::list, "Home", "Move to the first row of a list"},
      {Group::list, "End", "Move to the last row of a list"},
      {Group::list, "Letters", "Move to the next row that starts with the typed text"},
      {Group::list, "F2", "Edit the selected panel item"},
      {Group::list, "Delete", "Remove the selected panel item"},
      {Group::field_or_preview, "Up / Down", "Step the focused number (hold Shift for a larger step)"},
      {Group::field_or_preview, "Arrow keys", "Nudge the selected bar one target pixel (Shift: ten)"},
      {Group::field_or_preview, "Esc", "Put a bar back while dragging it in the preview"},
      {Group::field_or_preview, "F4", "Open the focused drop-down"},
      {Group::field_or_preview, "Alt+Down", "Open the focused drop-down"},
      {Group::field_or_preview, "Tab", "Move to the next field"},
      {Group::field_or_preview, "Shift+Tab", "Move to the previous field"},
      {Group::field_or_preview, "Alt+letter", "Jump to the underlined control"},
      {Group::menus, "Alt", "Go to the menu bar"},
      {Group::menus, "F10", "Go to the menu bar"},
      {Group::menus, "Alt+letter", "Open the menu with the underlined letter"},
      {Group::menus, "Arrow keys", "Move through the menus"},
      {Group::menus, "Enter", "Open the menu or run the command"},
      {Group::menus, "Esc", "Close the menu"},
      {Group::view_tools_help, "Ctrl+Plus", "Increase text size"},
      {Group::view_tools_help, "Ctrl+Minus", "Decrease text size"},
      {Group::view_tools_help, "Ctrl+0", "Reset text size"},
  });
  std::stable_sort(rows.begin(), rows.end(),
                   [](const auto &a, const auto &b) { return a.group < b.group; });
  return rows;
}

} // namespace layerc::editor
