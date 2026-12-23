#pragma once

#include "platform/win32/daemon_hub.hpp"
#include "platform/win32/ui_notifier.hpp"

#include <functional>
#include <string>
#include <utility>

namespace layerc::editor {

// Delivers LayerD's visual recognition state to the UI loop: once at the
// start, then whenever LayerD changes it or its connection closes.
class WindowsVisualStatusListener final {
public:
  WindowsVisualStatusListener(DaemonHub &hub, std::function<void(std::string)> changed)
      : hub_(hub), notifier_([this, changed = std::move(changed)] {
          changed(hub_.visual_status());
        }) {
    const auto notify = notifier_.notify();
    hub_.set_visual_listener(notify);
    notify();
  }
  ~WindowsVisualStatusListener() { hub_.set_visual_listener({}); }
  WindowsVisualStatusListener(const WindowsVisualStatusListener &) = delete;
  WindowsVisualStatusListener &operator=(const WindowsVisualStatusListener &) = delete;

  [[nodiscard]] bool usable() const noexcept { return notifier_.usable(); }

private:
  DaemonHub &hub_;
  WindowsUiNotifier notifier_;
};

} // namespace layerc::editor
