// Leaving an unsaved draft: every way out asks once, and neither answer writes.
#include "linux_editor_widget_fixture.hpp"

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace {
// Gives the same answer to every unsaved-changes prompt while it lives, and
// counts them, so a prompt that is missing or repeated is a failure.
class UnsavedPrompts final {
public:
  explicit UnsavedPrompts(std::string button) : button_(std::move(button)) {
    Fl::add_timeout(.01, answer, this);
  }
  ~UnsavedPrompts() { Fl::remove_timeout(answer, this); }
  UnsavedPrompts(const UnsavedPrompts &) = delete;
  UnsavedPrompts &operator=(const UnsavedPrompts &) = delete;
  [[nodiscard]] int count() const noexcept { return count_; }

private:
  static void answer(void *data) {
    auto &self = *static_cast<UnsavedPrompts *>(data);
    Fl::add_timeout(.01, answer, data);
    auto *modal = Fl::modal();
    if (!modal) return;
    auto *button = find_button(*modal, self.button_);
    if (button && modal->label() && std::string_view(modal->label()) == "Unsaved changes") {
      ++self.count_;
      button->do_callback();
    } else if (++self.strays_ >= 100) {
      modal->hide(); // an unexpected dialog must not hang the suite
    }
  }
  std::string button_;
  int count_{};
  int strays_{};
};

enum class DraftState { edited, duplicate, undone, redone };
enum class LeaveAction { close, switch_profile, new_profile };
} // namespace

// An edited or copied draft exists only in memory, so every way out must ask,
// whatever its history holds. An untouched new profile has nothing to lose and
// does not ask (parity_untouched_new_profile_is_clean).
void drafts_ask_before_every_way_out() {
  using Access = editor::EditorAppTestAccess;
  using Command = editor::EditorCommand;
  constexpr std::array states{std::pair{DraftState::edited, "edited"},
                              std::pair{DraftState::duplicate, "duplicate"},
                              std::pair{DraftState::undone, "undone"},
                              std::pair{DraftState::redone, "redone"}};
  constexpr std::array actions{std::pair{LeaveAction::close, "close"},
                               std::pair{LeaveAction::switch_profile, "switch"},
                               std::pair{LeaveAction::new_profile, "new"}};
  for (const auto &[state, state_name] : states) {
    for (const auto &[action, action_name] : actions) {
      const auto say = [&](const std::string_view text) {
        return std::string(state_name) + " draft, " + action_name + ": " + std::string(text);
      };
      Fixture fixture;
      fixture.store();
      editor::EditorApp app;
      show(app);
      if (!expect(app.session.has_document(), say("the saved profile opens"))) return;
      const auto stored = app.session.document().profile();
      const auto disk = layerc::test::read_file(fixture.path);

      if (state == DraftState::duplicate) {
        app.command(Command::duplicate);
      } else {
        app.command(Command::new_profile);
        Access::application(app)->value("draft.exe");
        app.field_changed(Access::application(app));
        Access::name(app)->value("Draft edited");
        app.field_changed(Access::name(app));
        if (state != DraftState::edited) app.command(Command::undo);
        if (state == DraftState::redone) app.command(Command::redo);
      }
      const auto profile = app.session.document().profile();
      const auto visual = app.session.document().visual();
      const auto automation = app.session.document().automation();
      const auto generation = app.session.edit_generation();
      const bool can_undo = app.session.can_undo(), can_redo = app.session.can_redo();
      const bool named = profile.name == "Draft edited";
      constexpr int draft_row = 2; // after the one stored profile
      if (!expect(app.session.is_draft() && app.session.has_unsaved_changes() &&
                      !Access::pending(app) && profile != stored &&
                      Access::profiles(app)->size() == draft_row &&
                      Access::profiles(app)->value() == draft_row &&
                      named == (state == DraftState::edited || state == DraftState::redone) &&
                      can_undo == (state != DraftState::duplicate) &&
                      can_redo == (state == DraftState::undone),
                  say("the draft is unsaved, selected and has the intended history")))
        return;

      const auto leave = [&] {
        switch (action) {
        case LeaveAction::close: Access::window(app).do_callback(); break;
        case LeaveAction::switch_profile:
          Access::profiles(app)->value(1);
          app.selection_changed(Access::profiles(app));
          break;
        case LeaveAction::new_profile: app.command(Command::new_profile); break;
        }
      };
      {
        UnsavedPrompts cancel("Cancel");
        leave();
        expect(cancel.count() == 1, say("asks once before Cancel"));
      }
      expect(Access::window(app).shown() && app.session.is_draft() &&
                 app.session.has_unsaved_changes() &&
                 app.session.document().profile() == profile &&
                 app.session.document().visual() == visual &&
                 app.session.document().automation() == automation,
             say("Cancel keeps the whole draft and its unsaved state"));
      expect(app.session.edit_generation() == generation &&
                 app.session.can_undo() == can_undo && app.session.can_redo() == can_redo &&
                 Access::name(app)->value() == profile.name &&
                 Access::profiles(app)->value() == draft_row,
             say("Cancel keeps the history, the shown fields and the draft's selected row"));
      {
        UnsavedPrompts discard("Discard");
        leave();
        expect(discard.count() == 1, say("asks once before Discard"));
      }
      if (action == LeaveAction::close) {
        expect(!Access::window(app).shown(), say("Discard closes the editor"));
      } else if (action == LeaveAction::switch_profile) {
        expect(app.session.document().path() == fixture.path &&
                   app.session.document().profile() == stored &&
                   !app.session.has_unsaved_changes() && !app.session.can_undo(),
               say("Discard opens the chosen profile"));
      } else {
        auto blank = editor::make_new_profile();
        blank.id = app.session.document().profile().id;
        expect(app.session.is_draft() && app.session.document().profile() == blank &&
                   !app.session.can_undo() && !app.session.can_redo(),
               say("Discard starts a blank draft without the old history"));
      }
      app.session.rescan();
      expect(disk && layerc::test::read_file(fixture.path) == disk &&
                 app.session.profiles().profiles.size() == 1,
             say("neither answer writes the store"));
      Access::window(app).hide();
    }
  }
}
