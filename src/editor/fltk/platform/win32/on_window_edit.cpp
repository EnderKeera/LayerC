// The Windows on-window edit session: a thin client of the editor's one
// DaemonHub, which owns the live pipe. The hub's worker wakes the UI loop
// through a WindowsUiNotifier.
#include "platform/on_window_edit.hpp"
#include "platform/win32/daemon_hub.hpp"
#include "platform/win32/ui_notifier.hpp"

#include <utility>

namespace layerc::editor {
namespace {

thread_local std::function<bool()> release_for_test;

class HubOnWindowEdit final : public OnWindowEdit {
public:
  HubOnWindowEdit(DaemonHub &hub, std::function<void()> ready)
      : hub_(hub), notifier_(std::move(ready)) {
    if (usable()) hub_.set_edit_listener(notifier_.notify());
  }
  ~HubOnWindowEdit() override {
    hub_.set_edit_listener({});
    end(true);
  }
  HubOnWindowEdit(const HubOnWindowEdit &) = delete;
  HubOnWindowEdit &operator=(const HubOnWindowEdit &) = delete;

  [[nodiscard]] bool usable() const noexcept { return notifier_.usable(); }

  void begin(const std::uint64_t window, OnWindowEditBegin payload) override {
    session_ = hub_.begin_edit(window, std::move(payload));
  }
  void live_profile(std::string profile_json) override {
    hub_.edit_live_profile(session_, std::move(profile_json));
  }
  void anchor(std::string panel_id, const double x, const double y,
              const bool final) override {
    hub_.edit_anchor(session_, std::move(panel_id), x, y, final);
  }
  void select_panel(std::string panel_id) override {
    hub_.edit_select_panel(session_, std::move(panel_id));
  }
  void direct_drag(const bool enabled) override { hub_.edit_direct_drag(session_, enabled); }
  void end(const bool notify) override {
    if (session_ == 0) return;
    hub_.end_edit(session_, notify);
    session_ = 0;
  }
  [[nodiscard]] std::vector<OnWindowEditEvent> take_events() override {
    auto events = hub_.take_edit_events(session_);
    for (const auto &event : events)
      if (event.kind == OnWindowEditEvent::Kind::ended ||
          event.kind == OnWindowEditEvent::Kind::expired)
        session_ = 0;
    return events;
  }

private:
  DaemonHub &hub_;
  WindowsUiNotifier notifier_;
  std::uint64_t session_{};
};

} // namespace

bool on_window_edit_sessions() noexcept { return true; }

bool on_window_direct_drag_released() {
  if (release_for_test) return release_for_test();
  const auto *hub = product_daemon_hub_if_created();
  return !hub || hub->direct_drag_released();
}

void set_on_window_release_for_test(std::function<bool()> released) {
  release_for_test = std::move(released);
}

std::unique_ptr<OnWindowEdit> make_on_window_edit(std::function<void()> ready) {
  auto edit = std::make_unique<HubOnWindowEdit>(product_daemon_hub(), std::move(ready));
  if (!edit->usable()) return nullptr;
  return edit;
}

} // namespace layerc::editor
