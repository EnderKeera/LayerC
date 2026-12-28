#include "layerc/platform/key_names.hpp"

#include "layerc/core/utf8.hpp"

#include <windows.h>

#include <iterator>

namespace layerc::platform {

std::string keyboard_key_name(const std::uint16_t scan_code) {
  const LONG key_data = static_cast<LONG>((scan_code & 0x00FFU) << 16U) |
                        ((scan_code & 0xE000U) != 0 ? (1L << 24) : 0L);
  wchar_t name[128]{};
  const int length = GetKeyNameTextW(key_data, name, static_cast<int>(std::size(name)));
  if (length <= 0) return {};
  return core::try_wide_to_utf8(std::wstring(name, static_cast<std::size_t>(length)))
      .value_or(std::string{});
}

} // namespace layerc::platform
