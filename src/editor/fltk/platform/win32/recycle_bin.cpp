#include "platform/services.hpp"

#include <windows.h>
#include <shellapi.h>

#include <utility>

namespace layerc::editor {
namespace {

RecycleFiles &replacement() {
  static RecycleFiles value;
  return value;
}

} // namespace

bool recycle_bin_supported() noexcept { return true; }

void set_recycle_files_for_testing(RecycleFiles recycle) {
  replacement() = std::move(recycle);
}

bool recycle_files(const std::span<const std::filesystem::path> files) {
  if (replacement()) return replacement()(files);
  // The shell takes absolute native names, each ended by a null, and one more
  // null after the last.
  std::wstring names;
  for (const auto &file : files) {
    std::error_code error;
    auto absolute = std::filesystem::absolute(file, error);
    if (error) return false;
    names += absolute.make_preferred().wstring();
    names.push_back(L'\0');
  }
  if (names.empty()) return false;
  names.push_back(L'\0');
  SHFILEOPSTRUCTW operation{};
  operation.wFunc = FO_DELETE;
  operation.pFrom = names.c_str();
  operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
  return SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted;
}

} // namespace layerc::editor
