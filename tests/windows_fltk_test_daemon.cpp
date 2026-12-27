#include "editor_test_environment.hpp"
#include "platform/services.hpp"
#include "platform/win32/daemon_hub.hpp"

namespace {
std::vector<std::unique_ptr<layerc::editor::DaemonHub>> hubs;

bool stand_in_recycle(const std::span<const std::filesystem::path> files) {
  for (const auto &file : files) {
    std::error_code error;
    if (std::filesystem::remove_all(file, error) == 0 || error) return false;
    layerc::test::recycled_files().push_back(file);
  }
  return true;
}
}

namespace layerc::test {

std::vector<std::filesystem::path> &recycled_files() {
  static std::vector<std::filesystem::path> files;
  return files;
}

void push_editor_test_daemon(const std::filesystem::path &identity,
                             std::function<bool()> start) {
  editor::set_recycle_files_for_testing(stand_in_recycle);
  recycled_files().clear();
  hubs.push_back(std::make_unique<editor::DaemonHub>(editor::DaemonHubEnvironment{
      .pipe_name = L"\\\\.\\pipe\\" + identity.native(),
      .expected_server_process_id = GetCurrentProcessId(),
      .start_daemon = std::move(start),
      .signal_reload = {},
  }));
}

void pop_editor_test_daemon() noexcept { hubs.pop_back(); }

} // namespace layerc::test

namespace layerc::editor {

DaemonHub &product_daemon_hub() {
  if (hubs.empty()) throw std::logic_error("The Windows editor needs a private daemon fixture");
  return *hubs.back();
}

} // namespace layerc::editor
