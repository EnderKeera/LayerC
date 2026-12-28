#pragma once

#include "automation_controls.hpp"
#include "automation_editor.hpp"
#include "automation_graph.hpp"
#include "automation_pending.hpp"
#include "automation_sentence.hpp"
#include "automation_simulator.hpp"
#include "automation_trace_client.hpp"
#include "editor_app.hpp"
#include "status_kind.hpp"
#include "status_voice.hpp"
#include "steady_timeout.hpp"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Internal to automation_editor.cpp and automation_editor_*.cpp.
namespace layerc::editor {
inline constexpr const char *window_caption = "Automation — LayerE";
// Every view shows the caption, so a recording is never out of sight.
inline constexpr const char *recording_caption = "Automation — LayerE — live trace on";

struct LinuxAutomationEditor::Impl : AutomationControls {
  enum class Pending { none, basic, json };
  // What the simulator compiles, or why the pending text gives it nothing.
  struct SimulatorSource {
    std::string graph, refusal;
    bool operator==(const SimulatorSource &) const = default;
  };
  EditorApp &app;
  JsonErrorLocation last_json_error;
  AutomationSelection selection;
  std::vector<AutomationNodeRow> rows;
  AutomationSimulator simulator;
  LiveTraceLog trace;
  std::unique_ptr<AutomationTraceClient> trace_client;
  bool trace_gap{};
  std::string profile_id;
  std::optional<SimulatorSource> simulated_source; // of the last simulator reset
  std::optional<core::GameProfile> simulated_profile;
  std::string simulator_fault; // why nothing is compiled, if so
  // At most one view holds unapplied text; the other is read-only meanwhile.
  Pending pending{Pending::none};
  AutomationPendingBase pending_base;
  // The focused field as typed when its edit was accepted, and the text the
  // document gives for it. While that text stays the same, a refresh leaves the
  // field alone: refilling it would move the cursor and change what the next
  // key does ("1.0" is stored as 1).
  struct AcceptedText {
    Fl_Input *field{};
    std::string typed;
    std::optional<std::string> stored;
  } accepted;
  // The sentence on screen. Its choices are in form; the typed numbers stay in
  // their fields until typed_form() reads them.
  SimpleForm form;
  bool as_sentence{};
  std::map<const Fl_Choice *, SentenceOptions> blanks;
  // Where the button under a wiring warning goes.
  struct WiringTarget {
    std::optional<std::size_t> binding;
    AutomationSelection rule;
  };
  std::optional<WiringTarget> wiring_target;
  bool asking{}; // about the pending text, which must stay as it is meanwhile
  bool playing{};
  SteadyTimeout playback_timer;
  SteadyTimeout trace_timer{[this] { trace_tick(this); }};
  std::function<void()> relayout;

  Impl(EditorApp &owner, Fl_Group &group);
  ~Impl();

  // Construction (automation_editor_controls.cpp). Each view has its own builder.
  void build_basic();
  void build_sentence();
  void build_advanced();
  void build_simulation();
  void build_live_view();
  void bind(Fl_Widget &widget);
  // The field keeps its plain label as its spoken name; the RowLabel shows the
  // same words with the access key.
  void key_label(Fl_Widget &field, const char *text);
  Fl_Button *button(int x, int y, int width, const char *label);
  Fl_Input *input(int x, int y, int width, const char *label, bool edit = true);
  Fl_Choice *choice(int x, int y, int width, const char *label);
  Fl_Check_Button *check(int x, int y, int width, const char *label);
  AutomationList *browser(int x, int y, int width, int height, const char *label);

  // The document in the controls, and which of them are usable
  // (automation_editor_view.cpp).
  void show_view();
  // Pending text stays in its own view's controls, and a recording goes on.
  void switch_view();
  // One pending buffer at a time: typing in both views would leave two texts
  // that each replace the other, so the view without it is read-only.
  // Returns whether a reason line changed and the window needs a new layout.
  bool update_availability();
  void fill(Fl_Input &field, const std::string &text);
  void fill_node(const AutomationNodeFields &fields);
  // Fills the selected rule's fields and chooses between them and the sentence.
  void show_rule(const std::optional<core::AutomationProfile> &graph);
  // Empty copy plus its accessible description apply only while the list
  // is empty; any other state clears both so nothing stale survives.
  void apply_empty_state(AutomationList &list, const EditorEmptyState *copy);
  void refresh();
  void message(StatusKind kind, const std::string &text,
               StatusVoice voice = StatusVoice::announced);

