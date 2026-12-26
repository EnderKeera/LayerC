#include "editor_menus.hpp"
#include "editor_app.hpp"
#include "platform/editor_options.hpp"
#include "layerc/platform/text.hpp"
#include "editor_style.hpp"
#include "editor_popup.hpp"
#include "main_layout.hpp"
#include "kit/access_keys.hpp"
#include "kit/metrics.hpp"
#include "kit/pointer_state.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Menu_Item.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace layerc::editor {
namespace {

constexpr const char *text_size_paths[]{
    "&View/&Text size/&100 %", "&View/&Text size/11&5 %", "&View/&Text size/1&30 %"};
template <std::size_t index> void choose_text_size(Fl_Widget *, void *) {
  select_editor_text_scale(text_scale_choices[index]);
}
constexpr Fl_Callback *text_size_callbacks[]{
    choose_text_size<0>, choose_text_size<1>, choose_text_size<2>};

} // namespace

Fl_Menu_Bar &EditorMenus::bar() const { return *bar_; }

int EditorMenus::bar_height() noexcept {
  return kit::metric(kit::Metric::status_strip);
}

EditorMenus::EditorMenus(EditorApp &app, Fl_Window &window)
    : app_(app), window_(window) {
  bar_ = new EditorMenuBar(0, 0, window_.w(), bar_height());
  // A strip with a bottom divider; its drop-down menus keep a full outline.
  bar_->box(editor_menu_bar_box());
  for (std::size_t i = 0; i < actions_.size(); ++i)
    actions_[i] = Action{&app, static_cast<EditorCommand>(i)};
  for (const auto &spec : editor_command_specs()) {
    if (spec.menu_path == nullptr) continue;
    bar_->add(spec.menu_path, spec.shortcut, invoke,
              &actions_[static_cast<std::size_t>(spec.command)], spec.menu_flags);
  }
  for (std::size_t i = 0; i < text_scale_choices.size(); ++i)
    bar_->add(text_size_paths[i], 0, text_size_callbacks[i], nullptr, FL_MENU_RADIO);
}

namespace {
// Tracking ends before picked() runs. Keep the original target on the
// stack-local menu so a reentrant edit cannot redirect the command.
class RowMenuButton final : public Fl_Menu_Button, public EditorMenuReasons {
public:
  RowMenuButton(const EditorApp &app, EditorMenuContext context, bool targeted)
      : Fl_Menu_Button(Fl::event_x(), Fl::event_y(), 0, 0),
        guarded_(targeted && (context == EditorMenuContext::panels ||
                              context == EditorMenuContext::cooldowns)),
        target_(guarded_ ? EditorRowTarget::selected(app, context) : std::nullopt) {}

  [[nodiscard]] bool current(const EditorApp &app) const {
    return !guarded_ || (target_ && target_->current(app));
  }

private:
  bool guarded_;
  std::optional<EditorRowTarget> target_;
};

std::string disabled_reason(const EditorApp &app, EditorCommand command) {
  switch (command) {
  case EditorCommand::split_bars:
    return app.session.has_document() ? "Needs a bar with multiple cooldowns only."
                                      : "Open a profile first.";
  case EditorCommand::delete_cooldown:
    if (app.cooldown_index())
      return cooldown_removal_reason(app.session.document().profile().cooldowns.size());
    return {};
  case EditorCommand::add_keyboard:
  case EditorCommand::add_mouse:
  case EditorCommand::delete_binding:
    if (!app.session.has_document()) return {};
    if (!app.advanced_shown()) return "Show advanced settings first.";
    return command == EditorCommand::delete_binding ? "Select a binding first."
                                                     : "Select a cooldown first.";
  case EditorCommand::add_item:
  case EditorCommand::edit_item:
  case EditorCommand::remove_item:
    return app.item_action_reason(command);
  default: return {};
  }
}

class PanelItemMenuButton final : public Fl_Menu_Button, public EditorMenuReasons {
public:
  PanelItemMenuButton(const EditorApp &app, kit::ListBrowser &list, bool targeted)
      : Fl_Menu_Button(Fl::event_x(), Fl::event_y(), 0, 0), source(&list),
        generation(app.session.edit_generation()), panel_id(app.selected_panel()),
        panel_index(app.panel_index()), row(list.value()),
        key(row > 0 ? list.row_key(row) : std::string{}), has_target(targeted) {}

