#pragma once

// The input display: overlay rows that light while a key or button that the
// profile binds is down. A row names a cooldown, never a key, so nothing can ask
// for an unbound one. The held state lives in a window session's memory only and
// has one reader, the overlay renderer.

#include "layerc/core/input_names.hpp"
#include "layerc/core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace layerc::core {

struct AutomationProfile;

inline constexpr std::size_t max_input_rows_per_profile = 16;
// A tap shorter than this stays visible for it. Clearing overrides it.
inline constexpr Milliseconds min_input_lit_time{80};

enum class InputRowProblem : std::uint8_t { none, missing_cooldown, unbound, over_limit };

// One input item, resolved against its whole profile.
struct InputRow {
  std::string panel_id;
  std::string item_id;
  std::string cooldown_id;
  // "Left Ctrl + F or Mouse button 4"; empty when nothing is bound.
  std::string keys{};
  InputRowProblem problem{InputRowProblem::none};

  bool operator==(const InputRow &) const = default;
};
[[nodiscard]] std::vector<InputRow> input_rows(const GameProfile &profile,
                                               KeyNames names = nullptr);
[[nodiscard]] const InputRow *find_input_row(std::span<const InputRow> rows,
                                             std::string_view panel_id,
                                             std::string_view item_id) noexcept;

// Whether each shown cooldown's chord is down. Nothing here says which binding,
// which key or when. A global profile, and a profile without a usable input row,
// tracks nothing at all.
//
// A token lights a row only through a press seen after its release was seen:
// neither a key that was already down nor one pressed elsewhere can light it.
class HeldBindings {
public:
  HeldBindings() = default;
  explicit HeldBindings(const GameProfile &profile);

  [[nodiscard]] bool tracking() const noexcept { return !tokens_.empty(); }
  // One event of an active session. True when a row's lit state changed.
  [[nodiscard]] bool feed(const InputEvent &event, TimePoint now);
  // Everything goes dark at once and every token waits for its release. True
  // when a row was lit.
  bool clear() noexcept;
  // The tokens still waiting, for a caller that can tell which are up now.
  [[nodiscard]] std::vector<InputToken> waiting() const;
  // The token is known to be up. Never lights anything.
  void observed_up(const InputToken &token) noexcept;
  // Ends the minimum lit time of released chords. True when a row went dark.
  [[nodiscard]] bool expire(TimePoint now) noexcept;
  // When expire() next has something to do.
  [[nodiscard]] std::optional<TimePoint> next_deadline() const noexcept;
  [[nodiscard]] bool lit(std::string_view cooldown_id) const noexcept;

private:
  enum class TokenState : std::uint8_t { waiting, up, down };
  struct Token {
    InputToken token;
    TokenState state{TokenState::waiting};
    std::vector<std::size_t> chords;
  };
  struct Chord {
    std::size_t row{};
    std::vector<std::size_t> tokens;
  };
  struct Row {
    std::string cooldown_id;
    bool lit{};
    TimePoint until{};
  };

  [[nodiscard]] Token *find(const InputToken &token) noexcept;
  [[nodiscard]] bool chord_down(const Chord &chord) const noexcept;
  [[nodiscard]] bool row_down(std::size_t row) const noexcept;

  std::vector<Token> tokens_; // sorted by token
  std::vector<Chord> chords_;
  std::vector<Row> rows_;
};

// How many different bound keys and buttons the profile's input rows show.
[[nodiscard]] std::size_t shown_input_count(const GameProfile &profile);
// An enabled rule runs on every key press or release, bound or not.
[[nodiscard]] bool automation_reads_every_key(const AutomationProfile &automation);
// What someone should know before they import the profile, one sentence or two
// for each point; empty when there is nothing to say.
[[nodiscard]] std::vector<std::string> import_notices(const GameProfile &profile,
                                                      const AutomationProfile *automation,
                                                      std::size_t missing_sounds = 0);

} // namespace layerc::core
