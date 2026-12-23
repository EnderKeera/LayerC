#pragma once

#include <windows.h>

#include <functional>

namespace layerc::editor {

// Carries a worker thread's wake to the UI loop. notify() posts to a
// message-only window; its procedure defers to an FLTK timeout so `ready`
// always runs on the UI loop, outside FLTK's own event dispatch. Wakes that
// arrive before it runs are merged.
class WindowsUiNotifier final {
public:
  explicit WindowsUiNotifier(std::function<void()> ready);
  ~WindowsUiNotifier();
  WindowsUiNotifier(const WindowsUiNotifier &) = delete;
  WindowsUiNotifier &operator=(const WindowsUiNotifier &) = delete;

  [[nodiscard]] bool usable() const noexcept { return window_ != nullptr; }
  // Callable from any thread; does nothing once the notifier is gone.
  [[nodiscard]] std::function<void()> notify() const;

private:
  static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
  static void deliver(void *data);

  std::function<void()> ready_;
  HINSTANCE instance_{};
  HWND window_{};
  bool window_class_{};
  bool pending_{};
};

} // namespace layerc::editor
