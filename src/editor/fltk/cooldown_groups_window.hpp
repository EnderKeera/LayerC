#pragma once

#include "editor_session.hpp"

#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include <optional>
#include <vector>

class Fl_Check_Button;
class Fl_Choice;
class Fl_Hold_Browser;
class Fl_Input;
class Fl_Widget;
class Fl_Window;

namespace layerc::editor {
class EditorAccessibility;

// Demand-created modal. All fields remain local until a complete, validated
// session edit succeeds; Cancel and a refused Save groups have no effects.
class CooldownGroupsDialog final : public kit::DialogWindow {
public:
  CooldownGroupsDialog(EditorSession &session, Fl_Window *owner = nullptr,
                       EditorAccessibility *a11y = nullptr);
  void run();
  Fl_Hold_Browser *groups{};
  Fl_Input *id{}, *name{}, *duration{}, *charges{};
  Fl_Choice *mode{}, *recovery{}, *retrigger{};
  std::vector<Fl_Check_Button *> members;
  bool applied{};

private:
  struct GroupsContent;
  EditorSession &session_;
  core::GameProfile source_;
  std::vector<core::CooldownGroup> staged_;
  GroupsContent *content_{};
  EditorAccessibility *a11y_{};
  std::optional<kit::DialogFrame> frame_;
  int selected_{-1};
  void show_error(const std::string &text, Fl_Widget *field = nullptr);
  void clear_error();
  [[nodiscard]] Fl_Widget *field_for_error(const core::ProfileError &error);
  void fill_list();
  void load();
  [[nodiscard]] bool read_fields();
  void select();
  void add();
  void remove();
  void apply();
};
} // namespace layerc::editor
