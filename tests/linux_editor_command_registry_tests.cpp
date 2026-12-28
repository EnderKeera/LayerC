// The Linux editor command table: completeness, order, the menu/context truth
// tables and the derived help text.
#include "editor_commands.hpp"
#include "editor_menus.hpp"
#include "editor_test_environment.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/profile_store.hpp"
#include "linux_editor_test_access.hpp"
#include "platform/hid_binding_capture.hpp"
#include "platform/services.hpp"
#include "profile_edit.hpp"
#include "test_support.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Menu_Item.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

namespace {

using layerc::editor::EditorCommand;
using layerc::editor::EditorMenuContext;
using layerc::test::expect;

constexpr unsigned profiles = layerc::editor::context_bit(EditorMenuContext::profiles);
constexpr unsigned cooldowns = layerc::editor::context_bit(EditorMenuContext::cooldowns);
constexpr unsigned bindings = layerc::editor::context_bit(EditorMenuContext::bindings);
constexpr unsigned panels = layerc::editor::context_bit(EditorMenuContext::panels);
constexpr unsigned panel_items = layerc::editor::context_bit(EditorMenuContext::panel_items);

// The menu bar item paths in bar order: the four-menu map (File, Edit with
// nested Bindings/Panels, Tools, Help). The Windows HID row joins
// after Capture key... and is not part of this baseline.
constexpr std::array<std::string_view, 41> menu_path_baseline{"&File/&New profile",
                                                              "&File/&Duplicate profile",
                                                              "&File/&Rename profile",
                                                              "&File/Turn &on profile",
                                                              "&File/De&lete profile...",
                                                              "&File/&Save",
                                                              "&File/Save &as...",
                                                              "&File/&Import pack or JSON...",
                                                              "&File/Export &JSON...",
                                                              "&File/Export &pack...",
                                                              "&File/Open profiles &folder",
                                                              "&File/E&xit",
                                                              "&Edit/&Undo",
                                                              "&Edit/&Redo",
                                                              "&Edit/&Add cooldown",
                                                              "&Edit/Duplicate &cooldown",
                                                              "&Edit/Re&name cooldown",
                                                              "&Edit/Re&move cooldown...",
                                                              "&Edit/&Sound cues...",
                                                              "&Edit/Edit gr&oups...",
                                                              "&Edit/Add &item...",
                                                              "&Edit/&Edit item...",
                                                              "&Edit/Au&tomate item...",
                                                              "&Edit/Move u&p",
                                                              "&Edit/Move &down",
                                                              "&Edit/Remo&ve item...",
                                                              "&Edit/Split grouped &bars",
                                                              "&Edit/Bindin&gs/Add &key",
                                                              "&Edit/Bindin&gs/Add &mouse",
                                                              "&Edit/Bindin&gs/&Capture key...",
                                                              "&Edit/Bindin&gs/&Remove binding",
                                                              "&Edit/Pane&ls/&Add panel",
                                                              "&Edit/Pane&ls/&Remove panel...",
                                                              "&Edit/Pane&ls/Choose &colors...",
                                                              "&Edit/Pane&ls/&Position on window",
                                                              "&Tools/&Options...",
                                                              "&Tools/&Automation...",
                                                              "&Tools/Detected &tasks...",
                                                              "&Tools/Runtime &diagnostics...",
                                                              "&Help/&Keyboard shortcuts",
                                                              "&Help/&About LayerC Editor"};

// contexts and target contexts per command, in table order (the HID row is
// skipped by the check, matching the menu baseline).
constexpr std::array<std::pair<unsigned, unsigned>, 48> context_baseline{{
    {profiles, 0},
    {profiles, profiles},
    {profiles, profiles},
    {profiles, profiles},
    {profiles, profiles},
    {profiles, 0},
    {0, 0},
    {profiles, 0},
    {profiles, 0},
    {profiles, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {cooldowns, 0},
    {cooldowns, cooldowns},
    {cooldowns, cooldowns},
    {cooldowns, cooldowns},
    {cooldowns, cooldowns},
    {cooldowns, 0},
    {panel_items, 0},
    {panel_items, panel_items},
    {panel_items, panel_items},
    {panel_items, panel_items},
    {panel_items, panel_items},
    {panel_items, panel_items},
    {0, 0},
    {bindings, 0},
    {bindings, 0},
    {bindings, 0},
    {bindings, bindings},
    {panels, 0},
    {panels, panels},
    {panels, panels},
    {panels, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
    {0, 0},
}};

// Checks one popup and those nested in it, and returns how many there were.
int check_access_keys(const Fl_Menu_Item *item, const std::string &popup) {
  std::string keys;
  int popups = 1;
  for (; item && item->label(); item = item->next()) {
    const std::string_view label = item->label();
    const auto mark = label.find('&');
    if (mark != std::string_view::npos && mark + 1 < label.size())
      keys.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(label[mark + 1]))));
    if (item->submenu()) popups += check_access_keys(item + 1, popup + " > " + std::string(label));
  }
  std::ranges::sort(keys);
  expect(!keys.empty() && std::ranges::adjacent_find(keys) == keys.end(),
         "access keys are unique within " + popup + ": " + keys);
  return popups;
}