  // The rule as a sentence, Try it and the wiring warnings
  // (automation_editor_sentence.cpp).
  [[nodiscard]] bool adding() const { return pending_base.added.has_value(); }
  void show_sentence(bool on);
  void load_sentence(const SimpleForm &loaded);
  void render_sentence();
  void fill_blank(Fl_Choice &choice, SentenceOptions options, const std::string &id,
                  const char *placeholder);
  // The form with the typed numbers in it. A number that is not one leaves the
  // form's own and says why.
  [[nodiscard]] SimpleForm typed_form(std::optional<std::string> &problem) const;
  void show_typed_form();
  // Starts a new rule for the automation at home, or for a new one without it.
  // Nothing enters the document before Apply or Save.
  void start_sentence(const SimpleForm &started, std::string name, int home);
  void automate(const ItemSentence &item);
  // The graph with the text on screen in it, and where its rule is.
  struct Draft {
    std::optional<core::AutomationProfile> graph;
    AutomationSelection rule;
    std::optional<std::string> refusal;
  };
  [[nodiscard]] Draft draft() const;
  void try_sentence();
  void clear_try();
  // Returns whether the lines changed and the window needs a new layout.
  bool show_wiring();
  void go_to_wiring();
  void capture_rule_input();
  // False when the widget is no part of the sentence.
  bool handle_sentence(Fl_Widget *widget);

  // Unapplied text, its validation and its way into the document
  // (automation_editor_pending.cpp).
  void set_pending(Pending next);
  void drop_pending();
  // Brings the pending text into a copy of the accepted graph and checks it.
  // Changes neither the document nor a control.
  [[nodiscard]] std::optional<std::string>
  compose_pending(const core::GameProfile &profile, std::optional<core::AutomationProfile> &graph,
                  JsonErrorLocation &json_error) const;
  [[nodiscard]] AutomationPendingFields typed_fields() const;
  // Brings the typed fields or the new sentence into graph; `where` gets the
  // rule's place in it.
  [[nodiscard]] std::optional<std::string>
  merge_typed(const core::GameProfile &profile, std::optional<core::AutomationProfile> &graph,
              AutomationSelection *where = nullptr) const;
  // The name and Automation enabled need no Apply: the check box counts at once,
  // the name when its field loses the focus. The rows stay in place, because the
  // click that took the focus may be on one of them.
  void commit_automation_fields();
  // The validation box describes the pending buffer while one exists; refresh()
  // restores the committed summary when the buffer is applied or discarded.
  void show_pending_validation();
  void show_json_error(JsonErrorLocation location);
  bool select_json_error();
  // For something the user asked for. Autosave and typing elsewhere only report
  // the error; taking the focus then would redirect the next key.
  [[nodiscard]] bool apply_requested();
  void discard();
  // Asked before anything here that would lose the pending text: closing,
  // another row, or a command that changes the graph. False keeps editing. A new
  // sentence that nobody touched needs no question, but stays open: the caller
  // drops it once it goes ahead, not when it may still stop.
  [[nodiscard]] bool settle_pending();
  void accept_pending();
  void validate_json();
  // The shared JSON writer emits CRLF for Windows edit controls; FLTK would
  // render each CR as a visible ^M, and the parser accepts plain LF.
  static std::string display_lines(std::string text);
  // An absent module edits and simulates as an empty graph for this profile,
  // so the template carries the base profile ID the parser requires.
  [[nodiscard]] std::string current_graph_json() const;
  // Another base profile can make pending text valid or invalid.
  void profile_changed();
  std::optional<std::string> read_pending(const core::GameProfile &profile,
                                          std::optional<core::AutomationProfile> &graph);

  // The simulator and its playback (automation_editor_simulator.cpp).
  static constexpr const char *play_label = "Pla&y";
  // Not the u: Breakpoint rule id shows at the same time.
  static constexpr const char *pause_label = "P&ause";
  void stop();
  void describe();
  // The simulator runs the pending text, so a graph can be tried before Apply.
  [[nodiscard]] SimulatorSource simulator_source() const;
  void rewind(StatusVoice voice = StatusVoice::announced);
  // Unchanged data keeps the progress; another graph or base profile rewinds.
  void sync_simulator();
  void clear_simulator();
  void tick();

  // The live trace, its recording and trace files (automation_editor_trace.cpp).
  void stop_live(const std::string &status = "Stopped. No LayerD subscription.");
  void show_recording();
  // A recording's log holds LayerD's events only, never simulator roots.
  void record_root(const core::AutomationEvent &root);
  void suspend();
  static void trace_tick(void *data);
  void trace_file(bool save);

  // What the controls do (automation_editor_commands.cpp).
  bool edit_graph(
      const std::function<AutomationEditResult(std::optional<core::AutomationProfile> &)> &edit,
      bool repair = false);
  void handle(Fl_Widget *widget);
};
} // namespace layerc::editor
