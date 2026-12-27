#pragma once

#include "layerc/core/types.hpp"
#include <optional>

class Fl_Window;

namespace layerc::editor {
class EditorAccessibility;

// Only input aimed at the modal capture dialog is read: physical key events,
// presses on its mouse capture area, and gamepad presses while focused.
// Existing generic HID bindings are not changed by this dialog.
[[nodiscard]] std::optional<layerc::core::InputChord> capture_focused_binding(
    Fl_Window *owner = nullptr, EditorAccessibility *a11y = nullptr);

// Gallery seams over the production dialog, whose class stays in the .cpp so
// this header remains FLTK-free for platform/services.hpp consumers. Each is
// a no-op unless the window is the capture dialog.
void binding_capture_record_gallery_key(Fl_Window &window);
void binding_capture_refuse_gallery_pointer(Fl_Window &window);
} // namespace layerc::editor