  bool current(const EditorApp &app, EditorCommand command) {
    const auto *list = dynamic_cast<kit::ListBrowser *>(source.widget());
    return list && list->active_r() && list->visible_r() &&
           app.session.has_document() && app.session.edit_generation() == generation &&
           panel_index && app.panel_index() == panel_index && app.selected_panel() == panel_id &&
           (has_target ? row > 0 : command == EditorCommand::add_item) &&
           list->value() == row && row <= list->size() && (row <= 0 || list->row_key(row) == key);
  }

private:
  Fl_Widget_Tracker source;
  std::uint64_t generation{};
  std::string panel_id;
  std::optional<std::size_t> panel_index;
  int row{};
  std::string key;
  bool has_target{};
};
} // namespace

void EditorMenus::invoke(Fl_Widget *widget, void *data) {
  auto &action = *static_cast<Action *>(data);
  if (const auto *row = dynamic_cast<RowMenuButton *>(widget);
      row && !row->current(*action.app)) return;
  if (auto *guarded = dynamic_cast<PanelItemMenuButton *>(widget);
      guarded && !guarded->current(*action.app, action.command)) return;
  if (auto *menu = dynamic_cast<Fl_Menu_ *>(widget)) {
    // A stale accessibility/test callback must obey this menu's disabled
    // entry, not just the global document state.
    for (int i = 0; i < menu->size(); ++i)
      if (menu->menu()[i].user_data() == data && !menu->menu()[i].active()) return;
  }
  run_command(*action.app, action.command);
}
void EditorMenus::update() {
  // Items are found by their action, since Turn on / Turn off relabels one.
  const auto find = [&](const void *data) {
    for (int i = 0; i < bar_->size(); ++i)
      if (bar_->menu()[i].label() != nullptr && bar_->menu()[i].user_data() == data) return i;
    return -1;
  };
  for (const auto &spec : editor_command_specs()) {
    if (spec.menu_path == nullptr) continue;
    const int index = find(&actions_[static_cast<std::size_t>(spec.command)]);
    if (index < 0) continue;
    if (spec.command == EditorCommand::toggle_enabled) {
      const bool on = app_.session.has_document() && app_.session.document().profile().enabled;
      const std::string_view label = on ? "Turn &off profile" : "Turn &on profile";
      if (label != bar_->menu()[index].label()) bar_->replace(index, label.data());
    }
    const bool enabled = command_enabled(app_, spec.command);
    bar_->mode(index, spec.menu_flags | (enabled ? 0 : FL_MENU_INACTIVE) |
        (spec.command == EditorCommand::advanced_view && app_.advanced_shown()
             ? FL_MENU_VALUE : 0));
    bar_->set_item_description(&actions_[static_cast<std::size_t>(spec.command)],
                               enabled ? std::string{} : disabled_reason(app_, spec.command));
  }
  for (std::size_t i = 0; i < text_scale_choices.size(); ++i) {
    const auto index = bar_->find_index(text_size_paths[i]);
    if (index >= 0)
      bar_->mode(index, FL_MENU_RADIO |
          (text_scale_choices[i] == current_editor_text_scale() ? FL_MENU_VALUE : 0));
  }
  bar_->redraw();
}
bool EditorMenus::shortcut(int key, int modifiers) {
  // Keep Ctrl+A/C/V/X and other native text-editing keys untouched.
  constexpr int mask = FL_CTRL | FL_SHIFT | FL_ALT | FL_META;
  if (key >= 'A' && key <= 'Z') key += 'a' - 'A';
  for (const auto &spec : editor_command_specs())
    for (const int shortcut : {spec.shortcut, spec.alternate_shortcut}) {
      if (shortcut == 0 || key != (shortcut & FL_KEY_MASK) ||
          (modifiers & mask) != (shortcut & mask))
        continue;
      run_command(app_, spec.command);
      // A disabled document shortcut must not fall through to local text undo.
      return true;
    }
  return false;
}

