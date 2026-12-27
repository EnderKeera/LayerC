#pragma once

#include "layerc/platform/profile_store.hpp"

#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

class Fl_Button;
class Fl_Check_Button;
class Fl_Window;

namespace layerc::editor {
class EditorAccessibility;

class ExportSelectionDialog final : public kit::DialogWindow {
public:
  // Complete and summary scan rows both name the profile they refer to.
  template <typename Rows>
  ExportSelectionDialog(const Rows &entries, const std::size_t selected, Fl_Window *owner = nullptr,
                        EditorAccessibility *a11y = nullptr)
      : DialogWindow(1, 1, "Select profiles to export — LayerE") {
    build(profile_labels(entries), selected, owner, a11y);
  }
  void run();
  std::vector<Fl_Check_Button *> profiles;
  std::optional<std::vector<std::size_t>> selection;

private:
  struct ExportRows;
  template <typename Rows>
  static std::vector<std::string> profile_labels(const Rows &entries) {
    std::vector<std::string> labels;
    labels.reserve(entries.size());
    for (const auto &entry : entries)
      labels.push_back(entry.profile.name + " (" + entry.profile.id + ")");
    return labels;
  }
  void build(const std::vector<std::string> &entries, std::size_t selected, Fl_Window *owner,
             EditorAccessibility *a11y);
  void changed();
  void apply();
  void refuse();
  ExportRows *rows_{};
  Fl_Button *export_{};
  EditorAccessibility *a11y_{};
  std::optional<kit::DialogFrame> frame_;
  bool refused_{};
};
} // namespace layerc::editor
