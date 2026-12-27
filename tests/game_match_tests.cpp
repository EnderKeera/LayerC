#include "core_test_cases.hpp"
#include "layerc/core/game_match.hpp"
#include "test_support.hpp"

#include <optional>
#include <string>
#include <vector>

namespace layerc::test {
namespace {

using layerc::core::GameMatch;
using layerc::core::GlobalMatchPolicy;
using layerc::core::MatchCandidate;
using layerc::core::resolve_game_match;

struct MatchCase {
  const char *name;
  GameMatch match;
  MatchCandidate candidate;
  bool exact_path;
  bool expected;
};

// Shared single-policy table: both platform adapters call
// resolve_game_match, so these rows define Windows and Linux matching
// alike.
[[nodiscard]] std::vector<MatchCase> match_cases() {
  const MatchCandidate game{.executable_name = "game.exe",
                            .executable_path = "/usr/bin/game.exe",
                            .class_name = "steam_app",
                            .title = "Some Game"};
  const MatchCandidate steam{.executable_name = "Foo.exe",
                             .executable_path =
                                 "D:\\SteamLibrary\\steamapps\\common\\Foo\\Foo.exe"};
  const MatchCandidate native{.executable_name = "foo",
                              .executable_path = "/home/me/.steam/steamapps/common/Foo/foo"};
  const MatchCandidate proton{
      .executable_name = "wine64-preloader",
      .executable_path = "/home/me/.steam/steamapps/common/Proton 9.0/files/bin/wine64-preloader",
      .program_path = "Z:\\home\\me\\.steam\\steamapps\\common\\Foo\\Foo.exe",
      .title = "Foo"};
  const auto within = [](std::string name, std::string fragment) {
    return GameMatch{.executable_path_contains = std::move(fragment),
                     .executable_name = std::move(name)};
  };
  auto both = within("Foo.exe", "common/Foo");
  both.executable_path = "D:\\Other\\Foo.exe";
  return {
      {"a folder fragment folds case where paths do", within("foo.exe", "STEAMAPPS/common/foo"),
       steam, false, true},
      {"a fragment may start at the drive", within("Foo.exe", "D:/SteamLibrary"), steam, false,
       true},
      {"a fragment is made of whole folder names", within("Foo.exe", "common/Fo"), steam, false,
       false},
      {"fragment folders are consecutive", within("Foo.exe", "steamapps/Foo"), steam, false, false},
      {"the file name is not a folder", within("Foo.exe", "Foo/Foo.exe"), steam, false, false},
      {"a fragment without a name never matches", within("", "common/Foo"), steam, false, false},
      {"a malformed fragment fails closed", within("Foo.exe", "common/../Foo"), steam, false,
       false},
      {"fragment and stored path must both hold", both, steam, false, false},
      {"a native fragment matches byte for byte", within("foo", "common/Foo"), native, true, true},
      {"a native fragment keeps case distinct", within("foo", "common/foo"), native, true, false},
      {"a fragment needs a readable path",
       within("foo", "common/Foo"),
       {.executable_name = "foo"},
       true,
       false},
      {"a Proton game matches by its Windows program", within("foo.exe", "common/Foo"), proton,
       true, true},
      {"a Proton game still matches by its loader",
       {.executable_name = "wine64-preloader", .window_title = "Foo"},
       proton,
       true,
       true},
      {"name and folder come from the same identity", within("Foo.exe", "Proton 9.0/files"), proton,
       true, false},
      {"name equality folds case", {.executable_name = "GAME.EXE"}, game, true, true},
      {"name is equality, not substring", {.executable_name = "game"}, game, true, false},
      {"exact path keeps case distinct",
       {.executable_path = "/USR/BIN/GAME.EXE"},
       game,
       true,
       false},
      {"folded path ignores case", {.executable_path = "/USR/BIN/GAME.EXE"}, game, false, true},
      {"different path never matches", {.executable_path = "/usr/bin/other"}, game, false, false},
      {"class is a folded substring", {.window_class = "Steam"}, game, true, true},
      {"title is a folded substring", {.window_title = "some game"}, game, true, true},
      {"every specified field must hold",
       {.executable_name = "game.exe", .window_title = "Other"},
       game,
       true,
       false},
      {"name plus title both holding matches",
       {.executable_name = "game.exe", .window_title = "Game"},
       game,
       true,
       true},
      {"a missing candidate name does not fall back to the title",
       {.executable_name = "game.exe", .window_title = "Some Game"},
       {.class_name = "steam_app", .title = "Some Game"},
       true,
       false},
      {"title-only matching needs no executable path",
       {.window_title = "Game"},
       {.title = "Some Game"},
       true,
       true},
      {"no identity field never matches", {}, game, true, false},
      {"global profiles are bound to no window", {.global = true}, game, true, false},
      {"undecodable matcher fails closed",
       {.executable_name = std::string(1, '\xFF'), .window_title = "Game"},
       game,
       false,
       false},
      {"undecodable candidate field fails closed",
       {.window_title = "Game"},
       {.class_name = std::string(1, '\xFF'), .title = "Some Game"},
       false,
       false},
      {"byte-exact paths still fail closed on invalid UTF-8",
       {.window_title = "Game"},
       {.executable_path = std::string(1, '\xFF'), .title = "Some Game"},
       true,
       false},
      {"non-ASCII fields share the UTF-8 fold",
       {.window_class = "\xC3\x89"},
       {.class_name = "class-\xC3\xA9"},
       true,
       true},
  };
}

} // namespace

void test_game_match_policy_table() {
  for (const auto &row : match_cases()) {
    // A window-binding query, as the Windows adapter asks it.
    expect(resolve_game_match(
               {row.candidate}, row.match,
               {.exact_path = row.exact_path, .global = GlobalMatchPolicy::not_window_bound})
                   .has_value() == row.expected,
           std::string("GameMatch: ") + row.name);
    // A session target, as the Linux adapter asks it, never widens the
    // rule: a lone active or preferred candidate is chosen exactly when it
    // matches.
    if (!row.match.global) {
      MatchCandidate active = row.candidate;
      active.active = true;
      expect(resolve_game_match({active}, row.match, {.exact_path = row.exact_path, .preferred = 0})
                     .has_value() == row.expected,
             std::string("GameMatch session target agrees: ") + row.name);
    }
  }
}

void test_path_fragment_normalization() {
  const auto is = [](std::string_view text, std::optional<std::string> expected) {
    expect(layerc::core::normalize_path_fragment(text) == expected,
           "path fragment normalizes: " + std::string(text));
  };
  is("steamapps\\common\\Foo", "steamapps/common/Foo");
  is("  /steamapps//common/Foo 2/ ", "steamapps/common/Foo 2");
  is("Foo", "Foo");
  for (const auto *invalid : {"", "  ", "/", "\\\\", ".", "a/../b", "a/./b", "a\nb", "\xFF"})
    is(invalid, std::nullopt);
}

void test_game_match_selection() {
  GameMatch match{.executable_name = "game.exe"};
  std::vector<MatchCandidate> windows{
      {.executable_name = "game.exe", .title = "first"},
      {.executable_name = "other.exe", .title = "game.exe", .active = true},
      {.executable_name = "GAME.EXE", .title = "third"},
  };
  expect(resolve_game_match(windows, match, {}) == 0,
         "selection keeps poll order among background matches");
  expect(resolve_game_match(windows, match, {.preferred = 2}) == 2,
         "a previous target wins background ties");
  expect(resolve_game_match(windows, match, {.preferred = 1}) == 0,
         "an unmatched previous target preserves normal order");
  windows[2].active = true;
  expect(resolve_game_match(windows, match, {.preferred = 0}) == 2,
         "the active match wins over a previous background target");
  expect(!resolve_game_match({}, match, {}).has_value(), "no windows selects nothing");

  const GameMatch global{.global = true};
  expect(resolve_game_match(windows, global, {}) == 1,
         "global profiles follow the first active window");
  for (auto &window : windows) window.active = false;
  expect(resolve_game_match(windows, global, {}) == 0,
         "global profiles fall back to the first window");
  expect(!resolve_game_match(windows, global, {.global = GlobalMatchPolicy::not_window_bound})
              .has_value(),
         "a window-binding query binds a global profile to no window");
}

} // namespace layerc::test
