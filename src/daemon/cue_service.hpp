#pragma once

#include "layerc/audio/cue_player.hpp"
#include "layerc/core/automation_session.hpp"
#include "layerc/platform/cue_audio_settings.hpp"
#include "layerc/platform/profile_cue_sounds.hpp"
#include "layerc/runtime/runtime_services.hpp"

#include <functional>
#include <memory>
#include <utility>

namespace layerc::daemon {

// A session can move in a vector or be replaced at the same address. Keep a
// distinct identity for each engine configuration, without retaining the game.
struct CueSource {
  struct Identity {};
  std::shared_ptr<const Identity> identity;

  void configure(const core::GameProfile &profile);
};

class CueService final : public runtime::IRuntimeService {
public:
  using OutputFactory = std::function<std::unique_ptr<audio::AudioOutput>()>;

  CueService() : CueService(audio::make_audio_output) {}
  // Tests supply a device of their own.
  explicit CueService(OutputFactory output) : output_(std::move(output)) {}

  runtime::ServiceReconcileResult reconcile(const runtime::CapabilityDemand &) override;
  // Never waits for the device: demand ends whenever the game loses focus. The
  // stopping player stays owned, and no second one starts, until its thread ended.
  void quiesce() noexcept override;
  [[nodiscard]] runtime::RuntimeResourceStats resources() const noexcept override;
  void reload_settings();
  // Whether the daemon loop has to make passes.
  [[nodiscard]] bool active() const noexcept { return wanted_ || stopping_ != nullptr; }
  [[nodiscard]] std::string fault() const;
  [[nodiscard]] std::optional<core::TimePoint> next_deadline() const noexcept { return next_; }

  // One pass on the daemon loop. Omitted sources lose all voices at finish.
  void visit(const CueSource &source, core::AutomationSession &session,
             const std::filesystem::path &path, core::TimePoint now);
  void finish(core::TimePoint now);

private:
  struct Track {
    std::shared_ptr<const CueSource::Identity> identity;
    core::CueTracker tracker;
    platform::ProfileCueSounds sounds;
    bool seen{};
  };
  [[nodiscard]] bool start_player(core::TimePoint now);
  [[nodiscard]] bool finish_stopping(core::TimePoint now);

  OutputFactory output_;
  bool wanted_{};
  std::unique_ptr<audio::CuePlayer> player_;
  std::unique_ptr<audio::CuePlayer> stopping_;
  core::TimePoint stop_by_{};
  core::TimePoint check_at_{};
  std::vector<Track> tracks_;
  std::uint32_t voice_space_{};
  std::optional<core::TimePoint> next_;
  platform::CueAudioSettingsRead settings_;
};

} // namespace layerc::daemon
