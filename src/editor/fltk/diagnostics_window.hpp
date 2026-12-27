#pragma once

#include "daemon_link.hpp"

#include <functional>
#include <memory>
#include <string>

class Fl_Window;

namespace layerc::editor {

// Modeless Runtime Diagnostics view of the daemon's status snapshot. It is
// refreshed only on open and on request (no timers or threads) and its text
// comes from the shared runtime_diagnostics_view formatter.
class DiagnosticsWindow final {
public:
  explicit DiagnosticsWindow(std::function<DaemonStatus()> status = query_daemon_status,
                             std::function<DaemonCommandResult()> retry = request_visual_retry);
  ~DiagnosticsWindow();
  DiagnosticsWindow(const DiagnosticsWindow &) = delete;
  DiagnosticsWindow &operator=(const DiagnosticsWindow &) = delete;
  void show();
  void hide();
  void refresh();
  [[nodiscard]] bool shown() const;
  [[nodiscard]] const std::string &raw_json() const { return raw_json_; }

private:
  class View;
  void retry_visual();

  std::unique_ptr<View> window_;
  std::function<DaemonStatus()> status_;
  std::function<DaemonCommandResult()> retry_;
  std::string raw_json_, retry_outcome_;
};

// Modal read-only text with Close and, when copy_text is not empty, a
// "Copy details" button that places copy_text on the clipboard and closes.
// True when the text was copied.
bool show_text_dialog(Fl_Window &owner, const char *title, const std::string &text,
                      const std::string &copy_text = {});

// About LayerE, with a "Copy details" button for version and runtime state.
bool show_about_dialog(Fl_Window &owner, const std::string &daemon_summary,
                       const std::string &accessibility);

} // namespace layerc::editor
