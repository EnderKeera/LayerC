#pragma once

#include "automation_graph.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace layerc::editor {

// Unapplied Automation text and the rules for bringing it into a graph that may
// have changed since it was typed (undo, or an edit in the main window).

// The accepted graph and the selection when the typing began.
struct AutomationPendingBase {
  std::optional<layerc::core::AutomationProfile> graph;
  AutomationSelection selection;
};

// The Basic view's fields as they read now.
struct AutomationPendingFields {
  std::string name;
  bool enabled{};
  AutomationNodeFields node;
};

// Where the automation, rule and action of the base are in graph now; -1 for
// each part that is gone or can no longer be told apart.
[[nodiscard]] AutomationSelection
locate_pending(const AutomationPendingBase &base,
               const std::optional<layerc::core::AutomationProfile> &graph);

// The name and the enabled state are the automation's own; the other fields
// belong to the selected rule and action. Whether each part differs from the base:
[[nodiscard]] bool automation_fields_pending(const AutomationPendingBase &base,
                                             const AutomationPendingFields &typed);
[[nodiscard]] bool node_fields_pending(const AutomationPendingBase &base,
                                       const AutomationPendingFields &typed);

// As merge_pending_fields(), for the automation's own fields alone.
[[nodiscard]] std::optional<std::string>
merge_automation_fields(std::optional<layerc::core::AutomationProfile> &graph,
                        const AutomationPendingBase &base,
                        const AutomationPendingFields &typed);
// Those fields are in the document now, so the base takes them.
void accept_automation_fields(AutomationPendingBase &base, const AutomationPendingFields &typed);
// After Undo or another change to graph: whichever of the two the user has not
// changed since the base takes the value from graph, in the base as well.
void follow_automation_fields(AutomationPendingBase &base, AutomationPendingFields &typed,
                              const std::optional<layerc::core::AutomationProfile> &graph);

// Writes only the fields that differ from the base, so newer changes to the
// others stay. Returns the refusal; the caller then drops graph.
[[nodiscard]] std::optional<std::string>
merge_pending_fields(std::optional<layerc::core::AutomationProfile> &graph,
                     const AutomationPendingBase &base,
                     const AutomationPendingFields &typed);

// Replaces graph with the parsed text, unless graph changed since the base:
// the text holds the whole graph and would undo that change. A parse error
// also fills json_error.
[[nodiscard]] std::optional<std::string>
replace_with_pending_json(std::optional<layerc::core::AutomationProfile> &graph,
                          const AutomationPendingBase &base,
                          const layerc::core::GameProfile &profile,
                          std::string_view text, JsonErrorLocation &json_error);

} // namespace layerc::editor