namespace {
constexpr int key_modifiers = FL_SHIFT | FL_CTRL | FL_ALT | FL_META;

bool alt_key(int key) { return key == FL_Alt_L || key == FL_Alt_R; }
// The keys that open a context menu or enter the menu bar. Alt does so when it
// is released.
bool native_menu_key(int event) {
  const int key = Fl::event_key();
  return key == FL_F + 10 || key == FL_Menu || (event == FL_KEYUP && alt_key(key));
}

} // namespace

const EditorListShortcut *focused_context_shortcut(const EditorMenuContext context) {
  const int shortcut = Fl::event_key() | (Fl::event_state() & key_modifiers);
  for (const auto &item : editor_list_shortcuts())
    if (item.shortcut == shortcut && (item.contexts & context_bit(context)) != 0) return &item;
  return nullptr;
}

EditorBounds context_anchor(kit::ListBrowser &browser, const int row) {
  if (row > 0 && row <= browser.size() && !browser.row_bounds(row)) browser.display(row);
  return browser.row_bounds(row).value_or(EditorBounds{browser.x(), browser.y(), 0, 0});
}

namespace {

// Live editor windows; each takes the document keys sent to itself first.
std::vector<EditorWindow *> &keyboard_owners() {
  static std::vector<EditorWindow *> owners;
  return owners;
}
// The keys a focused field would take for itself: document history, and
// Ctrl+Shift+A, which it reads as Select all. Every other shortcut is offered
// to the field first, then reaches the window as FL_SHORTCUT.
bool document_key() {
  const int key = Fl::event_key();
  return (Fl::event_state() & (FL_CTRL | FL_ALT | FL_META)) == FL_CTRL &&
         (key == 'z' || key == 'y' || (key == 'a' && (Fl::event_state() & FL_SHIFT) != 0)) &&
         !kit::altgr_types_text();
}
bool plain_character() {
  const auto character = static_cast<unsigned char>(Fl::event_text()[0]);
  return character > ' ' && character != 0x7F &&
         (Fl::event_state() & (FL_CTRL | FL_ALT | FL_META)) == 0;
}
}
EditorWindow::EditorWindow(EditorApp &app, int width, int height, const char *title)
    : Fl_Double_Window(width, height, title), app_(app) {
  keyboard_owners().push_back(this);
  Fl::event_dispatch(dispatch);
  Fl::add_check(check_viewport, this);
}

