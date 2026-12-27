#pragma once

#include "status_kind.hpp"

#include <optional>
#include <string>
#include <vector>

class Fl_Window;

namespace layerc::editor {

// The editor's one confirmation, message and single-line input prompt,
// built from the dialog kit instead of FLTK's stock fl_choice/fl_alert/
// fl_input boxes (DesignSystem.md, Dialog). Text is literal: '@' and '&'
// draw as themselves.
struct PromptRequest {
  Fl_Window *owner{};                // centres on it; may be null
  std::string title;                 // window caption
  std::string text;                  // body, wrapped at the dialog width
  std::vector<std::string> buttons;  // left to right; buttons[0] is primary
  int cancel_index{-1};              // Esc and window close; -1 = last button
  std::optional<StatusKind> mark;    // glyph before the text, for messages
  std::optional<std::string> input;  // initial value of a one-line input
};

struct PromptResult {
  int button{};       // index into PromptRequest::buttons
  std::string input;  // final input text when PromptRequest::input was set
};

[[nodiscard]] PromptResult run_prompt(const PromptRequest &request);

// Two-button confirmation: true only when the first (action) button closes it.
[[nodiscard]] bool confirm_prompt(Fl_Window *owner, std::string title, std::string text,
                                  std::string action);

// One OK button with a status glyph.
void message_prompt(Fl_Window *owner, std::string title, std::string text, StatusKind mark);

} // namespace layerc::editor