// Reads the live menus: Turn on / Turn off and the context menus relabel
// commands, and Text size never appears in the command table.
void access_keys_are_unique_in_every_popup() {
  namespace editor = layerc::editor;
  for (const bool enabled : {true, false}) {
    const layerc::test::EditorTestEnvironment environment("layerc-access-keys",
                                                          layerc::test::EditorTestScope::widget);
    auto profile = editor::make_new_profile();
    profile.game.executable_name = "fixture.exe";
    profile.enabled = enabled;
    if (!expect(layerc::platform::write_profile_file(layerc::platform::profile_directory() /
                                                         "fixture.json",
                                                     layerc::core::serialize_profile_json(profile))
                    .ok(),
                "store the private access-key fixture"))
      return;
    editor::EditorApp app;
    app.build();
    auto *menus = editor::EditorAppTestAccess::menus(app);
    if (!expect(menus && app.session.has_document() &&
                    app.session.document().profile().enabled == enabled,
                "the editor opened the access-key fixture"))
      return;
    menus->update();
    auto &bar = menus->bar();
    expect((bar.find_item("&File/Turn &off profile") != nullptr) == enabled &&
               (bar.find_item("&File/Turn &on profile") != nullptr) == !enabled,
           "the File menu offers the opposite of the saved state");
    const std::string state = enabled ? " (profile on)" : " (profile off)";
    // The bar, its four menus, and Bindings and Panels inside them.
    expect(check_access_keys(bar.menu(), "the menu bar" + state) == 7,
           "every menu bar popup was checked");
    Fl_Group::current(nullptr);
    Fl_Menu_Button menu(0, 0, 0, 0);
    for (const auto &[context, title] : {std::pair{EditorMenuContext::profiles, "Profiles"},
                                         std::pair{EditorMenuContext::cooldowns, "Cooldowns"},
                                         std::pair{EditorMenuContext::bindings, "Bindings"},
                                         std::pair{EditorMenuContext::panels, "Panels"},
                                         std::pair{EditorMenuContext::panel_items, "Panel items"}})
      for (const bool has_target : {true, false}) {
        menus->configure_context(menu, context, has_target);
        (void)check_access_keys(menu.menu(), std::string(title) + " context menu" +
                                                 (has_target ? " on a row" : " on empty space") +
                                                 state);
      }
  }
}

} // namespace

