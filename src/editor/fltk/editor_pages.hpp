#pragma once

#include "editor_commands.hpp"
#include "editor_menus.hpp"
#include "editor_tools.hpp"
#include "panel_items_controls.hpp"
#include "status_kind.hpp"
#include "status_strip.hpp"

#include <FL/Fl_Box.H>
#include <FL/Fl_Multiline_Output.H>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Fl_Button;
class Fl_Check_Button;
class Fl_Choice;
class Fl_Group;
class Fl_Input;
class Fl_Output;

namespace layerc::core {
struct GameProfile;
struct CooldownDefinition;
struct Panel;
} // namespace layerc::core

namespace layerc::editor {
class EditorApp;
class EditorStatusMark;
namespace kit {
class ColorButton;
class FieldError;
class Heading;
class NumberField;
class TextField;
} // namespace kit

struct FieldBufferError {
  std::string message;
  bool inline_error{};   // the field shows its own reason under it
  bool automation{};     // refused with the pending automation, not by a main field
  bool no_application{}; // a new profile takes no edit before it has one
};

// Adds an authored name as a labelled choice item ('/' and '&' are text).
void add_choice(Fl_Choice &choice, const std::string &name);

// Shows or clears the reason under a field, making room for it.
void show_error(EditorApp &app, kit::FieldError &field, std::string_view message);

[[nodiscard]] Fl_Box *make_disabled_reason(int x, int y, int width, int height);

enum class NumberStep { duration, charges, bar_width, bar_height };

// Builds the main window's standard controls with EditorApp's field, selection
// and command callbacks. Geometry and creation order belong to the callers.
class FormBuilder final {
public:
  explicit FormBuilder(EditorApp &app) noexcept : app_(app) {}
  [[nodiscard]] Fl_Input *input(int x, int y, int width, const char *label);
  // `hint` is painted while the field is empty, also beside the caret.
  [[nodiscard]] kit::TextField *hinted_input(int x, int y, int width, const char *label,
                                             const char *hint);
  [[nodiscard]] kit::NumberField *number_input(int x, int y, int width, const char *label,
                                               NumberStep step);
  [[nodiscard]] Fl_Choice *choice(int x, int y, int width, const char *label, const char *items);
  [[nodiscard]] Fl_Check_Button *check(int x, int y, int width, const char *label);
  [[nodiscard]] ContextBrowser *browser(int x, int y, int width, int height, const char *label,
                                        EditorMenuContext context);
  [[nodiscard]] Fl_Button *button(int x, int y, int width, const char *label, EditorCommand action);
  // The words beside a field, placed by RowFlow. The field keeps its own label,
  // which names it in full for screen readers.
  static void caption(Fl_Widget &field, const char *text);
  [[nodiscard]] static Fl_Box *heading(const char *text);

private:
  void bind_input(Fl_Input &field);
  EditorApp &app_;
};

class RowFlow;

// The status strip at the window's bottom, outside the scrolling content, and
// the notices above it. A notice shows only while there is a fault to report:
// in a module, in the accessibility bridge, or as a standing warning.
class StatusPane final {
public:
  explicit StatusPane(EditorApp &app) noexcept : app_(app) {}
  void build();
  // `warnings` stand until their cause goes, so they never hide an outcome.
  void set_status(StatusKind kind, const std::string &outcome, const std::string &warnings);
  // `kind` is the report's most severe state; `states` are its short forms.
  void set_daemon(StatusKind kind, std::vector<StripState> states, const std::string &report);
  void set_modules(StatusKind kind, const std::string &text);
  void set_accessibility(const std::string &text, bool unavailable);
  // The strip and the notices now showing, at a window width.
  [[nodiscard]] int height_for(int width) const;
  void place(int width, int bottom);
  [[nodiscard]] std::string accessibility_text() const;

private:
  friend struct EditorAppTestAccess;
  [[nodiscard]] StripStatus *status() const { return status_; }
  [[nodiscard]] StripStatus *daemon() const { return daemon_status_; }
  [[nodiscard]] Fl_Multiline_Output *modules() const { return module_status_; }
  [[nodiscard]] Fl_Box *accessibility() const { return accessibility_status_; }
  void place_strip();
  EditorApp &app_;
  StripStatus *status_{}, *daemon_status_{};
  Fl_Multiline_Output *module_status_{};
  EditorStatusMark *module_mark_{}, *warning_mark_{};
  Fl_Box *warning_status_{}, *accessibility_status_{};
  int width_{}, strip_top_{};
};

// The Profile tab: identity, executable and window matching fields
// (editor_profile_page.cpp).
class ProfilePage final {
public:
  explicit ProfilePage(EditorApp &app) noexcept : app_(app) {}
  void build(FormBuilder &builder);
  [[nodiscard]] Fl_Group *group() const { return profile_tab_; }
  // Fills every field from the document, or clears the identity for no document.
  void show(const layerc::core::GameProfile &profile);
  void show(const layerc::core::GameProfile *profile);
  // Writes only the identity line, so a refresh cannot disturb typing.
  void show_identity(const std::string &profile_id);
  // Options > Show advanced settings: Profile ID and matching fields.
  void show_advanced(bool shown);
  void focus_advanced();
  // replace_application: the caller supplies the match (Use selected task),
  // so the Application field is not interpreted and cannot reject it.
  [[nodiscard]] std::optional<FieldBufferError> read(core::GameProfile &candidate,
                                                     bool replace_application = false) const;
  void accepted(const core::GameMatch &game);
  void focus_name();
  void place(RowFlow &flow);
  [[nodiscard]] bool owns(const Fl_Widget *widget) const;

private:
  friend struct EditorAppTestAccess;
  [[nodiscard]] Fl_Input *name() const { return name_; }
  [[nodiscard]] Fl_Input *application() const;
  [[nodiscard]] Fl_Input *folder() const;
  [[nodiscard]] Fl_Check_Button *exact_path() const { return exact_path_; }
  [[nodiscard]] Fl_Button *choose_running() const { return choose_running_; }
  [[nodiscard]] Fl_Input *window_class() const { return window_class_; }
  [[nodiscard]] Fl_Input *window_title() const { return window_title_; }
  [[nodiscard]] Fl_Input *profile_id() const { return profile_id_; }
  void browse_application();
  void exact_path_toggled();
  void folder_typed();
  // Reads one edited matcher field; the text is why it is refused, or empty.
  [[nodiscard]] std::string read_application(core::GameMatch &game) const;
  [[nodiscard]] std::string read_folder(core::GameMatch &game, bool application_valid) const;
  // Shows what else the stored match needs: the exact path while there is one,
  // and the folder in words while its field is hidden. True when rows moved.
  bool show_constraints();
  std::function<std::optional<std::string>()> choose_application_;
  EditorApp &app_;
  Fl_Group *profile_tab_{};
  Fl_Input *name_{};
  kit::TextField *application_{};
  kit::TextField *folder_{};
  // The field texts that stand for the document's match. A field that still
  // has its text was not edited, so reading the form leaves its part alone.
  std::optional<std::string> accepted_application_;
  std::string accepted_folder_;
  bool accepted_exact_{};
  std::string stored_path_, stored_folder_;
  bool advanced_shown_{};
  Fl_Check_Button *exact_path_{};
  Fl_Output *exact_value_{};
  Fl_Box *folder_note_{};
  Fl_Button *choose_running_{};
  Fl_Input *window_class_{};
  Fl_Input *window_title_{};
  Fl_Input *profile_id_{};
  Fl_Button *browse_{};
  kit::Heading *title_{};
  Fl_Button *advanced_{};
};

// The Cooldowns tab: the list, its buttons and the selected-item fields,
// including the read-only binding, cooldown ID and groups outputs.
class CooldownPage final {
public:
  explicit CooldownPage(EditorApp &app) noexcept : app_(app) {}
  void build(FormBuilder &builder);
  [[nodiscard]] Fl_Group *group() const { return cooldown_tab_; }
  void clear_list();
  void fill_list(const layerc::core::GameProfile &profile, std::optional<std::size_t> selected);
  void show(const layerc::core::GameProfile &profile, std::optional<std::size_t> index);
  // The F17 field-specific messages, verbatim, or nullopt when the buffer is valid.
  [[nodiscard]] std::optional<FieldBufferError> read(layerc::core::CooldownDefinition &item) const;
  void focus_name();
  // Options > Show advanced settings: charges and binding policies.
  void show_advanced(bool shown);
  // The heading, then the list with its buttons at the right.
  void place_list(int x, int y, int width, int height);
  // The shortest list that still leaves room for the buttons and their reason.
  // Without `messages`, the height that no passing message changes.
  [[nodiscard]] int list_minimum(bool messages = true) const;
  void place_fields(RowFlow &flow);
  // Whether other keys changed which row the capture buttons belong on.
  [[nodiscard]] bool binding_row_stale() const;
  [[nodiscard]] Fl_Group *fields_group() const { return cooldown_fields_; }
  [[nodiscard]] Fl_Button *capture_key_button() const { return capture_key_; }
  [[nodiscard]] bool owns_list(const Fl_Widget *widget) const;
  [[nodiscard]] bool owns(const Fl_Widget *widget) const;

private:
  friend struct EditorAppTestAccess;
  [[nodiscard]] ContextBrowser *list() const { return cooldowns_; }
  [[nodiscard]] Fl_Input *name() const { return cooldown_name_; }
  [[nodiscard]] Fl_Input *duration() const;
  [[nodiscard]] Fl_Input *active_duration() const { return active_duration_; }
  [[nodiscard]] Fl_Input *charges() const { return charges_; }
  [[nodiscard]] Fl_Choice *recovery() const { return recovery_; }
  [[nodiscard]] Fl_Choice *retrigger() const { return retrigger_; }
  [[nodiscard]] Fl_Output *binding_output() const { return binding_; }
  [[nodiscard]] int binding_text_width() const;
  [[nodiscard]] Fl_Button *capture_hid_button() const { return capture_hid_; }
  [[nodiscard]] Fl_Output *cooldown_id_output() const { return cooldown_id_; }
  [[nodiscard]] Fl_Output *groups_output() const { return groups_; }
  EditorApp &app_;
  Fl_Group *cooldown_tab_{};
  Fl_Group *cooldown_fields_{};
  ContextBrowser *cooldowns_{};
  Fl_Button *remove_{};
  Fl_Box *remove_reason_{};
  Fl_Input *cooldown_name_{};
  kit::NumberField *duration_{};
  Fl_Input *active_duration_{};
  Fl_Box *active_hint_{};
  Fl_Input *charges_{};
  Fl_Choice *recovery_{};
  Fl_Choice *retrigger_{};
  Fl_Output *binding_{};
  // The width left beside the capture buttons, and whether they are under it.
  int binding_room_{};
  bool binding_wrapped_{};
  Fl_Button *capture_key_{};
  Fl_Button *capture_hid_{};
  Fl_Output *cooldown_id_{};
  Fl_Output *groups_{};
  Fl_Button *add_button_{};
  Fl_Box *heading_{}, *timing_heading_{};
};

// The Bindings tab: the list and the key/mouse inputs. Binding a chord to a
// cooldown lives on the Cooldowns tab (Capture key).
class BindingPage final {
public:
  explicit BindingPage(EditorApp &app) noexcept : app_(app) {}
  void build(FormBuilder &builder);
  [[nodiscard]] Fl_Group *group() const { return binding_tab_; }
  void clear_list();
  void fill_list(const layerc::core::GameProfile &profile, int selected);
  [[nodiscard]] std::string key_code() const;
  [[nodiscard]] int mouse() const;
  [[nodiscard]] bool owns_list(const Fl_Widget *widget) const;
  void place(RowFlow &flow);
  [[nodiscard]] bool owns(const Fl_Widget *widget) const;

private:
  friend struct EditorAppTestAccess;
  [[nodiscard]] ContextBrowser *list() const { return bindings_; }
  [[nodiscard]] Fl_Input *key_code_field() const { return key_code_; }
  [[nodiscard]] Fl_Choice *mouse_choice() const { return mouse_button_; }
  EditorApp &app_;
  Fl_Group *binding_tab_{};
  ContextBrowser *bindings_{};
  Fl_Input *key_code_{};
  Fl_Choice *mouse_button_{};
  Fl_Button *remove_button_{};
  Fl_Button *add_key_button_{};
  Fl_Button *add_mouse_button_{};
  Fl_Box *heading_{};
};

// The Panels tab: the list, its buttons and the placement fields.
class PanelPage final {
public:
  explicit PanelPage(EditorApp &app) noexcept : app_(app), items_(app) {}
  void build(FormBuilder &builder);
  [[nodiscard]] Fl_Group *group() const { return panel_tab_; }
  [[nodiscard]] PanelItemsControls &items() { return items_; }
  [[nodiscard]] const PanelItemsControls &items() const { return items_; }
  void clear_list();
  void clear_items();
  void fill_list(const layerc::core::GameProfile &profile, std::optional<std::size_t> selected);
  void show(const layerc::core::GameProfile &profile, std::optional<std::size_t> selected);
  [[nodiscard]] std::optional<FieldBufferError> read(layerc::core::Panel &item) const;
  // Panel > Choose colors: edits copies of the current field buffers in
  // the modal dialog; accepted values return through field_changed, so a
  // missing Application keeps them pending instead of applying early.
  void choose_colors();
  [[nodiscard]] bool owns_list(const Fl_Widget *widget) const;
  [[nodiscard]] bool owns(const Fl_Widget *widget) const;
  void show_position(bool active);
  // Options > Show advanced settings: layout, style and X/Y. Hidden fields keep
  // their values; read() still writes their unchanged buffers.
  void show_advanced(bool shown);
  // Direct Drag is offered only inside a started on-window edit session.
  void show_direct_drag(bool available, bool enabled);
  // Replaces only the X/Y buffers, keeping other pending field text.
  void show_anchor(double x, double y);
  [[nodiscard]] bool direct_drag_enabled() const;
  // Recomputes the overlay contrast line from the colour fields' text.
  void update_contrast();
  void place(RowFlow &flow, bool with_position);
  // Position on window sits in the preview corner, just before `preview` in
  // `content`. Without a preview it joins the look slot.
  void host_position(Fl_Group &content, const Fl_Widget *preview);
  void place_position(int x, int y, int width);
  [[nodiscard]] Fl_Widget *position_control() const;

private:
  friend struct EditorAppTestAccess;
  // The one colour-buffer reader shared by read() and choose_colors().
  [[nodiscard]] std::optional<FieldBufferError> read_colors(PanelColorValues &values) const;
  // The panel a color dialog was opened for. The dialog must not outlive it:
  // the panel's document, edit generation or identity may move meanwhile.
  struct ColorTarget {
    std::filesystem::path path;
    std::uint64_t generation{};
    std::string panel_id;
    bool operator==(const ColorTarget &) const = default;
  };
  [[nodiscard]] std::optional<ColorTarget> color_target() const;
  // Explains the refusal when the target moved.
  [[nodiscard]] bool still_open(const ColorTarget &target);
  // Opens Choose color for one bar color (OverlayColorPart order).
  void choose_color_part(std::size_t part);
  void show_swatches();
  // `room` is the line as it would be with the bar's text shown.
  void set_contrast(const std::string &line, const std::string &room);
  // The panel list and name show for more than one panel, or with advanced
  // settings: one panel needs no choosing. False when nothing changed.
  bool show_panel_rows();
  EditorApp &app_;
  Fl_Group *panel_tab_{}, *panel_fields_{};
  Fl_Box *heading_{};
  std::size_t panel_count_{1};
  bool advanced_shown_{};
  ContextBrowser *panels_{};
  Fl_Input *panel_name_{}, *anchor_x_{}, *anchor_y_{};
  kit::NumberField *bar_width_{}, *bar_height_{};
  Fl_Input *fill_{}, *background_{}, *border_{}, *text_color_{};
  std::array<kit::ColorButton *, 4> color_buttons_{};
  Fl_Choice *layout_{}, *style_{};
  Fl_Check_Button *show_text_{}, *hide_ready_{};
  PanelItemsControls items_;
  Fl_Button *add_button_{};
  Fl_Button *remove_button_{};
  Fl_Button *position_button_{};
  Fl_Check_Button *direct_drag_{}; // on_window_edit_sessions() only
  bool direct_drag_available_{};
  bool direct_drag_enabled_{};
  EditorStatusMark *contrast_mark_{};
  Fl_Box *contrast_line_{};
  Fl_Box *drag_hint_{};
  std::string contrast_text_, contrast_room_;
  [[nodiscard]] static const char *drag_hint_text(bool preview_shown);
};

} // namespace layerc::editor
