#include "platform/linux/editor_settings.hpp"
#include "platform/editor_options.hpp"
#include "kit/text_scale.hpp"
#include "layerc/core/json.hpp"
#include "layerc/platform/durable_file.hpp"
#include "layerc/platform/profile_store_linux.hpp"

#include <algorithm>
#include <filesystem>
#include <span>

namespace layerc::editor {
namespace {
namespace json = layerc::core::json;
constexpr std::size_t max_settings_bytes = 64 * 1024;

std::filesystem::path settings_path() {
  const auto roots = platform::profile_store_roots();
  if (roots.config_profiles.empty()) return {};
  return roots.config_profiles.parent_path() / "editor-settings.json";
}

bool &cached_show_advanced() {
  static bool cached{};
  static bool loaded{};
  if (loaded) return cached;
  loaded = true;
  const auto path = settings_path();
  if (path.empty()) return cached;
  const auto text = platform::read_durable_text(path, max_settings_bytes);
  if (!text) return cached;
  const auto parsed = json::parse(*text);
  const auto *root = std::get_if<json::Value>(&parsed);
  const auto *value = root && root->is_object() ? root->find("showAdvanced") : nullptr;
  if (value && value->is_bool()) cached = value->as_bool();
  return cached;
}

bool write_editor_settings(const int percent, const bool shown) {
  const auto path = settings_path();
  if (path.empty()) return false;
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (error || !platform::flush_directory_hierarchy(path.parent_path())) return false;
  std::string text = "{\"textScale\":";
  json::append_unsigned(text, static_cast<std::uint64_t>(percent));
  if (shown) text += ",\"showAdvanced\":true";
  text += "}\n";
  return platform::write_durable_file(path, std::as_bytes(std::span(text))) !=
         platform::DurablePublishOutcome::failed;
}
} // namespace

std::optional<int> read_linux_text_scale() {
  const auto path = settings_path();
  if (path.empty()) return std::nullopt;
  std::error_code error;
  if (!std::filesystem::exists(path, error) && !error) return default_editor_text_scale;
  const auto text = platform::read_durable_text(path, max_settings_bytes);
  if (!text) return std::nullopt;
  const auto parsed = json::parse(*text);
  const auto *root = std::get_if<json::Value>(&parsed);
  const auto *value = root && root->is_object() ? root->find("textScale") : nullptr;
  if (!value || !value->is_integer()) return std::nullopt;
  const auto choice = std::ranges::find(text_scale_choices, value->as_integer());
  if (choice == text_scale_choices.end()) return std::nullopt;
  return *choice;
}

bool save_platform_text_scale(const int percent) {
  return write_editor_settings(percent, cached_show_advanced());
}

bool load_editor_advanced_view() { return cached_show_advanced(); }

bool save_editor_advanced_view(const bool shown) {
  if (!write_editor_settings(current_editor_text_scale(), shown)) return false;
  cached_show_advanced() = shown;
  return true;
}
} // namespace layerc::editor
