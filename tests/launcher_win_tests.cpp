#include "install.hpp"
#include "release_client.hpp"

#include "launcher_signature_vectors.hpp"
#include "test_support.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace layerc;
using layerc::test::expect;
namespace fs = std::filesystem;
namespace vectors = layerc::test::signature_vectors;

namespace {

void bcrypt_verifies_openssl_signatures() {
  const auto key = launcher::parse_p256_public_key_hex(vectors::public_key_hex);
  expect(key.has_value(), "the test key parses");
  if (!key) return;
  launcher::win32::BcryptSignatureVerifier verifier(*key);
  const auto signature = vectors::from_hex(vectors::der_signature_hex);
  expect(verifier.verify(vectors::message, signature),
         "an openssl signature over the manifest verifies with CNG");

  std::string changed(vectors::message);
  changed.replace(changed.find("\"sequence\":1"), 12, "\"sequence\":2");
  expect(!verifier.verify(changed, signature), "a changed manifest fails verification");

  auto flipped = signature;
  flipped[10] = static_cast<char>(flipped[10] ^ 0x01);
  expect(!verifier.verify(vectors::message, flipped), "a changed signature fails");
  expect(!verifier.verify(vectors::message, "not der"), "garbage is rejected");

  auto other_key = *key;
  other_key[5] = static_cast<std::uint8_t>(other_key[5] ^ 0x01);
  launcher::win32::BcryptSignatureVerifier wrong(other_key);
  expect(!wrong.verify(vectors::message, signature), "another key rejects the signature");
}

// Every registry write goes to a per-process key under HKCU\Software that is
// deleted afterwards; the real Uninstall and Run keys are never touched.
struct TestKeys {
  std::wstring base = L"Software\\LayerC.LauncherTests\\" + std::to_wstring(GetCurrentProcessId());
  launcher::win32::RegistryKeys keys{base + L"\\Uninstall\\LayerC", base + L"\\Run", L"LayerC",
                                     base + L"\\Settings"};
  ~TestKeys() { RegDeleteTreeW(HKEY_CURRENT_USER, base.c_str()); }
};

void registration_round_trips() {
  const TestKeys test_keys;
  const auto &keys = test_keys.keys;
  test::TempDirectory directory("layerc-launcher-win");
  launcher::win32::InstallPaths paths{directory.path() / L"Programs" / L"LayerC",
                                      directory.path() / L"Programs" / L"LayerC" / L"layerc.exe",
                                      directory.path() / L"StartMenu" / L"LayerC.lnk",
                                      directory.path() / L"Data"};

  expect(launcher::win32::write_uninstall_entry(keys, paths, L"12-abcdef012345", 4096 * 3),
         "the uninstall entry is written");
  expect(launcher::win32::read_string(keys.uninstall, L"DisplayVersion") ==
                 std::wstring(L"12-abcdef012345") &&
             launcher::win32::read_string(keys.uninstall, L"UninstallString") ==
                 L"\"" + paths.launcher.wstring() + L"\" --uninstall",
         "the uninstall entry names the build and the launcher's uninstall command");
  DWORD size_kb = 0;
  DWORD bytes = sizeof(size_kb);
  expect(RegGetValueW(HKEY_CURRENT_USER, keys.uninstall.c_str(), L"EstimatedSize",
                      RRF_RT_REG_DWORD, nullptr, &size_kb, &bytes) == ERROR_SUCCESS &&
             size_kb == 12,
         "EstimatedSize is recorded in KiB");
  expect(launcher::win32::remove_uninstall_entry(keys) &&
             !launcher::win32::read_string(keys.uninstall, L"DisplayName") &&
             launcher::win32::remove_uninstall_entry(keys),
         "removing the uninstall entry is idempotent");

  expect(!launcher::win32::autostart_enabled(keys), "autostart is off by default");
  expect(launcher::win32::set_autostart(keys, true, paths.launcher) &&
             launcher::win32::autostart_enabled(keys),
         "autostart can be turned on");
  expect(launcher::win32::set_autostart(keys, false, paths.launcher) &&
             !launcher::win32::autostart_enabled(keys) &&
             launcher::win32::set_autostart(keys, false, paths.launcher),
         "autostart can be turned off repeatedly");
}

void updates_require_explicit_opt_in() {
  const TestKeys test_keys;
  const auto &keys = test_keys.keys;
  expect(!launcher::win32::updates_enabled(keys),
         "updates are off when the settings key is missing");

  HKEY settings = nullptr;
  const auto status = RegCreateKeyExW(HKEY_CURRENT_USER, keys.settings.c_str(), 0, nullptr, 0,
                                      KEY_SET_VALUE, nullptr, &settings, nullptr);
  expect(status == ERROR_SUCCESS, "the disposable settings key is created");
  if (status != ERROR_SUCCESS) return;
  expect(!launcher::win32::updates_enabled(keys), "updates are off when the preference is unset");

  const DWORD on = 1;
  expect(RegSetValueExW(settings, L"Updates", 0, REG_DWORD,
                        reinterpret_cast<const BYTE *>(&on), sizeof(on)) == ERROR_SUCCESS &&
             launcher::win32::updates_enabled(keys),
         "Updates=1 opts in to update checks");
  const DWORD off = 0;
  expect(RegSetValueExW(settings, L"Updates", 0, REG_DWORD,
                        reinterpret_cast<const BYTE *>(&off), sizeof(off)) == ERROR_SUCCESS &&
             !launcher::win32::updates_enabled(keys),
         "Updates=0 turns update checks off");
  expect(RegDeleteValueW(settings, L"Updates") == ERROR_SUCCESS &&
             !launcher::win32::updates_enabled(keys),
         "deleting the preference restores the offline default");

  const wchar_t invalid[] = L"1";
  expect(RegSetValueExW(settings, L"Updates", 0, REG_SZ,
                        reinterpret_cast<const BYTE *>(invalid), sizeof(invalid)) == ERROR_SUCCESS &&
             !launcher::win32::updates_enabled(keys),
         "a malformed preference does not enable network updates");
  RegCloseKey(settings);
}

void shortcut_points_at_the_launcher() {
  test::TempDirectory directory("layerc-launcher-lnk");
  const auto target = directory.path() / L"layerc.exe";
  test::write_file(target, "stub");
  const auto shortcut = directory.path() / L"Menu" / L"LayerC.lnk";
  expect(launcher::win32::create_shortcut(shortcut, target, L"LayerC") &&
             fs::is_regular_file(shortcut),
         "the Start menu shortcut is created");
  expect(launcher::win32::directory_size(directory.path()) >= 4,
         "directory_size counts file bytes");
}

using launcher::win32::LauncherCopy;

// A shipped build and an install root in a temporary folder.
struct CopyFixture {
  test::TempDirectory directory{"layerc-launcher-copy"};
  fs::path shipped = directory.path() / L"build";
  fs::path root = directory.path() / L"install";
  fs::path source = shipped / L"layerc.exe";
  fs::path installed = root / L"layerc.exe";

