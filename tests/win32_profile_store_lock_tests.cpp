// The Windows writer lock is a file inside the store, so every process that
// opens the store meets the same lock. A test run cannot create a second logon
// session; instead these cases show that the lock needs nothing but the store
// directory and ignores the session-local mutex name earlier builds used.

#include "../src/platform/linux/profile_transaction_test.hpp"

#include "layerc/core/utf8.hpp"
#include "layerc/platform/bounded_helper.hpp"
#include "layerc/platform/profile_file_guard.hpp"
#include "layerc/platform/profile_transaction.hpp"
#include "layerc/platform/win32_handle.hpp"
#include "test_support.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include <windows.h>
#include <shellapi.h>

namespace {

namespace platform = layerc::platform;
using layerc::test::expect;
using layerc::test::read_file;
using layerc::test::write_file;
using platform::ProfileFileMutation;
using platform::ProfileWriteError;
using platform::TransactionFileLock;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

std::vector<ProfileFileMutation> writes(const std::filesystem::path &target,
                                        const std::string_view text) {
  return {{.target = target, .contents = layerc::core::owned_bytes(text)}};
}

// Child process: optionally leaves a half-published transaction, then owns the
// store until `release` appears or the process is killed. Bounded, so a failed
// parent leaves no process behind.
int hold_store(const std::filesystem::path &directory,
               const std::filesystem::path &signals, const bool interrupt) {
  const auto roots = platform::profile_transaction_scope(directory);
  if (!roots) return 2;
  if (interrupt) {
    auto mutations = writes(directory / "first.json", "half");
    mutations.push_back(writes(directory / "second.json", "half").front());
    platform::TransactionFault fault;
    fault.cut = platform::TransactionCut::published;
    fault.step = 1;
    if (platform::linux_testing::commit_profile_transaction_with_fault(
            *roots, mutations, fault))
      return 3;
  }
  const TransactionFileLock lock(*roots, 5s);
  if (!lock.locked() || !write_file(signals / "held", "held")) return 4;
  const auto deadline = Clock::now() + 60s;
  while (!std::filesystem::exists(signals / "release") && Clock::now() < deadline)
    Sleep(10);
  return 0;
}

class Holder {
public:
  Holder(const std::filesystem::path &directory,
         const std::filesystem::path &signals, const wchar_t *const mode)
      : signals_(signals) {
    std::wstring executable(32'768, L'\0');
    executable.resize(GetModuleFileNameW(nullptr, executable.data(),
                                         static_cast<DWORD>(executable.size())));
    auto command = platform::quote_command_argument(executable) + L" " + mode +
                   L" " + platform::quote_command_argument(directory.wstring()) +
                   L" " + platform::quote_command_argument(signals.wstring());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                       &process) == FALSE)
      return;
    process_.reset(process.hProcess);
    CloseHandle(process.hThread);
    const auto deadline = Clock::now() + 15s;
    while (!std::filesystem::exists(signals / "held") && Clock::now() < deadline &&
           WaitForSingleObject(process_.get(), 10) == WAIT_TIMEOUT) {
    }
    holding_ = std::filesystem::exists(signals / "held");
  }
  ~Holder() { kill(); }
  Holder(const Holder &) = delete;
  Holder &operator=(const Holder &) = delete;

  [[nodiscard]] bool holding() const { return holding_; }
  void release() const { (void)write_file(signals_ / "release", "release"); }
  void kill() {
    if (!process_.valid()) return;
    TerminateProcess(process_.get(), 1);
    WaitForSingleObject(process_.get(), 10'000);
    process_.reset();
  }

private:
  std::filesystem::path signals_;
  platform::OwnedHandle process_;
  bool holding_{};
};

struct Fixture {
  layerc::test::TempDirectory temp{"LayerC-store-lock"};
  std::filesystem::path store = temp.path() / "store";
  std::filesystem::path other = temp.path() / "other";
  std::filesystem::path signals = temp.path() / "signals";
  bool ready{};

