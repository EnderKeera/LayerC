#include "platform/win32/ui_notifier.hpp"

#include <FL/Fl.H>

#include <utility>

namespace layerc::editor {
namespace {

constexpr wchar_t notify_class[] = L"LayerC.LayerE.FLTK.Notify";
constexpr UINT notify_message = WM_APP + 1;

} // namespace

WindowsUiNotifier::WindowsUiNotifier(std::function<void()> ready)
    : ready_(std::move(ready)), instance_(GetModuleHandleW(nullptr)) {
  WNDCLASSW definition{};
  definition.lpfnWndProc = procedure;
  definition.hInstance = instance_;
  definition.lpszClassName = notify_class;
  // A second instance reuses the class an earlier one registered.
  window_class_ = RegisterClassW(&definition) != 0;
  window_ = CreateWindowExW(0, notify_class, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                            instance_, this);
}

WindowsUiNotifier::~WindowsUiNotifier() {
  Fl::remove_timeout(deliver, this);
  if (window_ != nullptr) DestroyWindow(window_);
  if (window_class_) (void)UnregisterClassW(notify_class, instance_);
}

std::function<void()> WindowsUiNotifier::notify() const {
  return [window = window_] {
    if (window != nullptr) (void)PostMessageW(window, notify_message, 0, 0);
  };
}

LRESULT CALLBACK WindowsUiNotifier::procedure(const HWND window, const UINT message,
                                              const WPARAM wparam, const LPARAM lparam) {
  if (message == WM_NCCREATE) {
    const auto *create = reinterpret_cast<const CREATESTRUCTW *>(lparam);
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
  } else if (message == notify_message) {
    auto *self = reinterpret_cast<WindowsUiNotifier *>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self != nullptr && !self->pending_) {
      self->pending_ = true;
      Fl::add_timeout(0.0, deliver, self);
    }
    return 0;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

void WindowsUiNotifier::deliver(void *data) {
  auto &self = *static_cast<WindowsUiNotifier *>(data);
  self.pending_ = false;
  if (self.ready_) self.ready_();
}

} // namespace layerc::editor