void linux_editor_shortcuts_columns() {
  using namespace layerc::editor;
  using Group = ShortcutGroup;
  const auto rows = shortcut_help();
  const auto has = [&](Group group, std::string_view keys, std::string_view action) {
    return std::ranges::count_if(rows, [&](const ShortcutHelpRow &row) {
             return row.group == group && row.keys == keys && row.action == action;
           }) == 1;
  };
  expect(std::ranges::is_sorted(rows, {}, &ShortcutHelpRow::group),
         "shortcut groups follow dialog reading order");
  expect(
      has(Group::list, "F2", "Rename") &&
          has(Group::field_or_preview, "Up / Down",
              "Step the focused number (hold Shift for a larger step)") &&
          has(Group::field_or_preview, "Esc", "Put a bar back while dragging it in the preview") &&
          has(Group::sections, "Ctrl+Shift+A", "Show advanced settings") &&
          std::ranges::none_of(rows,
                               [](const auto &row) {
                                 return row.keys == "Tab" || row.keys == "F10" ||
                                        row.keys == "Home" || row.keys == "Alt";
                               }),
      "help covers editor actions, not standard desktop navigation");
  for (const auto &item : editor_list_shortcuts())
    expect(has(Group::list, item.keys, item.label), "every scoped list binding appears once");
  expect(has(Group::list, "Delete", "Delete the selected profile") == windows_editor_keys &&
             has(Group::list, "Delete", "Remove the selected cooldown") == windows_editor_keys,
         "focused Delete instructions appear only on Windows");

  // N11: an independent baseline of the platform accelerators. A key removed
  // from the registry cannot vanish from both sides of this check.
  struct Required {
    EditorCommand command;
    int key;
    std::string_view label;
  };
  const std::array<Required, 21> required{{
      {EditorCommand::new_profile, FL_CTRL | 'n', "Ctrl+N"},
      {EditorCommand::import_profiles, FL_CTRL | 'o', "Ctrl+O"},
      {EditorCommand::export_json, FL_CTRL | FL_SHIFT | 'e', "Ctrl+Shift+E"},
      {EditorCommand::export_pack, FL_CTRL | FL_ALT | FL_SHIFT | 'e', "Ctrl+Alt+Shift+E"},
      {EditorCommand::save, FL_CTRL | 's', "Ctrl+S"},
      {EditorCommand::save_as, FL_CTRL | FL_SHIFT | 's', "Ctrl+Shift+S"},
      {EditorCommand::close, FL_CTRL | 'q', "Ctrl+Q"},
      {EditorCommand::undo, FL_CTRL | 'z', "Ctrl+Z"},
      {EditorCommand::redo, FL_CTRL | FL_SHIFT | 'z', "Ctrl+Shift+Z"},
      {EditorCommand::redo, FL_CTRL | 'y', "Ctrl+Y"},
      {EditorCommand::rename, FL_F + 2, "F2"},
      {windows_editor_keys ? EditorCommand::duplicate_cooldown : EditorCommand::duplicate,
       FL_CTRL | 'd', "Ctrl+D"},
      {EditorCommand::profile_page, FL_CTRL | '1', "Ctrl+1"},
      {EditorCommand::cooldown_page, FL_CTRL | '2', "Ctrl+2"},
      {EditorCommand::binding_page, FL_CTRL | '3', "Ctrl+3"},
      {EditorCommand::panel_page, FL_CTRL | '4', "Ctrl+4"},
      {EditorCommand::visual_page, FL_CTRL | '6', "Ctrl+6"},
      {EditorCommand::advanced_view, FL_CTRL | FL_SHIFT | 'a', "Ctrl+Shift+A"},
      {EditorCommand::options, FL_CTRL | ',', "Ctrl+,"},
      {EditorCommand::tasks, FL_CTRL | 't', "Ctrl+T"},
      {EditorCommand::shortcuts_help, FL_F + 1, "F1"},
  }};
  for (const auto &want : required) {
    // Dispatch resolves a key to exactly one command, and it is this one.
    int owners = 0;
    const EditorCommandSpec *owner = nullptr;
    for (const auto &spec : editor_command_specs())
      if (spec.shortcut == want.key || spec.alternate_shortcut == want.key) {
        ++owners;
        owner = &spec;
      }
    expect(owners == 1 && owner->command == want.command,
           "required accelerator dispatches its command: " + std::string(want.label));
    if (!owner) continue;
    std::string action = owner->label;
    std::erase(action, '&');
    expect(fl_shortcut_label(static_cast<unsigned>(want.key)) == want.label &&
               std::ranges::count_if(rows,
                                     [&](const auto &row) {
                                       return row.keys == want.label && row.action == action;
                                     }) ==
                   (owner->menu_path && want.key == owner->shortcut ? 0 : 1),
           "required accelerator has one home: " + std::string(want.label));
  }

  for (const auto &spec : editor_command_specs()) {
    if (!spec.shortcut && !spec.alternate_shortcut) continue;
    std::string action = spec.label;
    std::erase(action, '&');
    for (const int key : {spec.shortcut, spec.alternate_shortcut}) {
      if (!key) continue;
      const std::string keys = fl_shortcut_label(static_cast<unsigned>(key));
      expect(std::ranges::count_if(
                 rows, [&](const auto &row) { return row.keys == keys && row.action == action; }) ==
                 (spec.menu_path && key == spec.shortcut ? 0 : 1),
             "help lists exactly the keys that the menu bar does not show: " + keys + ", " +
                 action);
    }
  }
}