EditorWindow::~EditorWindow() {
  Fl::remove_check(check_viewport, this);
  auto &owners = keyboard_owners();
  owners.erase(std::remove(owners.begin(), owners.end(), this), owners.end());
  if (owners.empty()) Fl::event_dispatch(nullptr);
}
EditorMenuBar *EditorWindow::menu_bar() const {
  for (int i = 0; i < children(); ++i)
    if (auto *bar = dynamic_cast<EditorMenuBar *>(child(i))) return bar;
  return nullptr;
}
bool EditorWindow::menu_key(int event) {
  const int key = Fl::event_key();
  const int modifiers = Fl::event_state() & key_modifiers;
  const bool alt = alt_key(key);
  const bool unmodified_alt = alt && !(modifiers & ~FL_ALT);
  auto *bar = menu_bar();
  if (!bar) return false;
  const bool in_mode = bar->keyboard_title() >= 0;
  if (!in_mode && !alt_down_ && !alt && key != FL_F + 10) return false;

  if (event == FL_KEYUP) {
    const bool tap = std::exchange(alt_tap_, false) && key == alt_down_ && unmodified_alt;
    if (key == alt_down_) alt_down_ = 0;
    if (!tap) return false;
  } else {
    if (alt && !alt_down_) {
      alt_down_ = key;
      alt_tap_ = unmodified_alt && !in_mode;
    } else if (key != alt_down_ || !unmodified_alt) {
      alt_tap_ = false;
    }
  }

  const auto *focus = Fl::focus();
  if (Fl::grab() || Fl::modal() || (focus && focus != this && focus->top_window() != this) ||
      kit::text_composition_active(*this)) {
    alt_tap_ = false;
    bar->leave_keyboard_mode(false);
    return false;
  }
  if (event == FL_KEYUP) return bar->enter_keyboard_mode();
  if (in_mode && alt) {
    bar->leave_keyboard_mode(true);
    return true;
  }
  if (key == FL_F + 10 && !modifiers) return in_mode || bar->enter_keyboard_mode();
  return in_mode && bar->handle_keyboard_mode(key, modifiers);
}
bool EditorWindow::document_shortcut() {
  return (!Fl::modal() || Fl::modal() == this) &&
         (!Fl::grab() || Fl::grab() == this) &&
         app_.handle_shortcut(Fl::event_key(), Fl::event_state());
}
// FLTK offers a key to the focused widget before its window, so a focused
// input would consume Ctrl+Z as local undo. Match document history first;
// popup menus, dialogs and other windows keep their own keyboard handling.
int EditorWindow::dispatch(int event, Fl_Window *window) {
  const auto &owners = keyboard_owners();
  auto *const root = window && window->parent() ? window->top_window() : window;
  const bool deactivate = event == FL_UNFOCUS || event == FL_HIDE || event == FL_DEACTIVATE;
  const bool keyboard = event == FL_KEYBOARD || event == FL_KEYUP;
  if (root && !root->menu_window()) {
    if (deactivate && root == window) kit::reset_access_key_cues(*root);
    if (event == FL_KEYBOARD && alt_key(Fl::event_key()) && !Fl::grab())
      kit::show_access_key_cues(*root);
  }
  if (event == FL_PUSH || keyboard || deactivate) {
    for (auto *owner : owners) {
      if (deactivate && window == owner) {
        owner->alt_down_ = 0;
        owner->alt_tap_ = false;
        if (auto *bar = owner->menu_bar()) bar->leave_keyboard_mode(false);
      } else if (event == FL_PUSH || (keyboard && owner != root)) {
        owner->alt_tap_ = false;
        if (event == FL_KEYUP && Fl::event_key() == owner->alt_down_) owner->alt_down_ = 0;
        if (event == FL_PUSH && root && owner == root && !Fl::grab())
          if (auto *bar = owner->menu_bar()) bar->leave_keyboard_mode(!Fl::modal());
      }
    }
  }
  bool ended_direct_drag = false;
  if (event == FL_KEYBOARD && Fl::event_key() == FL_Escape) {
    // Esc in any editor window, popup or dialog ends Direct drag before the
    // focused popup or dialog takes it; their own Esc still runs afterwards.
    for (auto *const owner : std::vector<EditorWindow *>(owners))
      ended_direct_drag = owner->app_.cancel_direct_drag() || ended_direct_drag;
  }
  if (keyboard) {
    const auto owner = std::find(owners.begin(), owners.end(), root);
    if (owner != owners.end()) {
      if ((*owner)->menu_key(event)) return 1;
      // The main window would close on Esc, so there the key ends only the mode.
      // A bar being dragged in the preview still takes the key and goes back.
      if (ended_direct_drag && !Fl::grab() && !Fl::modal() && !(*owner)->app_.preview_dragging())
        return 1;
    }
  }
  // A character that no field took is still no shortcut, in any window.
  if (event == FL_SHORTCUT && kit::altgr_types_text()) return 0;
  // Nor is a plain letter in the main window: its access keys need Alt. Taken
  // here, because FLTK tries an unused letter again in the other case.
  if (event == FL_SHORTCUT && plain_character() && !Fl::modal() &&
      std::find(owners.begin(), owners.end(), root) != owners.end())
    return 1;
  if (event == FL_KEYBOARD && document_key()) {
    const auto owner = std::find(owners.begin(), owners.end(), window);
    if (owner != owners.end() && (*owner)->document_shortcut()) return 1;
  }
  std::optional<Fl_Widget_Tracker> key_window;
  if (window && (event == FL_KEYBOARD || event == FL_SHORTCUT)) key_window.emplace(window);
  const int result = Fl::handle_(event, window);
  switch (event) {
  case FL_MOVE: case FL_ENTER: case FL_LEAVE: case FL_PUSH:
  case FL_RELEASE: case FL_DRAG: case FL_HIDE: case FL_DEACTIVATE:
  case FL_KEYBOARD: case FL_SHORTCUT: case FL_KEYUP:
    kit::refresh_pointer_state(result && key_window
        ? static_cast<Fl_Window *>(key_window->widget()) : nullptr);
    break;
  default: break;
  }
  // Windows answers one of these keys, left unused, with a menu mode of its own.
  // Without a native menu nothing shows, and the mode swallows the next keys.
  if (keyboard && !result && native_menu_key(event)) return 1;
  return result;
}
int EditorWindow::handle(int event) {
  // Esc in the editor ends Direct drag before FLTK's Esc-closes-window path.
  if (event == FL_SHORTCUT && Fl::event_key() == FL_Escape && app_.cancel_direct_drag())
    return 1;
  if (event == FL_SHORTCUT && document_shortcut()) return 1;
  return Fl_Double_Window::handle(event);
}

