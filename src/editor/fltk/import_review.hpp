#pragma once

class Fl_Window;

namespace layerc::editor {

class EditorAccessibility;
class EditorSession;
struct ImportPlan;

// Stages choices and reviews their exact destinations; never publishes files.
[[nodiscard]] bool review_profile_import(Fl_Window &owner, EditorSession &session,
                                         ImportPlan &plan, EditorAccessibility *accessibility);

} // namespace layerc::editor