void linux_editor_command_registry_contracts() {
#ifndef _WIN32
  setenv("FLTK_BACKEND", "x11", 1);
#endif
  const auto specs = layerc::editor::editor_command_specs();
  expect(specs.size() == static_cast<std::size_t>(EditorCommand::count),
         "the table holds exactly one row per command");
  bool ordered = true;
  for (std::size_t i = 0; i < specs.size(); ++i)
    ordered = ordered && specs[i].command == static_cast<EditorCommand>(i);
  expect(ordered, "the table is ordered by enumerator, so command_spec is an index");
  bool paths_match = true;
  std::size_t row{};
  for (const auto &spec : specs) {
    if (spec.command == EditorCommand::capture_hid_binding &&
        layerc::editor::hid_binding_capture_available()) {
      expect(spec.menu_path &&
                 std::string_view(spec.menu_path) == "&Edit/Bindin&gs/&HID binding..." && row > 0 &&
                 menu_path_baseline[row - 1] == "&Edit/Bindin&gs/&Capture key...",
             "Windows offers HID capture after focused chord capture");
      continue;
    }
    if (spec.menu_path == nullptr) continue;
    if (row >= menu_path_baseline.size() ||
        std::string_view(spec.menu_path) != menu_path_baseline[row])
      paths_match = false;
    ++row;
  }
  expect(paths_match && row == menu_path_baseline.size(),
         "every menu path uses the four-menu label and keeps the bar order");
  bool contexts_match = true;
  row = 0;
  for (const auto &spec : specs) {
    if (spec.command == EditorCommand::capture_hid_binding) {
      if (layerc::editor::hid_binding_capture_available()) {
        expect(spec.menu_path && spec.contexts == bindings && spec.target_contexts == 0,
               "Windows offers HID capture in the binding context");
      } else {
        expect(spec.menu_path == nullptr && spec.contexts == 0 && spec.target_contexts == 0,
               "the Windows-only HID capture command is not offered on Linux");
      }
      continue;
    }
    if (row >= context_baseline.size() || spec.contexts != context_baseline[row].first ||
        spec.target_contexts != context_baseline[row].second)
      contexts_match = false;
    ++row;
  }
  expect(contexts_match && row == context_baseline.size(),
         "context menus offer and target exactly the four-menu commands");
  expect(layerc::editor::command_spec(EditorCommand::redo).alternate_shortcut == (FL_CTRL | 'y'),
         "Ctrl+Y stays the alternate redo shortcut");
  // The six panel-item commands keep their Edit bar paths and gain short
  // context labels with no new binding; Add needs no target, the rest
  // target the selected row.
  const auto panel_item = [&](const EditorCommand command, const char *path, const unsigned targets,
                              const std::string_view label) {
    const auto &spec = layerc::editor::command_spec(command);
    return spec.menu_path && std::string_view(spec.menu_path) == path && spec.shortcut == 0 &&
           spec.alternate_shortcut == 0 && spec.contexts == panel_items &&
           spec.target_contexts == targets && spec.label == label;
  };
  expect(panel_item(EditorCommand::add_item, "&Edit/Add &item...", 0, "&Add...") &&
             panel_item(EditorCommand::edit_item, "&Edit/&Edit item...", panel_items, "&Edit...") &&
             panel_item(EditorCommand::automate_item, "&Edit/Au&tomate item...", panel_items,
                        "Au&tomate...") &&
             panel_item(EditorCommand::move_item_up, "&Edit/Move u&p", panel_items, "Move u&p") &&
             panel_item(EditorCommand::move_item_down, "&Edit/Move &down", panel_items,
                        "Move &down") &&
             panel_item(EditorCommand::remove_item, "&Edit/Remo&ve item...", panel_items,
                        "Remo&ve..."),
         "panel item commands keep their Edit paths and carry short context labels");
  // The moved profile/cooldown commands keep their contexts beside their
  // new bar labels: File owns the profile group including its destructive
  // and toggle commands, Edit owns the cooldown group. Ctrl+D follows the
  // platform: Duplicate profile on Linux, Duplicate cooldown on Windows.
  const auto labelled = [](const EditorCommand command, const std::string_view path,
                           const std::string_view label, const int shortcut) {
    const auto &spec = layerc::editor::command_spec(command);
    return spec.menu_path && std::string_view(spec.menu_path) == path && spec.label == label &&
           spec.shortcut == shortcut;
  };
  expect(
      labelled(EditorCommand::duplicate, "&File/&Duplicate profile", "&Duplicate profile",
               layerc::editor::windows_editor_keys ? 0 : (FL_CTRL | 'd')) &&
          labelled(EditorCommand::rename_profile, "&File/&Rename profile", "&Rename profile", 0) &&
          labelled(EditorCommand::toggle_enabled, "&File/Turn &on profile", "Turn &on profile",
                   0) &&
          labelled(EditorCommand::delete_profile, "&File/De&lete profile...", "De&lete profile...",
                   0) &&
          labelled(EditorCommand::import_profiles, "&File/&Import pack or JSON...",
                   "&Import pack or JSON...", FL_CTRL | 'o') &&
          labelled(EditorCommand::close, "&File/E&xit", "E&xit", FL_CTRL | 'q'),
      "profile commands live in File with their four-menu labels");
  expect(
      labelled(EditorCommand::duplicate_cooldown, "&Edit/Duplicate &cooldown",
               "Duplicate &cooldown", layerc::editor::windows_editor_keys ? (FL_CTRL | 'd') : 0) &&
          labelled(EditorCommand::rename_cooldown, "&Edit/Re&name cooldown", "Re&name cooldown",
                   0) &&
          labelled(EditorCommand::delete_cooldown, "&Edit/Re&move cooldown...",
                   "Re&move cooldown...", 0) &&
          labelled(EditorCommand::sound_cues, "&Edit/&Sound cues...", "&Sound cues...", 0) &&
          labelled(EditorCommand::cooldown_groups, "&Edit/Edit gr&oups...", "Edit gr&oups...", 0) &&
          labelled(EditorCommand::split_bars, "&Edit/Split grouped &bars", "Split grouped &bars",
                   0) &&
          labelled(EditorCommand::diagnostics, "&Tools/Runtime &diagnostics...",
                   "Runtime &diagnostics...", 0) &&
          labelled(EditorCommand::about, "&Help/&About LayerC Editor", "&About LayerC Editor", 0),
      "cooldown commands, Split and status live in Edit/Tools/Help with their labels");
  // Shortcut-only commands have no bar row but keep their help home: F2
  // rename under lists, the Ctrl+1..4/6 focus jumps under Main window.
  const auto help = layerc::editor::shortcut_help();
  const auto shortcut_only = [&](const EditorCommand command, const char *label, const int key,
                                 const layerc::editor::ShortcutGroup group) {
    const auto &spec = layerc::editor::command_spec(command);
    const std::string action = label;
    return spec.menu_path == nullptr && std::string_view(spec.label) == label &&
           spec.shortcut == key &&
           std::ranges::count_if(help, [&](const layerc::editor::ShortcutHelpRow &help_row) {
             return help_row.group == group &&
                    help_row.keys == fl_shortcut_label(static_cast<unsigned>(key)) &&
                    help_row.action == action;
           }) == 1;
  };
  expect(shortcut_only(EditorCommand::rename, "Rename", FL_F + 2,
                       layerc::editor::ShortcutGroup::list) &&
             shortcut_only(EditorCommand::profile_page, "Focus profile", FL_CTRL | '1',
                           layerc::editor::ShortcutGroup::sections) &&
             shortcut_only(EditorCommand::cooldown_page, "Focus cooldowns", FL_CTRL | '2',
                           layerc::editor::ShortcutGroup::sections) &&
             shortcut_only(EditorCommand::binding_page, "Focus bindings", FL_CTRL | '3',
                           layerc::editor::ShortcutGroup::sections) &&
             shortcut_only(EditorCommand::panel_page, "Focus panels", FL_CTRL | '4',
                           layerc::editor::ShortcutGroup::sections) &&
             shortcut_only(EditorCommand::visual_page, "Focus visual", FL_CTRL | '6',
                           layerc::editor::ShortcutGroup::sections),
         "F2 and the Ctrl+1..4/6 focus jumps stay shortcut-only and listed in help");
  const auto &advanced = layerc::editor::command_spec(EditorCommand::advanced_view);
  expect(advanced.shortcut == (FL_CTRL | FL_SHIFT | 'a') && advanced.menu_path == nullptr,
         "Show advanced settings is the Ctrl+Shift+A toggle command");
  access_keys_are_unique_in_every_popup();
}