void EditorMenus::configure_context(Fl_Menu_Button &menu, EditorMenuContext context,
                                    bool has_target) {
  clear_editor_menu(menu);
  const unsigned bit = context_bit(context);
  // Keep row labels short and access keys unique within each context.
  const auto context_label = [&](const EditorCommandSpec &spec) -> const char * {
    switch (spec.command) {
    case EditorCommand::duplicate: return "&Duplicate";
    case EditorCommand::rename_profile: return "R&ename";
    case EditorCommand::toggle_enabled:
      return app_.session.has_document() && app_.session.document().profile().enabled
          ? "Turn &off" : "Turn &on";
    case EditorCommand::delete_profile: return "De&lete...";
    case EditorCommand::add_cooldown: return "&Add";
    case EditorCommand::duplicate_cooldown: return "Dupli&cate";
    case EditorCommand::rename_cooldown: return "Re&name";
    case EditorCommand::delete_cooldown: return "Re&move...";
    case EditorCommand::cooldown_groups: return "Edit gr&oups...";
    case EditorCommand::delete_binding: return "&Remove";
    case EditorCommand::add_panel: return "&Add";
    case EditorCommand::delete_panel: return "&Remove...";
    default: return spec.label;
    }
  };
  // Advertise scoped keys only in the contexts where they work.
  const auto context_shortcut = [&](const EditorCommandSpec &spec) -> int {
    if (spec.command == EditorCommand::rename_profile ||
        spec.command == EditorCommand::rename_cooldown)
      return command_spec(EditorCommand::rename).shortcut;
    // The item list takes these two itself, on every platform (panel_items_controls.cpp).
    if (spec.command == EditorCommand::edit_item) return FL_F + 2;
    if (spec.command == EditorCommand::remove_item) return FL_Delete;
    for (const auto &binding : editor_list_shortcuts())
      if (binding.command == spec.command && (binding.contexts & bit) != 0)
        return binding.shortcut;
    return spec.shortcut;
  };
  // An empty profile area offers only creating or importing a profile.
  // Save as is absent here, so its divider lands after Save instead.
  const bool empty_profiles = context == EditorMenuContext::profiles && !has_target;
  for (const auto &spec : editor_command_specs()) {
    if ((spec.contexts & bit) == 0) continue;
    if (empty_profiles && spec.command != EditorCommand::new_profile &&
        spec.command != EditorCommand::import_profiles)
      continue;
    const bool available = command_enabled(app_, spec.command) &&
                           (has_target || (spec.target_contexts & bit) == 0);
    int flags = available ? 0 : FL_MENU_INACTIVE;
    flags |= spec.menu_flags & FL_MENU_DIVIDER;
    if (spec.command == EditorCommand::save) flags |= FL_MENU_DIVIDER;
    auto *action = &actions_[static_cast<std::size_t>(spec.command)];
    menu.add(context_label(spec), context_shortcut(spec), invoke, action, flags);
    if (!available && has_target)
      if (auto *described = dynamic_cast<EditorMenuReasons *>(&menu))
        described->set_item_description(action, disabled_reason(app_, spec.command));
  }
}
void EditorMenus::popup(EditorMenuContext context, bool has_target,
                        const std::optional<EditorBounds> anchor,
                        kit::ListBrowser *const source) {
  if (context == EditorMenuContext::panel_items && !source) return;
  // The temporary menu is a child of our window, never another application.
  auto *previous = Fl_Group::current();
  Fl_Group::current(&window_);
  if (context == EditorMenuContext::panel_items) {
    PanelItemMenuButton menu(app_, *source, has_target);
    Fl_Group::current(previous);
    configure_context(menu, context, has_target);
    track_editor_popup(menu, -1, anchor, EditorRole::toolbar);
    return;
  }
  RowMenuButton menu(app_, context, has_target);
  Fl_Group::current(previous);
  configure_context(menu, context, has_target);
  track_editor_popup(menu, -1, anchor, EditorRole::toolbar);
}

