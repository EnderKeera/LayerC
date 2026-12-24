#pragma once

#include "status_kind.hpp"

#include <FL/Fl_Multiline_Output.H>

#include <string>
#include <vector>

namespace layerc::editor {

// One short state on the status strip, such as "LayerD: connected".
struct StripState {
  StatusKind kind{StatusKind::none};
  std::string text;
};

// One half of the main window's status strip (DesignSystem.md, StatusStrip).
// Its value is the full message: a screen reader reads it, the tooltip shows it
// and Ctrl+C copies it. The strip paints only the short states, on one line.
class StripStatus final : public Fl_Multiline_Output {
public:
  enum class Edge { left, right };
  StripStatus(const char *name, Edge edge);
  // `kind` is the message's most severe state.
  void set(StatusKind kind, std::vector<StripState> states, const std::string &message);
  [[nodiscard]] StatusKind kind() const noexcept { return kind_; }
  // The width that shows every state whole, margins included.
  [[nodiscard]] int natural_width() const;
  int handle(int event) override;

private:
  void draw() override;
  Edge edge_;
  StatusKind kind_{StatusKind::none};
  std::vector<StripState> states_;
};

} // namespace layerc::editor
