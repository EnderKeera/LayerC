#include "layerc/platform/settings_store.hpp"

#include <array>
#include <cstring>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include <windows.h>

namespace layerc::platform {
namespace {

constexpr wchar_t settings_registry_key[] = L"Software\\LayerC";
// Registry value name per BoolSetting, in enum order.
constexpr const wchar_t *bool_setting_values[] = {
    L"ExcludeFromCapture",       L"VisualRecognitionEnabled", L"VisualCaptureNoticeSeen",
    L"ExcludeEditorFromCapture", L"EditorAdvancedView",       L"Updates"};
static_assert(std::size(bool_setting_values) ==
              static_cast<std::size_t>(BoolSetting::launcher_updates) + 1U);
constexpr wchar_t editor_text_scale_value[] = L"EditorTextScale";
constexpr wchar_t cue_volume_value[] = L"SoundCueVolume";
constexpr wchar_t cues_muted_value[] = L"SoundCuesMuted";

constexpr const wchar_t *bool_value_name(const BoolSetting setting) noexcept {
  return bool_setting_values[static_cast<std::size_t>(setting)];
}

class UniqueHKey {
public:
  explicit UniqueHKey(HKEY key = nullptr) noexcept : key_(key) {}
  ~UniqueHKey() {
    if (key_ != nullptr) RegCloseKey(key_);
  }
  UniqueHKey(const UniqueHKey &) = delete;
  UniqueHKey &operator=(const UniqueHKey &) = delete;
  [[nodiscard]] HKEY get() const noexcept { return key_; }

private:
  HKEY key_;
};

struct OpenKeyResult {
  HKEY key{};
  LSTATUS status{ERROR_SUCCESS};
};

bool is_missing(const LSTATUS status) {
  return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}

// LAYERC_SETTINGS_KEY moves this process's settings to another HKCU key, the
// way LAYERC_PROFILE_DIR moves its profiles, so benchmarks and tests never
// write the user's own settings.
std::wstring settings_root() {
  std::array<wchar_t, 256> override_key{};
  const DWORD length = GetEnvironmentVariableW(L"LAYERC_SETTINGS_KEY", override_key.data(),
                                               static_cast<DWORD>(override_key.size()));
  if (length > 0 && length < override_key.size() && override_key[0] != L'\\')
    return std::wstring(override_key.data(), length);
  return settings_registry_key;
}

std::wstring registry_path(const std::wstring_view subkey) {
  std::wstring path = settings_root();
  if (!subkey.empty()) {
    path.push_back(L'\\');
    path.append(subkey);
  }
  return path;
}

OpenKeyResult open_layerc_key(const std::wstring_view subkey, const REGSAM access,
                              const bool create) {
  HKEY key{};
  const auto path = registry_path(subkey);
  const LSTATUS status = create ? RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0,
                                                  access, nullptr, &key, nullptr)
                                : RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, access, &key);
  return {.key = status == ERROR_SUCCESS ? key : nullptr, .status = status};
}

SettingWriteResult set_layerc_value(const std::wstring_view subkey,
                                    const std::wstring_view value_name, const DWORD type,
                                    const void *const data, const DWORD bytes) {
  const auto opened = open_layerc_key(subkey, KEY_SET_VALUE, true);
  if (opened.key == nullptr) return {.error = static_cast<std::uint32_t>(opened.status)};
  const UniqueHKey key(opened.key);
  const std::wstring name(value_name);
  const LSTATUS status =
      RegSetValueExW(key.get(), name.c_str(), 0, type, static_cast<const BYTE *>(data), bytes);
  return {.error = static_cast<std::uint32_t>(status)};
}

template <typename T>
SettingReadResult<T> read_error(const LSTATUS status) {
  return {.value = std::nullopt,
          .error = is_missing(status) ? 0U : static_cast<std::uint32_t>(status)};
}

SettingReadResult<std::vector<std::byte>> query_value(const std::wstring_view value_name,
                                                      const std::wstring_view subkey,
                                                      const DWORD type,
                                                      const std::size_t maximum_bytes) {
  if (maximum_bytes > std::numeric_limits<DWORD>::max())
    return {.value = std::nullopt, .error = ERROR_FILE_TOO_LARGE};
  const auto opened = open_layerc_key(subkey, KEY_QUERY_VALUE, false);
  if (opened.key == nullptr) return read_error<std::vector<std::byte>>(opened.status);
  const UniqueHKey key(opened.key);
  const std::wstring name(value_name);
  std::vector<std::byte> value(maximum_bytes);
  DWORD size = static_cast<DWORD>(maximum_bytes);
  const LSTATUS status =
      RegGetValueW(key.get(), nullptr, name.c_str(), type, nullptr, value.data(), &size);
  if (status == ERROR_MORE_DATA) return {.value = std::nullopt, .error = ERROR_FILE_TOO_LARGE};
  if (status != ERROR_SUCCESS) return read_error<std::vector<std::byte>>(status);
  if (size > maximum_bytes) return {.value = std::nullopt, .error = ERROR_FILE_TOO_LARGE};
  value.resize(size);
  return {.value = std::move(value), .error = 0};
}

