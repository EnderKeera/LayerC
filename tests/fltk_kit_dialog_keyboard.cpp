#include "fltk_kit_geometry_fixture.hpp"

namespace {
void dialog_key_outcomes(editor::EditorApp &app, const core::GameProfile &profile) {
  for (const int key : {FL_Escape, FL_Enter}) {
    const bool accept = key == FL_Enter;
    {
      editor::CooldownGroupsDialog dialog(app.session);
      dialog.show();
      if (auto *add = control<Fl_Button>(dialog, "&Add group")) add->do_callback();
      dialog.mode->value(1);
      dialog.mode->do_callback();
      dialog.name->value("Keyboard group");
      close_by_key(dialog, dialog.name, key);
      const auto &groups = app.session.document().profile().cooldown_groups;
      expect(
          dialog.applied == accept &&
              (accept ? groups.size() == 1 && groups[0].name == "Keyboard group" : groups.empty()),
          "only Enter commits the staged group");
    }
    {
      editor::ExportSelectionDialog dialog(app.session.profiles().profiles, 0);
      dialog.show();
      close_by_key(dialog, dialog.profiles.front(), key);
      expect(accept ? dialog.selection == std::vector<std::size_t>{0} : !dialog.selection,
             "only Enter returns the checked export rows");
    }
    {
      std::optional<core::OverlayItem> applied;
      editor::PanelItemDialog dialog(profile, {}, {}, [&](const auto &draft) {
        applied = draft.item;
        return std::nullopt;
      });
      dialog.show();
      close_by_key(dialog, control<Fl_Check_Button>(dialog), key);
      expect(accept ? applied && std::get<core::CooldownItem>(applied->content).cooldown_id ==
                                     profile.cooldowns.front().id
                    : !applied,
             "only Enter applies the overlay item for the selected cooldown");
    }
    {
      std::optional<editor::EditorOptions> committed;
      editor::OptionsWindow dialog(
          {}, {}, 640,
          [&](const auto &value) {
            committed = value;
            return std::nullopt;
          },
          [](const auto &) {}, {}, true);
      dialog.show();
      auto *visual = control<Fl_Check_Button>(dialog, "Enable &visual recognition");
      if (expect(visual != nullptr, "Options has the visual recognition field")) {
        visual->value(0);
        visual->do_callback();
        close_by_key(dialog, visual, key);
        expect(accept ? committed && !committed->visual_recognition : !committed,
               "only Enter commits the edited option");
      }
    }
    {
      ModalProbe probe("Panel colors — LayerE", [&](Fl_Window &window) {
        auto *fill = control<Fl_Input>(window);
        auto *label = fill ? editor::accessibility::accessible_label(*fill) : nullptr;
        if (expect(label && name(*label) == "Fill #RRGGBB",
                   "Panel colors labels the first Hex field")) {
          fill->value("#123456");
          close_by_key(window, fill, key);
        }
      });
      const auto result = editor::edit_panel_colors(*app.main_window(), {}, "panel fixture", true);
      expect(accept ? result && result->values[0] == 0x123456 : !result,
             "only Enter returns the edited panel color");
    }
    {
      ModalProbe probe("Appearance — LayerE", [&](Fl_Window &window) {
        auto *save = control<Fl_Button>(window, "OK");
        auto *cancel = control<Fl_Button>(window, "Cancel");
        expect(save && cancel && save->visible_r() && cancel->visible_r() &&
                   save->y() == cancel->y() && save->x() < cancel->x() &&
                   save->y() + save->h() <= window.h() && cancel->x() + cancel->w() <= window.w() &&
                   editor::is_primary_button(*save),
               "the appearance footer is OK then Cancel, primary first, within the window");
        auto *theme = control<Fl_Choice>(window);
        auto *label = theme ? editor::accessibility::accessible_label(*theme) : nullptr;
        expect(label && name(*label) == "&Preset", "Appearance labels the Preset choice");
        if (theme) {
          theme->value(static_cast<int>(editor::EditorTheme::system));
          theme->do_callback();
        }
        close_by_key(window, control<Fl_Input>(window), key);
      });
      const auto result = editor::edit_editor_appearance({}, *app.main_window(), nullptr, nullptr);
      expect(accept ? result && result->theme == editor::EditorTheme::system : !result,
             "only Enter returns the staged appearance");
    }
    {
      // A failed save keeps the dialog open with the staged choices: the
      // failure mark and text show, and focus returns to OK.
      ModalProbe probe("Appearance — LayerE", [&](Fl_Window &window) {
        auto *save = control<Fl_Button>(window, "OK");
        if (!expect(save, "the appearance save-failure fixture finds OK")) return;
        save->do_callback();
        const std::function<editor::EditorStatusMark *(Fl_Group &)> find_mark =
            [&find_mark](Fl_Group &group) -> editor::EditorStatusMark * {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            if (auto *mark = dynamic_cast<editor::EditorStatusMark *>(child)) return mark;
            if (auto *nested = dynamic_cast<Fl_Group *>(child))
              if (auto *found = find_mark(*nested)) return found;
          }
          return nullptr;
        };
        const std::function<bool(Fl_Group &)> shows_failure = [&shows_failure](Fl_Group &group) {
          for (int i = 0; i < group.children(); ++i) {
            auto *child = group.child(i);
            if (auto *box = dynamic_cast<Fl_Box *>(child);
                box && box->label() &&
                std::string(box->label()).find("Could not save") != std::string::npos)
              return true;
            if (auto *nested = dynamic_cast<Fl_Group *>(child))
              if (shows_failure(*nested)) return true;
          }
          return false;
        };
        auto *mark = find_mark(window);
        expect(window.shown() && mark && mark->kind() == editor::StatusKind::failure &&
                   shows_failure(window) && Fl::focus() == save,
               "a failed appearance save stays open with the failure mark, its text, and focus on "
               "Save");
      });
      const auto result = editor::edit_editor_appearance(
          {}, *app.main_window(), nullptr, nullptr, nullptr,
          [](const editor::EditorAppearance &) -> std::optional<std::string> {
            return std::string{"Could not save the appearance (test fixture)."};
          });
      expect(!result, "a failed appearance save returns no appearance");
    }
    {
      editor::DiagnosticsWindow dialog([] { return editor::DaemonStatus{}; });
      dialog.show();
      auto *window = Fl::first_window();
      if (expect(window && name(*window) == "Runtime diagnostics — LayerE", "diagnostics is shown"))
        close_by_key(*window, control<Fl_Input>(*window), key);
      expect(!dialog.shown(), "either key closes diagnostics");
    }
    const auto text_dialog = [&](const char *title, auto open) {
      ModalProbe probe(title, [&](Fl_Window &w) {
        auto *field = control<Fl_Input>(w);
        close_by_key(w, field ? static_cast<Fl_Widget *>(field) : control<Fl_Browser>(w), key);
      });
      open();
    };
    text_dialog("About LayerE",
                [&] { editor::show_about_dialog(*app.main_window(), "Offline", "Fixture"); });
    {
      ModalProbe probe("Keyboard shortcuts — LayerE", [&](Fl_Window &window) {
        auto *ok = control<Fl_Button>(window, "OK");
        expect(ok && editor::is_primary_button(*ok), "shortcuts use the primary OK action");
        close_by_key(window, ok, key);
      });
      app.command(editor::EditorCommand::shortcuts_help);
    }
    text_dialog("Text fixture", [&] {
      editor::show_text_dialog(*app.main_window(), "Text fixture", "Read-only text");
    });
  }
}
} // namespace

void fltk_kit_dialog_keyboard() {
  layerc::test::EditorTestEnvironment fixture("layerc-kit-dialog_keyboard",
                                              layerc::test::EditorTestScope::widget);
  const auto profile = write_fixture();
  editor::install_editor_style();
  editor::EditorApp app;
  app.build();
  app.show();
  Fl::check();
  dialog_key_outcomes(app, profile);
  app.main_window()->hide();
}