EditorEmptyState editor_empty_state(EditorMenuContext context) noexcept {
  switch (context) {
  case EditorMenuContext::profiles: return {"No profiles", "Press + to create a profile."};
  case EditorMenuContext::cooldowns: return {"No cooldowns", "Press Add cooldown to create one."};
  case EditorMenuContext::bindings: return {"No bindings", "Press Add key or Add mouse to add one."};
  case EditorMenuContext::panels: return {"No panels", "Press Add panel to create one."};
  case EditorMenuContext::panel_items: return {"No items", "Choose an add action to begin."};
  }
  return {"No items", "Choose an add action to begin."};
}

namespace {
constexpr std::array empty_list_text{
    PaintedText{FixedInk::secondary, PaintedGround::own_fill, PaintedPurpose::empty_list_title, true},
    PaintedText{FixedInk::subtext, PaintedGround::own_fill, PaintedPurpose::empty_list_hint, true}};
} // namespace

std::span<const PaintedText> editor_empty_list_text() noexcept { return empty_list_text; }

std::span<const PaintedText> ContextBrowser::painted_text() const noexcept {
  return editor_empty_list_text();
}

void draw_editor_empty_state(const EditorBounds &bounds, EditorEmptyState copy,
                             Fl_Font face, Fl_Fontsize size) {
  if (bounds.width <= 16 || bounds.height <= 0) return;
  const auto old_color = fl_color();
  const auto old_face = fl_font();
  const auto old_size = fl_size();
  const auto ink = [](std::uint32_t rgb) {
    return fl_rgb_color(static_cast<uchar>(rgb >> 16U),
                        static_cast<uchar>(rgb >> 8U),
                        static_cast<uchar>(rgb));
  };
  fl_font(face, size);
  const int row = fl_height() + 4;
  const int top = bounds.y + std::max(0, (bounds.height - row * 3) / 2);
  fl_push_clip(bounds.x, bounds.y, bounds.width, bounds.height);
  const auto tokens = current_editor_tokens();
  fl_color(ink(fixed_ink(tokens, empty_list_text[0].ink)));
  fl_draw(copy.title, bounds.x + 8, top, bounds.width - 16, row,
          FL_ALIGN_CENTER | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
  fl_color(ink(fixed_ink(tokens, empty_list_text[1].ink)));
  fl_draw(copy.hint, bounds.x + 8, top + row, bounds.width - 16, row * 2,
          FL_ALIGN_CENTER | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
  fl_pop_clip();
  fl_font(old_face, old_size);
  fl_color(old_color);
}

ContextBrowser::ContextBrowser(int x, int y, int width, int height, const char *label,
                               EditorApp &app, EditorMenuContext context)
    : kit::ListBrowser(x, y, width, height, label,
                       context == EditorMenuContext::profiles ? EditorRole::sidebar : EditorRole::list),
      app_(app), context_(context) {
  tooltip(editor_empty_state(context_).hint);
}

void ContextBrowser::clear() {
  kit::ListBrowser::clear();
  tooltip(editor_empty_state(context_).hint);
}

void ContextBrowser::add(const char *text) {
  kit::ListBrowser::add(text);
  tooltip(nullptr);
}

std::string ContextBrowser::row_key(const int row) const {
  if (row < 1) return {};
  const auto index = static_cast<std::size_t>(row - 1);
  const auto &session = app_.session;
  if (context_ == EditorMenuContext::profiles) {
    const auto &profiles = session.profiles().profiles;
    if (index >= profiles.size())
      return session.is_draft() ? std::string("unsaved profile") : std::string{};
    return platform::path_to_utf8(profiles[index].path).value_or(profiles[index].profile.id);
  }
  if (!session.has_document()) return {};
  const auto &profile = session.document().profile();
  const auto prefix = profile.id + '\0';
  if (context_ == EditorMenuContext::cooldowns && index < profile.cooldowns.size())
    return prefix + profile.cooldowns[index].id;
  if (context_ == EditorMenuContext::panels && index < profile.panels.size())
    return prefix + profile.panels[index].id;
  if (context_ == EditorMenuContext::bindings && index < profile.bindings.size()) {
    const auto &binding = profile.bindings[index];
    auto key = prefix + binding.cooldown_id;
    for (const auto &token : binding.chord.tokens) key += '\0' + core::input_source_id(token);
    return key;
  }
  return {};
}

std::optional<kit::CheckRow> ContextBrowser::check_row(const int row) const {
  const auto &rows = app_.session.profiles().profiles;
  if (context_ != EditorMenuContext::profiles || row < 1 ||
      static_cast<std::size_t>(row) > rows.size())
    return std::nullopt;
  const auto &profile = rows[static_cast<std::size_t>(row - 1)].profile;
  return kit::CheckRow{profile.name, profile.game.executable_name,
                       profile.enabled ? "" : "Off", profile.enabled};
}

void ContextBrowser::toggle_row(const int row) {
  if (row_checked(row)) app_.toggle_profile(static_cast<std::size_t>(row - 1));
}

void ContextBrowser::draw() {
  kit::ListBrowser::draw();
  if (size() == 0)
    draw_editor_empty_state(viewport(), editor_empty_state(context_), textfont(), textsize());
}

int ContextBrowser::handle(int event) {
  if (event == FL_KEYDOWN && Fl::focus() == this && active_r()) {
    if (const auto *item = focused_context_shortcut(context_)) {
      const int row = value();
      const bool has_target = row > 0 && row <= size();
      if (item->command) {
        if (has_target) run_command(app_, *item->command);
      } else {
        if (auto *window = top_window()) kit::show_access_key_cues(*window);
        app_.show_context_menu(context_, has_target, context_anchor(*this, row));
      }
      return 1;
    }
  }
  if (event != FL_PUSH || Fl::event_button() != FL_RIGHT_MOUSE)
    return kit::ListBrowser::handle(event);
  const int row = row_at(Fl::event_x(), Fl::event_y());
  if (row > 0) {
    if (context_ == EditorMenuContext::profiles) {
      const auto index = static_cast<std::size_t>(row - 1);
      if (index >= app_.session.profiles().profiles.size()) {
        app_.show_context_menu(context_, true); // the draft's row: already open
        return 1;
      }
      // A dirty-save prompt may resort the profile list. Pin the pathname,
      // rather than treating the old numeric row as authority afterward.
      const auto path = app_.session.profiles().profiles[index].path;
      value(row);
      app_.selection_changed(this);
      if (!app_.session.has_document() || app_.session.document().path() != path) return 1;
    } else {
      value(row);
      app_.selection_changed(this);
      if (value() != row) return 1; // Rejected navigation kept the old selection.
    }
  }
  app_.show_context_menu(context_, row > 0);
  return 1;
}
} // namespace layerc::editor