// A value's exact type and bytes, whatever they are; missing reads as absent.
LSTATUS read_stored_setting(const HKEY key, const wchar_t *const name, StoredSetting &stored) {
  stored = {};
  // The size query and the read race another writer; retry if it grew.
  for (int attempt = 0; attempt < 4; ++attempt) {
    DWORD type{};
    DWORD size{};
    LSTATUS status = RegQueryValueExW(key, name, nullptr, &type, nullptr, &size);
    if (is_missing(status)) return ERROR_SUCCESS;
    if (status != ERROR_SUCCESS) return status;
    // Even a zero-byte value needs a non-null buffer: otherwise a concurrent
    // growth would turn this read into another size query, losing its bytes.
    std::vector<std::byte> data(size == 0 ? 1 : size);
    status =
        RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE *>(data.data()), &size);
    if (status == ERROR_MORE_DATA) continue;
    if (is_missing(status)) return ERROR_SUCCESS;
    if (status != ERROR_SUCCESS) return status;
    data.resize(size);
    stored = {.type = type, .data = std::move(data)};
    return ERROR_SUCCESS;
  }
  return ERROR_MORE_DATA;
}

// DWORD values in one open settings key, as commit_settings writes them.
struct DwordEntry {
  const wchar_t *name{};
  DWORD value{};
};

class RegistryDwordStore final {
public:
  RegistryDwordStore(const HKEY key, const std::span<const DwordEntry> entries)
      : key_(key), entries_(entries) {}

  [[nodiscard]] std::uint32_t read(const std::size_t index, StoredSetting &prior) const {
    return static_cast<std::uint32_t>(read_stored_setting(key_, entries_[index].name, prior));
  }
  [[nodiscard]] std::uint32_t write(const std::size_t index) const {
    const DWORD value = entries_[index].value;
    return static_cast<std::uint32_t>(RegSetValueExW(key_, entries_[index].name, 0, REG_DWORD,
                                                     reinterpret_cast<const BYTE *>(&value),
                                                     sizeof(value)));
  }
  [[nodiscard]] std::uint32_t restore(const std::size_t index, const StoredSetting &prior) const {
    const wchar_t *const name = entries_[index].name;
    if (!prior.type) {
      const LSTATUS status = RegDeleteValueW(key_, name);
      return is_missing(status) ? 0U : static_cast<std::uint32_t>(status);
    }
    if (prior.data.size() > std::numeric_limits<DWORD>::max()) return ERROR_FILE_TOO_LARGE;
    return static_cast<std::uint32_t>(RegSetValueExW(
        key_, name, 0, *prior.type, reinterpret_cast<const BYTE *>(prior.data.data()),
        static_cast<DWORD>(prior.data.size())));
  }

private:
  HKEY key_{};
  std::span<const DwordEntry> entries_;
};

} // namespace

SettingReadResult<std::uint32_t> read_layerc_registry_dword(const std::wstring_view value_name,
                                                            const std::wstring_view subkey) {
  const auto bytes = query_value(value_name, subkey, RRF_RT_REG_DWORD, sizeof(std::uint32_t));
  if (!bytes.value) return {.value = std::nullopt, .error = bytes.error};
  if (bytes.value->size() != sizeof(std::uint32_t))
    return {.value = std::nullopt, .error = ERROR_INVALID_DATA};
  std::uint32_t value{};
  std::memcpy(&value, bytes.value->data(), sizeof(value));
  return {.value = value, .error = 0};
}

SettingWriteResult write_layerc_registry_dword(const std::wstring_view value_name,
                                               const std::uint32_t value,
                                               const std::wstring_view subkey) {
  const DWORD stored = value;
  return set_layerc_value(subkey, value_name, REG_DWORD, &stored, sizeof(stored));
}

SettingReadResult<std::vector<std::byte>>
read_layerc_registry_binary(const std::wstring_view value_name, const std::size_t maximum_bytes,
                            const std::wstring_view subkey) {
  return query_value(value_name, subkey, RRF_RT_REG_BINARY, maximum_bytes);
}

SettingWriteResult write_layerc_registry_binary(const std::wstring_view value_name,
                                                const std::span<const std::byte> value,
                                                const std::wstring_view subkey) {
  if (value.size() > std::numeric_limits<DWORD>::max()) return {.error = ERROR_FILE_TOO_LARGE};
  return set_layerc_value(subkey, value_name, REG_BINARY, value.data(),
                          static_cast<DWORD>(value.size()));
}