  static std::vector<fs::path> names() {
    std::vector<fs::path> result(launcher::win32::launcher_runtime_files.begin(),
                                 launcher::win32::launcher_runtime_files.end());
    result.emplace_back(L"layerc.exe");
    return result;
  }
  static void fill(const fs::path &folder, const std::string &version) {
    for (const auto &name : names())
      test::write_file(folder / name, name.string() + " " + version);
  }
  static bool holds(const fs::path &folder, const std::string &version) {
    const auto files = names();
    return std::all_of(files.begin(), files.end(), [&](const fs::path &name) {
      return test::read_file(folder / name) == name.string() + " " + version;
    });
  }
  std::ptrdiff_t root_entries() const {
    return std::distance(fs::directory_iterator(root), fs::directory_iterator{});
  }
};

struct HandleCloser {
  void operator()(void *handle) const { CloseHandle(handle); }
};
using OwnedHandle = std::unique_ptr<void, HandleCloser>;

OwnedHandle open_for_reading(const fs::path &path, const DWORD share) {
  const HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
  return OwnedHandle(handle == INVALID_HANDLE_VALUE ? nullptr : handle);
}

void launcher_copies_carry_their_runtime() {
  CopyFixture fixture;
  fixture.fill(fixture.shipped, "v1");
  test::write_file(fixture.shipped / L"layerd.exe", "daemon");
  expect(launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
                 LauncherCopy::copied &&
             fixture.holds(fixture.root, "v1") && fixture.root_entries() == 4,
         "an install copies the launcher and its runtime files, nothing else");
  expect(launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
             LauncherCopy::unchanged,
         "an up-to-date launcher is not copied again");

  // What an earlier version installed: the launcher without its runtime.
  fs::remove(fixture.root / L"vcruntime140_1.dll");
  expect(launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
                 LauncherCopy::copied &&
             fixture.holds(fixture.root, "v1"),
         "a missing runtime file is added beside an unchanged launcher");

  fixture.fill(fixture.shipped, "v2");
  SetFileAttributesW((fixture.shipped / L"msvcp140.dll").c_str(), FILE_ATTRIBUTE_READONLY);
  expect(launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
                 LauncherCopy::copied &&
             fixture.holds(fixture.root, "v2") && fixture.root_entries() == 4,
         "an update replaces the launcher together with its runtime");
  SetFileAttributesW((fixture.shipped / L"msvcp140.dll").c_str(), FILE_ATTRIBUTE_NORMAL);
}

void builds_without_the_runtime_keep_the_installed_one() {
  CopyFixture fixture;
  test::write_file(fixture.source, "layerc.exe dev");
  expect(launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
                 LauncherCopy::copied &&
             fixture.root_entries() == 1,
         "a developer build without runtime files installs its launcher");

  fixture.fill(fixture.root, "v1");
  expect(launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
                 LauncherCopy::copied &&
             test::read_file(fixture.installed) == "layerc.exe dev" &&
             test::read_file(fixture.root / L"msvcp140.dll") == "msvcp140.dll v1" &&
             fixture.root_entries() == 4,
         "a build without runtime files does not remove the installed ones");
}

void running_launcher_files_are_replaced() {
  CopyFixture fixture;
  fixture.fill(fixture.shipped, "v2");
  std::array<wchar_t, MAX_PATH + 1> system{};
  if (!expect(GetSystemDirectoryW(system.data(), MAX_PATH) != 0, "the system folder is known"))
    return;
  // Mapped as images, these files refuse writes like those of a running program.
  fs::create_directories(fixture.root);
  std::vector<HMODULE> images;
  for (const auto &name : fixture.names()) {
    fs::copy_file(fs::path(system.data()) / L"version.dll", fixture.root / name);
    images.push_back(LoadLibraryExW((fixture.root / name).c_str(), nullptr,
                                    LOAD_LIBRARY_AS_IMAGE_RESOURCE));
    std::error_code error;
    fs::copy_file(fixture.shipped / name, fixture.root / name,
                  fs::copy_options::overwrite_existing, error);
    expect(images.back() != nullptr && error, "a mapped image cannot be overwritten");
  }
  expect(launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
                 LauncherCopy::copied &&
             fixture.holds(fixture.root, "v2"),
         "files of the running launcher are replaced");
  for (const auto image : images)
    if (image != nullptr) FreeLibrary(image);
  launcher::win32::remove_launcher_leftovers(fixture.installed);
  expect(fixture.root_entries() == 4, "the next launch deletes the replaced files");
}

void failed_copies_keep_the_earlier_files() {
  for (const auto &name : CopyFixture::names()) {
    CopyFixture fixture;
    fixture.fill(fixture.root, "v1");
    fixture.fill(fixture.shipped, "v2");
    {
      // No FILE_SHARE_DELETE: the file can be read but not renamed.
      const auto held = open_for_reading(fixture.root / name, FILE_SHARE_READ);
      const auto result = launcher::win32::copy_launcher(fixture.source, fixture.installed);
      expect(held && result.outcome == LauncherCopy::failed && !result.message.empty() &&
                 fixture.holds(fixture.root, "v1") && fixture.root_entries() == 4,
             "a held " + name.string() + " keeps the whole earlier launcher");
    }
    {
      const auto held = open_for_reading(fixture.source.parent_path() / name, 0);
      const auto fresh = fixture.directory.path() / L"fresh";
      expect(held &&
                 launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
                     LauncherCopy::failed &&
                 fixture.holds(fixture.root, "v1") && fixture.root_entries() == 4 &&
                 launcher::win32::copy_launcher(fixture.source, fresh / L"layerc.exe").outcome ==
                     LauncherCopy::failed &&
                 fs::is_empty(fresh),
             "an unreadable " + name.string() + " changes nothing and installs nothing");
    }
    expect(launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
                   LauncherCopy::copied &&
               fixture.holds(fixture.root, "v2"),
           "a retry completes the update");
  }
}

void interrupted_copies_never_leave_a_launcher_without_its_runtime() {
  int renames = 0;
  for (int stop = 0;; ++stop) {
    CopyFixture fixture;
    fixture.fill(fixture.root, "v1");
    fixture.fill(fixture.shipped, "v2");
    renames = 0;
    const auto result = launcher::win32::copy_launcher(
        fixture.source, fixture.installed, [&] { return renames++ != stop; });
    if (result.outcome == LauncherCopy::copied) break;
    expect(!fs::exists(fixture.installed) || fixture.holds(fixture.root, "v1"),
           "an interrupted launcher is absent or complete, at rename " + std::to_string(stop));

    launcher::win32::remove_launcher_leftovers(fixture.installed);
    expect(fs::exists(fixture.installed) || fs::exists(fixture.root / L"layerc.exe.old"),
           "cleaning up keeps the only copy of an interrupted launcher");
    expect(launcher::win32::copy_launcher(fixture.source, fixture.installed).outcome ==
                   LauncherCopy::copied &&
               fixture.holds(fixture.root, "v2") && fixture.root_entries() == 4,
           "installing again completes an interrupted copy and leaves no scratch files");
    if (stop > 16) break;
  }
  expect(renames == 8, "all four files are moved away and put in place");
}

void cleaning_up_removes_only_launcher_leftovers() {
  CopyFixture fixture;
  fixture.fill(fixture.root, "v1");
  for (const auto *name : {L"layerc.exe.old", L"msvcp140.dll.new", L"vcruntime140.dll.old",
                           L"other.dll.old", L"activation.json"})
    test::write_file(fixture.root / name, "x");
  launcher::win32::remove_launcher_leftovers(fixture.installed);
  expect(fixture.holds(fixture.root, "v1") && fixture.root_entries() == 6 &&
             fs::exists(fixture.root / L"other.dll.old") &&
             fs::exists(fixture.root / L"activation.json"),
         "only the launcher's own scratch files are deleted");
}

} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(bcrypt_verifies_openssl_signatures),
                 LAYERC_TEST_CASE(registration_round_trips),
                 LAYERC_TEST_CASE(updates_require_explicit_opt_in),
                 LAYERC_TEST_CASE(shortcut_points_at_the_launcher),
                 LAYERC_TEST_CASE(launcher_copies_carry_their_runtime),
                 LAYERC_TEST_CASE(builds_without_the_runtime_keep_the_installed_one),
                 LAYERC_TEST_CASE(running_launcher_files_are_replaced),
                 LAYERC_TEST_CASE(failed_copies_keep_the_earlier_files),
                 LAYERC_TEST_CASE(interrupted_copies_never_leave_a_launcher_without_its_runtime),
                 LAYERC_TEST_CASE(cleaning_up_removes_only_launcher_leftovers))