  Fixture() {
    std::error_code error;
    for (const auto &directory : {store, other, signals})
      if (!error) std::filesystem::create_directories(directory, error);
    ready = expect(!error, "the disposable stores exist");
  }
};

void another_process_excludes_writers() {
  const Fixture fixture;
  if (!fixture.ready) return;
  const auto roots = platform::profile_transaction_scope(fixture.store);
  if (!expect(roots.has_value(), "the store resolves")) return;
  const Holder holder(fixture.store, fixture.signals, L"--hold");
  if (!expect(holder.holding(), "another process owns the store")) return;

  const auto started = Clock::now();
  const TransactionFileLock refused(*roots, 300ms);
  const auto waited = Clock::now() - started;
  expect(!refused.locked() && waited >= 250ms && waited < 10s,
         "a second writer waits only as long as it was told to");

  const auto independent = Clock::now();
  expect(platform::commit_profile_transaction(
             fixture.other, writes(fixture.other / "game.json", "other"))
                 .ok() &&
             Clock::now() - independent < 10s,
         "an unrelated store is not affected");

  auto waiting = std::async(std::launch::async, [&] {
    return platform::commit_profile_transaction(
        fixture.store, writes(fixture.store / "game.json", "waited"));
  });
  expect(waiting.wait_for(300ms) == std::future_status::timeout &&
             !std::filesystem::exists(fixture.store / "game.json"),
         "a commit does not start while another process owns the store");
  holder.release();
  expect(waiting.get().ok() && read_file(fixture.store / "game.json") == "waited",
         "it goes through once the owner is done");
}

void a_killed_owner_is_recovered() {
  const Fixture fixture;
  if (!fixture.ready) return;
  const auto first = fixture.store / "first.json";
  const auto second = fixture.store / "second.json";
  if (!expect(write_file(first, "old-first") && write_file(second, "old-second"),
              "the store holds its old generation"))
    return;
  Holder holder(fixture.store, fixture.signals, L"--interrupt");
  if (!expect(holder.holding() && read_file(first) == "half" &&
                  read_file(second) == "old-second",
              "the owner stopped with a half-published transaction"))
    return;
  holder.kill();
  const auto started = Clock::now();
  expect(platform::recover_profile_transactions(fixture.store).ok() &&
             Clock::now() - started < 20s && read_file(first) == "old-first" &&
             read_file(second) == "old-second",
         "the lock ends with its process and the next owner rolls back");
}

// Earlier builds locked this name for every store of one logon session.
void session_local_names_are_not_involved() {
  const Fixture fixture;
  if (!fixture.ready) return;
  std::promise<bool> owned;
  std::promise<void> finish;
  auto finished = finish.get_future();
  std::thread owner([&] {
    const platform::OwnedHandle mutex(
        CreateMutexW(nullptr, FALSE, L"Local\\LayerC.ProfileTransaction.v1"));
    const bool locked =
        mutex.valid() && WaitForSingleObject(mutex.get(), 5'000) == WAIT_OBJECT_0;
    owned.set_value(locked);
    finished.wait();
    if (locked) ReleaseMutex(mutex.get());
  });
  if (expect(owned.get_future().get(), "the old mutex is held")) {
    const auto started = Clock::now();
    expect(platform::commit_profile_transaction(
               fixture.store, writes(fixture.store / "game.json", "free"))
                   .ok() &&
               Clock::now() - started < 10s,
           "a commit does not wait for the session-local mutex");
  }
  finish.set_value();
  owner.join();
}

void the_lock_file_is_reserved_and_checked() {
  const Fixture fixture;
  if (!fixture.ready) return;
  const auto lock_file = fixture.store / "_transactions.lock";
  expect(platform::recover_profile_transactions(fixture.store).ok() &&
             std::filesystem::is_regular_file(lock_file),
         "the lock file stays in the store");
  expect(platform::commit_profile_transaction(
             fixture.store, writes(fixture.store / "_Transactions.LOCK", "taken"))
                 .failure == ProfileWriteError::scope_rejected,
         "no profile file may take its name, in any case");
  {
    const auto roots = platform::profile_transaction_scope(fixture.store);
    const TransactionFileLock held(*roots, 5s);
    expect(held.locked() && DeleteFileW(lock_file.c_str()) == FALSE,
           "a held lock file cannot be deleted");
  }

  std::error_code error;
  std::filesystem::create_directory(fixture.other / "_transactions.lock", error);
  expect(!error && platform::recover_profile_transactions(fixture.other).failure ==
                       ProfileWriteError::lock_busy,
         "a directory in its place is refused");
  std::filesystem::remove(fixture.other / "_transactions.lock", error);
  const auto target = fixture.signals / "target";
  if (!expect(write_file(target, "target"), "a link target exists")) return;
  std::filesystem::create_symlink(target, fixture.other / "_transactions.lock",
                                  error);
  if (error) {
    std::cout << "[skip] this account may not create symbolic links\n";
    return;
  }
  expect(platform::recover_profile_transactions(fixture.other).failure ==
                 ProfileWriteError::lock_busy &&
             read_file(target) == "target",
         "a link in its place is refused, not followed");
}

bool run_icacls(const std::filesystem::path &directory, const std::wstring &change) {
  return _wsystem((L"icacls \"" + directory.wstring() + L"\" " + change + L" >nul")
                      .c_str()) == 0;
}

void a_read_only_store_still_opens() {
  const Fixture fixture;
  if (!fixture.ready) return;
  const auto lock_file = fixture.store / "_transactions.lock";
  expect(platform::recover_profile_transactions(fixture.store).ok() &&
             SetFileAttributesW(lock_file.c_str(), FILE_ATTRIBUTE_READONLY) != FALSE,
         "the lock file is made read-only");
  expect(platform::recover_profile_transactions(fixture.store).ok(),
         "a read-only lock file can still be locked");
  {
    const Holder holder(fixture.store, fixture.signals, L"--hold");
    const auto roots = platform::profile_transaction_scope(fixture.store);
    expect(holder.holding() && !TransactionFileLock(*roots, 100ms).locked(),
           "it still excludes another process");
  }
  SetFileAttributesW(lock_file.c_str(), FILE_ATTRIBUTE_NORMAL);

  if (!expect(run_icacls(fixture.other, L"/deny *S-1-1-0:(WD,AD)"),
              "creating files in the other store is denied"))
    return;
  expect(platform::recover_profile_transactions(fixture.other).ok(),
         "a store that may only be read opens without a lock file");
  expect(platform::commit_profile_transaction(
             fixture.other, writes(fixture.other / "game.json", "no"))
                 .failure == ProfileWriteError::io_failed,
         "a write there fails, and not because the store is busy");
  (void)run_icacls(fixture.other, L"/remove:d *S-1-1-0");
}

} // namespace

int main(const int argc, char *argv[]) {
  if (argc == 4) {
    int count{};
    wchar_t **const arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (arguments == nullptr || count != 4) return 1;
    const std::filesystem::path directory(arguments[2]);
    const std::filesystem::path signals(arguments[3]);
    LocalFree(arguments);
    return hold_store(directory, signals,
                      std::string_view(argv[1]) == "--interrupt");
  }
  return layerc::test::run({
      LAYERC_TEST_CASE(another_process_excludes_writers),
      LAYERC_TEST_CASE(a_killed_owner_is_recovered),
      LAYERC_TEST_CASE(session_local_names_are_not_involved),
      LAYERC_TEST_CASE(the_lock_file_is_reserved_and_checked),
      LAYERC_TEST_CASE(a_read_only_store_still_opens),
  });
}
