// Canonical GameMatch resolution policy shared by the Windows and Linux
// window adapters. See game_match.hpp for the comparison rules. The match
// side is folded once per call and each candidate once; ranking only
// orders candidates the conjunctive rule accepts.

#include "layerc/core/game_match.hpp"

#include "layerc/core/utf8.hpp"

#include <algorithm>
#include <utility>

namespace layerc::core {
namespace {

// One pre-folded side of a comparison. `specified` marks a matcher field
// the profile actually sets; `text` holds the folded (or byte-exact path)
// form. An undecodable specified field poisons the whole side via `usable`.
struct FoldedSide {
  bool usable{true};
  std::optional<std::string> name;
  std::optional<std::string> path;
  // A matcher's folder fragment, or the folders above a candidate's
  // executable, enclosed in `/` so that whole names compare.
  std::optional<std::string> folders;
  std::optional<std::string> clazz;
  std::optional<std::string> title;
};

[[nodiscard]] std::optional<std::string> fold_field(std::string_view text) {
  return try_casefold_utf8(text);
}

void fold_into(std::optional<std::string> &slot, std::string_view text, bool &usable) {
  if (text.empty()) return;
  auto folded = fold_field(text);
  if (!folded.has_value()) {
    usable = false;
    return;
  }
  slot = std::move(*folded);
}

[[nodiscard]] FoldedSide fold_side(std::string_view name, std::string_view path,
                                   std::string_view clazz, std::string_view title,
                                   bool exact_path) {
  FoldedSide folded;
  fold_into(folded.name, name, folded.usable);
  if (!path.empty()) {
    if (exact_path) {
      folded.usable = folded.usable && is_valid_utf8(path);
      folded.path = std::string(path);
    } else {
      fold_into(folded.path, path, folded.usable);
    }
  }
  fold_into(folded.clazz, clazz, folded.usable);
  fold_into(folded.title, title, folded.usable);
  return folded;
}

[[nodiscard]] FoldedSide fold_match(const GameMatch &match, bool exact_path) {
  auto folded = fold_side(match.executable_name, match.executable_path, match.window_class,
                          match.window_title, exact_path);
  if (match.executable_path_contains.empty()) return folded;
  const auto fragment = normalize_path_fragment(match.executable_path_contains);
  const auto text = !fragment ? std::nullopt : exact_path ? fragment : fold_field(*fragment);
  if (!text || !folded.name)
    folded.usable = false;
  else
    folded.folders = "/" + *text + "/";
  return folded;
}

// `path` is already folded or byte-exact. A backslash is an ordinary file name
// character in a native path on a case-sensitive filesystem.
[[nodiscard]] std::optional<std::string> folders_above(const std::optional<std::string> &path,
                                                       const bool backslash_separates) {
  if (!path) return std::nullopt;
  std::string text = "/" + *path;
  if (backslash_separates) std::ranges::replace(text, '\\', '/');
  text.resize(text.rfind('/') + 1);
  return text;
}

[[nodiscard]] FoldedSide fold_candidate(const MatchCandidate &candidate, bool exact_path) {
  auto folded = fold_side(candidate.executable_name, candidate.executable_path,
                          candidate.class_name, candidate.title, exact_path);
  folded.folders = folders_above(folded.path, !exact_path);
  return folded;
}

[[nodiscard]] FoldedSide fold_program(const MatchCandidate &candidate, bool exact_path) {
  auto folded = fold_side(program_file_name(candidate.program_path), candidate.program_path,
                          candidate.class_name, candidate.title, exact_path);
  folded.folders = folders_above(folded.path, true);
  return folded;
}

[[nodiscard]] bool field_equals(const std::optional<std::string> &candidate,
                                const std::optional<std::string> &expected) {
  if (!expected.has_value()) return true;
  return candidate.has_value() && *candidate == *expected;
}

[[nodiscard]] bool field_contains(const std::optional<std::string> &candidate,
                                  const std::optional<std::string> &needle) {
  if (!needle.has_value()) return true;
  if (needle->empty() || !candidate.has_value()) return false;
  return candidate->find(*needle) != std::string::npos;
}

[[nodiscard]] bool has_identity(const FoldedSide &match) noexcept {
  return match.name.has_value() || match.path.has_value() || match.clazz.has_value() ||
         match.title.has_value();
}

[[nodiscard]] bool folded_matches(const FoldedSide &candidate, const FoldedSide &match) {
  // An empty matcher field is vacuous; a specified one must hold. No
  // executable-path presence guard: a pure title/class match must not
  // depend on the candidate carrying a path.
  return candidate.usable && field_equals(candidate.name, match.name) &&
         field_equals(candidate.path, match.path) &&
         field_contains(candidate.folders, match.folders) &&
         field_contains(candidate.clazz, match.clazz) &&
         field_contains(candidate.title, match.title);
}

[[nodiscard]] bool candidate_matches(const MatchCandidate &candidate, const FoldedSide &match,
                                     const bool exact_path) {
  return folded_matches(fold_candidate(candidate, exact_path), match) ||
         (!candidate.program_path.empty() &&
          folded_matches(fold_program(candidate, exact_path), match));
}

} // namespace

std::string_view program_file_name(const std::string_view path) noexcept {
  const auto separator = path.find_last_of("/\\");
  return separator == std::string_view::npos ? path : path.substr(separator + 1);
}

std::optional<std::string> normalize_path_fragment(std::string_view text) {
  if (!is_valid_utf8(text) || std::ranges::any_of(text, [](const char byte) {
        const auto value = static_cast<unsigned char>(byte);
        return value < 0x20U || value == 0x7FU;
      }))
    return std::nullopt;
  const auto first = text.find_first_not_of(' ');
  if (first == std::string_view::npos) return std::nullopt;
  text = text.substr(first, text.find_last_not_of(' ') - first + 1);
  std::string result;
  while (!text.empty()) {
    const auto end = std::min(text.find_first_of("/\\"), text.size());
    const auto folder = text.substr(0, end);
    text.remove_prefix(std::min(end + 1, text.size()));
    if (folder.empty()) continue;
    if (folder == "." || folder == "..") return std::nullopt;
    if (!result.empty()) result += '/';
    result += folder;
  }
  if (result.empty()) return std::nullopt;
  return result;
}

std::optional<std::size_t> resolve_game_match(const std::vector<MatchCandidate> &candidates,
                                              const GameMatch &match,
                                              const GameMatchSelection &selection) {
  if (candidates.empty()) return std::nullopt;
  if (match.global) {
    if (selection.global == GlobalMatchPolicy::not_window_bound) return std::nullopt;
    const auto active = std::ranges::find_if(
        candidates, [](const MatchCandidate &candidate) { return candidate.active; });
    return static_cast<std::size_t>(active == candidates.end() ? 0 : active - candidates.begin());
  }
  const FoldedSide folded_match = fold_match(match, selection.exact_path);
  if (!folded_match.usable || !has_identity(folded_match)) return std::nullopt;
  // Rank (inactive, not preferred); ties keep the earlier candidate so poll
  // order stays deterministic.
  std::optional<std::size_t> best;
  int best_rank = 4;
  for (std::size_t index = 0; index < candidates.size(); ++index) {
    if (!candidate_matches(candidates[index], folded_match, selection.exact_path)) continue;
    const int rank = (candidates[index].active ? 0 : 2) + (selection.preferred == index ? 0 : 1);
    if (rank < best_rank) {
      best = index;
      best_rank = rank;
    }
  }
  return best;
}

} // namespace layerc::core
