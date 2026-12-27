// Windows side of profile_file_guard.hpp: byte-range lock file, reparse-point
// gates, case-folded keys. Unified topology (config == data == store), so
// the journal directory and the lock file nest below both target roots and
// their names are reserved as a first path component.

#include "layerc/platform/profile_file_guard.hpp"

#include "layerc/platform/text.hpp"
#include "layerc/platform/win32_handle.hpp"

#include <algorithm>
#include <chrono>
#include <string>
#include <system_error>

#include <windows.h>

namespace layerc::platform {
namespace {

// Kept for good once created: deleting it would let two writers lock two
// different files. No `.json` extension, so a profile scan never reads it.
constexpr wchar_t lock_file_name[] = L"_transactions.lock";

// Opens the store's lock file, or nothing when the name is a directory, link or
// other special file. Sharing excludes DELETE, so a holder's file stays put.
OwnedHandle open_lock_file(const std::filesystem::path &path) {
  const auto open = [&](const DWORD access, const DWORD disposition) {
    return OwnedHandle(CreateFileW(
        path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        disposition,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT |
            FILE_FLAG_OVERLAPPED,
        nullptr));
  };
  auto file = open(GENERIC_READ | GENERIC_WRITE, OPEN_ALWAYS);
  // A store that this process may only read: locking needs no write access.
  if (!file.valid() && GetLastError() == ERROR_ACCESS_DENIED)
    file = open(GENERIC_READ, OPEN_EXISTING);
  if (!file.valid()) return file;
  FILE_ATTRIBUTE_TAG_INFO attributes{};
  if (GetFileType(file.get()) != FILE_TYPE_DISK ||
      GetFileInformationByHandleEx(file.get(), FileAttributeTagInfo,
                                   &attributes, sizeof(attributes)) == FALSE ||
      (attributes.FileAttributes &
       (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
    file.reset();
    SetLastError(ERROR_INVALID_NAME);
  }
  return file;
}

// Waits at most `wait` for the first byte. On return no I/O is pending, so the
// event and OVERLAPPED may live on this stack.
bool lock_first_byte(const HANDLE file, const DWORD wait) {
  const OwnedHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
  if (!event.valid()) return false;
  OVERLAPPED request{};
  request.hEvent = event.get();
  if (LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &request) != FALSE)
    return true;
  if (GetLastError() != ERROR_IO_PENDING) return false;
  if (WaitForSingleObject(event.get(), wait) != WAIT_OBJECT_0)
    (void)CancelIoEx(file, &request);
  // A lock granted while it was being cancelled counts: this handle owns it.
  DWORD transferred{};
  return GetOverlappedResult(file, &request, &transferred, TRUE) != FALSE;
}

} // namespace

std::filesystem::path transaction_directory_name() {
  return std::filesystem::path{L"_transactions"};
}

std::optional<std::string>
transaction_relative_key(const std::filesystem::path &relative) {
  const auto encoded = path_to_utf8(relative);
  if (!encoded.has_value()) return std::nullopt;
  return core::try_casefold_utf8(*encoded);
}

bool transaction_reserved_first_component(std::string_view name_utf8) {
  const auto folded = core::try_casefold_utf8(name_utf8);
  return folded.has_value() &&
         (*folded == "_transactions" || *folded == "_transactions.lock");
}

// Every reparse point (symbolic link, junction, mount point) can redirect a
// store path outside its root; std::filesystem reports junctions as
// file_type::junction rather than a symlink, so test the attribute directly.
bool file_guard_is_symlink(const std::filesystem::path &path) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

bool file_guard_owned_directory(const std::filesystem::path &path) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

bool file_guard_ensure_directory(const std::filesystem::path &path) {
  if (path.empty() || !path.is_absolute()) return false;
  std::error_code error;
  if (!std::filesystem::exists(path, error)) {
    if (error || !std::filesystem::create_directory(path, error) || error)
      return false;
  }
  return file_guard_owned_directory(path);
}

bool file_guard_absent_or_regular(const std::filesystem::path &path) {
  std::error_code error;
  const auto status = std::filesystem::symlink_status(path, error);
  if (error) return error == std::errc::no_such_file_or_directory;
  return status.type() == std::filesystem::file_type::not_found ||
         std::filesystem::is_regular_file(status);
}

std::optional<bool>
file_guard_regular_file_exists(const std::filesystem::path &path) {
  std::error_code error;
  const auto status = std::filesystem::symlink_status(path, error);
  if (error)
    return error == std::errc::no_such_file_or_directory
               ? std::optional(false)
               : std::nullopt;
  if (status.type() == std::filesystem::file_type::not_found) return false;
  if (!std::filesystem::is_regular_file(status)) return std::nullopt;
  return true;
}

bool ensure_guard_transaction_roots(const ProfileStoreRoots &roots) {
  if (roots.config_profiles.empty() || roots.data_profiles.empty() ||
      roots.store.empty() || !roots.config_profiles.is_absolute() ||
      !roots.data_profiles.is_absolute() || !roots.store.is_absolute())
    return false;
  std::error_code error;
  std::filesystem::create_directories(roots.config_profiles, error);
  if (error || !file_guard_owned_directory(roots.config_profiles))
    return false;
  std::filesystem::create_directories(roots.data_profiles, error);
  if (error || !file_guard_owned_directory(roots.data_profiles)) return false;
  std::filesystem::create_directories(roots.store, error);
  return !error && file_guard_owned_directory(roots.store);
}

std::optional<ProfileStoreRoots>
profile_transaction_scope(const std::filesystem::path &profile_directory) {
  if (profile_directory.empty()) return std::nullopt;
  std::error_code error;
  const auto directory =
      std::filesystem::absolute(profile_directory, error).lexically_normal();
  if (error || !directory.is_absolute()) return std::nullopt;
  return ProfileStoreRoots{.config_profiles = directory,
                           .data_profiles = directory,
                           .store = directory};
}

struct TransactionFileLock::Impl {
  OwnedHandle file;
  bool locked{};
};

TransactionFileLock::TransactionFileLock(const ProfileStoreRoots &roots,
                                         const std::chrono::milliseconds wait)
    : impl_(std::make_unique<Impl>()) {
  using std::chrono::milliseconds;
  using Clock = std::chrono::steady_clock;
  const auto deadline = Clock::now() + wait;
  const auto remaining = [&] {
    const auto left = std::chrono::ceil<milliseconds>(deadline - Clock::now());
    return static_cast<DWORD>(std::max<milliseconds::rep>(0, left.count()));
  };
  const auto path = roots.store / lock_file_name;
  impl_->file = open_lock_file(path);
  // A scanner can hold a new file without sharing for a moment.
  while (!impl_->file.valid() && GetLastError() == ERROR_SHARING_VIOLATION &&
         remaining() != 0) {
    Sleep(std::min<DWORD>(20, remaining()));
    impl_->file = open_lock_file(path);
  }
  if (!impl_->file.valid()) {
    // This process may not create files here, and no writer has yet: there is
    // nothing to wait for or to recover. Reading works; a commit fails later.
    std::error_code error;
    impl_->locked =
        GetLastError() == ERROR_FILE_NOT_FOUND &&
        !std::filesystem::exists(roots.store / transaction_directory_name(),
                                 error) &&
        !error;
    return;
  }
  // Timed wait: a layerE save racing a brief layerD commit (automation
  // state write, import) waits the holder out instead of failing the save.
  // Split stores keep LOCK_NB — flock has no timed wait — so a contended
  // Linux store still fails fast with a visible lock error.
  // Windows drops the lock when the holding process dies; the next owner then
  // recovers whatever transaction was left behind.
  impl_->locked = lock_first_byte(impl_->file.get(), remaining());
}

TransactionFileLock::~TransactionFileLock() {
  if (impl_ == nullptr || !impl_->locked || !impl_->file.valid()) return;
  // Closing the handle would release the range too, but not at once.
  OVERLAPPED range{};
  (void)UnlockFileEx(impl_->file.get(), 0, 1, 0, &range);
}

bool TransactionFileLock::locked() const noexcept {
  return impl_ != nullptr && impl_->locked;
}

} // namespace layerc::platform