SettingReadResult<std::wstring> read_layerc_registry_string(const std::wstring_view value_name,
                                                            const std::size_t maximum_characters,
                                                            const std::wstring_view subkey) {
  if (maximum_characters >= std::numeric_limits<DWORD>::max() / sizeof(wchar_t))
    return {.value = std::nullopt, .error = ERROR_FILE_TOO_LARGE};
  auto result =
      query_value(value_name, subkey, RRF_RT_REG_SZ, (maximum_characters + 1U) * sizeof(wchar_t));
  if (!result.value) return {.value = std::nullopt, .error = result.error};
  const auto &bytes = *result.value;
  if (bytes.size() % sizeof(wchar_t) != 0)
    return {.value = std::nullopt, .error = ERROR_INVALID_DATA};
  std::wstring value(bytes.size() / sizeof(wchar_t), L'\0');
  if (!bytes.empty()) std::memcpy(value.data(), bytes.data(), bytes.size());
  while (!value.empty() && value.back() == L'\0') value.pop_back();
  return {.value = std::move(value), .error = 0};
}

SettingWriteResult write_layerc_registry_string(const std::wstring_view value_name,
                                                const std::wstring_view value,
                                                const std::wstring_view subkey) {
  const auto characters = value.size() + 1U;
  if (characters > std::numeric_limits<DWORD>::max() / sizeof(wchar_t))
    return {.error = ERROR_FILE_TOO_LARGE};
  // REG_SZ data includes the terminator, which a string_view may not carry.
  const std::wstring stored(value);
  return set_layerc_value(subkey, value_name, REG_SZ, stored.c_str(),
                          static_cast<DWORD>(characters * sizeof(wchar_t)));
}

SettingReadResult<bool> read_bool_setting(const BoolSetting setting) {
  const auto value =
      read_layerc_registry_dword(bool_setting_values[static_cast<std::size_t>(setting)]);
  if (!value.value) return {.value = std::nullopt, .error = value.error};
  return {.value = *value.value != 0, .error = 0};
}

SettingWriteResult write_bool_setting(const BoolSetting setting, const bool value) {
  const DWORD stored = value ? 1U : 0U;
  return set_layerc_value({}, bool_value_name(setting), REG_DWORD, &stored, sizeof(stored));
}

SettingReadResult<std::uint32_t> read_editor_text_scale() {
  return read_layerc_registry_dword(editor_text_scale_value);
}

SettingWriteResult write_editor_text_scale(const std::uint32_t percent) {
  return write_layerc_registry_dword(editor_text_scale_value, percent);
}

CueAudioSettingsRead read_cue_audio_settings() {
  CueAudioSettingsRead result;
  const auto volume = read_layerc_registry_dword(cue_volume_value);
  if (volume.value && *volume.value <= CueAudioSettings::max_volume_percent)
    result.value.volume_percent = *volume.value;
  else if (volume.value || volume.failed())
    result.fault = "the stored sound volume is not between 0 and 100";
  const auto muted = read_layerc_registry_dword(cues_muted_value);
  if (muted.value)
    result.value.muted = *muted.value != 0;
  else if (muted.failed())
    result.fault = "the stored sound mute setting could not be read";
  return result;
}

bool write_cue_audio_settings(const CueAudioSettings &settings) {
  if (settings.volume_percent > CueAudioSettings::max_volume_percent) return false;
  const auto opened = open_layerc_key({}, KEY_QUERY_VALUE | KEY_SET_VALUE, true);
  if (opened.key == nullptr) return false;
  const UniqueHKey key(opened.key);
  const std::array entries{DwordEntry{cue_volume_value, settings.volume_percent},
                           DwordEntry{cues_muted_value, settings.muted ? 1U : 0U}};
  RegistryDwordStore store(key.get(), entries);
  return static_cast<bool>(commit_settings(store, entries.size()));
}

SettingsCommitResult write_options_settings(const OptionsSettings &settings) {
  if (settings.cue_audio &&
      settings.cue_audio->volume_percent > CueAudioSettings::max_volume_percent)
    return {.state = SettingsCommitState::unchanged, .error = ERROR_INVALID_PARAMETER};
  const auto opened = open_layerc_key({}, KEY_QUERY_VALUE | KEY_SET_VALUE, true);
  if (opened.key == nullptr)
    return {.state = SettingsCommitState::unchanged,
            .error = static_cast<std::uint32_t>(opened.status)};
  const UniqueHKey key(opened.key);
  const auto flag = [](const bool value) -> DWORD { return value ? 1U : 0U; };
  std::vector<DwordEntry> entries{
      DwordEntry{bool_value_name(BoolSetting::capture_exclusion), flag(settings.capture_exclusion)},
      DwordEntry{bool_value_name(BoolSetting::editor_capture_exclusion),
                 flag(settings.editor_capture_exclusion)},
      DwordEntry{bool_value_name(BoolSetting::visual_recognition),
                 flag(settings.visual_recognition)},
      DwordEntry{bool_value_name(BoolSetting::launcher_updates), flag(settings.launcher_updates)},
  };
  if (settings.editor_text_scale)
    entries.push_back({editor_text_scale_value, *settings.editor_text_scale});
  if (settings.cue_audio) {
    entries.push_back({cue_volume_value, settings.cue_audio->volume_percent});
    entries.push_back({cues_muted_value, flag(settings.cue_audio->muted)});
  }
  RegistryDwordStore store(key.get(), entries);
  return commit_settings(store, entries.size());
}

} // namespace layerc::platform
