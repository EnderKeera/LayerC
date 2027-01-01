// POSIX side of layerc/durable/durable_file.hpp.
#include "layerc/durable/durable_file.hpp"

#include <cerrno>
#include <cstdint>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace layerc::platform {
namespace {

// Publication only ever replaces a regular file. rename(2) would silently
// replace a symlink itself (and fails on a directory anyway); refuse both so
// behaviour matches read_durable_file's O_NOFOLLOW and the Windows
// reparse-point refusal. An absent destination is fine.
bool publishable_destination(const std::filesystem::path &destination) {
  struct stat status{};
  if (::lstat(destination.c_str(), &status) != 0) return errno == ENOENT || errno == ENOTDIR;
  return !S_ISDIR(status.st_mode) && !S_ISLNK(status.st_mode);
}

} // namespace

std::uint64_t current_process_id() noexcept { return static_cast<std::uint64_t>(::getpid()); }

FileReadResult read_durable_file(const std::filesystem::path &path,
                                 const std::size_t maximum_bytes) {
  const int descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (descriptor < 0) {
    return {.status = errno == ENOENT || errno == ENOTDIR ? FileReadStatus::missing
                                                          : FileReadStatus::io_error,
            .bytes = {}};
  }
  struct stat status{};
  if (::fstat(descriptor, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0) {
    ::close(descriptor);
    return {.status = FileReadStatus::io_error, .bytes = {}};
  }
  if (static_cast<std::uintmax_t>(status.st_size) > maximum_bytes) {
    ::close(descriptor);
    return {.status = FileReadStatus::too_large, .bytes = {}};
  }

  std::vector<std::byte> bytes(static_cast<std::size_t>(status.st_size));
  std::size_t offset{};
  while (offset < bytes.size()) {
    const auto count = ::read(descriptor, bytes.data() + offset, bytes.size() - offset);
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) {
      ::close(descriptor);
      return {.status = FileReadStatus::io_error, .bytes = {}};
    }
    offset += static_cast<std::size_t>(count);
  }
  ::close(descriptor);
  return {.status = FileReadStatus::ok, .bytes = std::move(bytes)};
}

bool create_durable_file(const std::filesystem::path &path,
                         const std::span<const std::byte> contents) {
  const int descriptor =
      ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR);
  if (descriptor < 0) return false;

  std::size_t offset{};
  bool success = true;
  while (offset < contents.size()) {
    const auto written = ::write(descriptor, contents.data() + offset, contents.size() - offset);
    if (written < 0 && errno == EINTR) continue;
    if (written <= 0) {
      success = false;
      break;
    }
    offset += static_cast<std::size_t>(written);
  }
  success = success && ::fchmod(descriptor, S_IRUSR | S_IWUSR) == 0 && ::fsync(descriptor) == 0;
  ::close(descriptor);
  if (!success) (void)::unlink(path.c_str());
  return success;
}

bool flush_durable_file(const std::filesystem::path &path) {
  const int descriptor = ::open(path.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
  if (descriptor < 0) return false;
  struct stat status{};
  const bool success =
      ::fstat(descriptor, &status) == 0 && S_ISREG(status.st_mode) && ::fsync(descriptor) == 0;
  ::close(descriptor);
  return success;
}

DurablePublishOutcome publish_durable_directory_checked(const std::filesystem::path &stage,
                                                        const std::filesystem::path &destination) {
  struct stat status{};
  if (::lstat(stage.c_str(), &status) != 0 || !S_ISDIR(status.st_mode) ||
      ::lstat(destination.c_str(), &status) == 0 || errno != ENOENT ||
      ::rename(stage.c_str(), destination.c_str()) != 0)
    return DurablePublishOutcome::failed;
  // Both entries changed when moving between app/ and staging/. Attempt both
  // barriers even when one fails, and retain the already-visible directory.
  const bool destination_flushed = fsync_parent_checked(destination);
  const bool source_flushed = fsync_parent_checked(stage);
  return destination_flushed && source_flushed ? DurablePublishOutcome::published_durable
                                               : DurablePublishOutcome::published_unconfirmed;
}

DurablePublishOutcome publish_durable_file_checked(const std::filesystem::path &stage,
                                                   const std::filesystem::path &destination) {
  if (!publishable_destination(destination) || ::rename(stage.c_str(), destination.c_str()) != 0)
    return DurablePublishOutcome::failed;
  // Publication has committed once rename succeeds. A directory fsync failure
  // may weaken crash durability, but reporting failure would invite rollback of
  // already-visible bytes — hence the three-way outcome: the owner must
  // preserve evidence and surface a fault instead of rolling back.
  return fsync_parent_checked(destination) ? DurablePublishOutcome::published_durable
                                           : DurablePublishOutcome::published_unconfirmed;
}

bool fsync_directory_checked(const std::filesystem::path &directory) noexcept {
  if (directory.empty()) return false;
  const int descriptor = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
  if (descriptor < 0) return false;
  const bool ok = ::fsync(descriptor) == 0;
  ::close(descriptor);
  return ok;
}

bool flush_directory_hierarchy(const std::filesystem::path &directory) {
  if (directory.empty()) return true;
  if (!fsync_directory_checked(directory)) return false;
  // The entries live in the real parents, also below a linked ~/.config.
  std::error_code error;
  auto current = std::filesystem::canonical(directory, error);
  if (error) return false;
  for (auto parent = current.parent_path(); parent != current; parent = current.parent_path()) {
    struct stat status{};
    // LayerC creates directories only inside this user's own. What is above them
    // may not be readable (/home) or not support fsync (a read-only system image).
    if (::stat(parent.c_str(), &status) != 0) return false;
    if (status.st_uid != ::geteuid()) break;
    if (!fsync_directory_checked(parent)) return false;
    current = parent;
  }
  return true;
}

bool remove_durable_file(const std::filesystem::path &path) {
  if (::unlink(path.c_str()) != 0 && errno != ENOENT) return false;
  // The removal is only durable once the parent entry is flushed. A false
  // result here means the file may already be gone; callers that need the
  // barrier (profile transaction deletes) treat it as a failed delete.
  return fsync_parent_checked(path);
}

// The lock dies with the descriptor, so a crashed writer never strands it.
ExclusiveFileLock::ExclusiveFileLock(const std::filesystem::path &path) {
  const int descriptor =
      ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR);
  if (descriptor < 0) return;
  struct stat status{};
  if (::fstat(descriptor, &status) != 0 || !S_ISREG(status.st_mode) ||
      status.st_uid != ::geteuid() || ::fchmod(descriptor, S_IRUSR | S_IWUSR) != 0 ||
      ::flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
    ::close(descriptor);
    return;
  }
  native_ = descriptor;
}

ExclusiveFileLock::~ExclusiveFileLock() {
  if (!locked()) return;
  const auto descriptor = static_cast<int>(native_);
  (void)::flock(descriptor, LOCK_UN);
  ::close(descriptor);
}

} // namespace layerc::platform
