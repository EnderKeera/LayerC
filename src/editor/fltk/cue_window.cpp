#include "cue_window.hpp"

#include "appearance_window.hpp"
#include "editor_file_chooser.hpp"
#include "editor_session.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "profile_edit.hpp"
#include "prompt_dialog.hpp"
#include "layerc/audio/cue_player.hpp"
#include "layerc/core/profile.hpp"
#include "layerc/platform/cue_audio_settings.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Input.H>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace layerc::editor {
namespace {
using kit::Metric;
using kit::metric;
using namespace std::chrono_literals;

constexpr auto title = "Sound cues — LayerE";

// Use the shortest round-trippable decimal, not a rounded display value. An
// untouched pitch or envelope must survive switching rows and pressing OK.
template <class T>
void put(Fl_Input &input, T value) {
  std::array<char, 64> buffer{};
  const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  input.value(std::string(buffer.data(), result.ptr).c_str());
}

template <class T>
bool number(const Fl_Input &input, T &value) {
  const char *start = input.value();
  const auto *end = start + input.size();
  const auto parsed = std::from_chars(start, end, value);
  return parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(value);
}

class CueWindow final : public kit::DialogWindow {
public:
  CueWindow(EditorApp &app, EditorSession &session, Fl_Window &owner, std::size_t index)
      : DialogWindow(1, 1, title), app_(app), session_(session), index_(index),
        generation_(session.edit_generation()),
        cues_(session.document().profile().cooldowns[index].cues) {
    auto &form = *new kit::Form;
    const auto choice = [&](const char *label, const char *items) {
      auto *control = new EditorChoice(0, 0, 0, metric(Metric::combo_height));
      if (items) control->add(items);
      form.field_row(label, *control);
      return control;
    };
    const auto field = [&](const char *label) {
      auto *input = new EditorField<Fl_Input>(0, 0, 0, metric(Metric::control_height));
      form.field_row(label, *input);
      return input;
    };
    row_ = choice("&Cue", nullptr);
    row_->callback([](Fl_Widget *, void *data) { static_cast<CueWindow *>(data)->select(); }, this);
#ifdef LAYERC_EDITOR_SOUND_CUES
    form.hint(*row_, "Choose Add cue to add another sound to this cooldown.");
#else
    form.hint(*row_, "Sound playback is unavailable in this build. You can still edit cues.");
#endif
    event_ = choice("&Event", "Ready|Triggered|Active time ends");
    event_->callback(
        [](Fl_Widget *, void *data) { static_cast<CueWindow *>(data)->enable_fields(); }, this);
    offset_ = field("O&ffset (ms)");
    form.hint(*offset_, "Use a negative offset before ready or active time ends, or a positive one "
                        "after a trigger.");
    length_ = field("&Length (ms)");
    form.hint(*length_,
              "Leave blank to play until the event, or for 200 ms or the full file at the event.");
    sound_ = choice("&Sound", "Sine|Triangle|Square|Noise|Choose WAV file...");
    sound_->callback(
        [](Fl_Widget *, void *data) { static_cast<CueWindow *>(data)->choose_sound(); }, this);
    pitch_ = field("Start pitch (&Hz)");
    pitch_end_ = field("End p&itch (Hz)");
    gain_ = field("Start &volume (%)");
    gain_end_ = field("En&d volume (%)");
    pulse_ = field("P&ulse rate (Hz)");
    form.hint(*pulse_, "Use 0 for a continuous sound.");
    attack_ = field("Fade i&n (ms)");
    release_ = field("Fade ou&t (ms)");
    each_ = new kit::CheckBox(0, 0, 0, metric(Metric::control_height),
                              "Play for each recovered char&ge");
    form.check_row(*each_);
    form.end();
    auto &buttons = *new kit::ButtonRow;
    auto &remove = *new Fl_Button(0, 0, 0, metric(Metric::control_height), "&Remove cue");
    remove_ = &remove;
    remove.callback(
        [](Fl_Widget *, void *data) { static_cast<CueWindow *>(data)->remove_current(); }, this);
    buttons.leading(remove);
    auto &preview = *new Fl_Button(0, 0, 0, metric(Metric::control_height), "&Preview");
    preview_ = &preview;
    preview.callback([](Fl_Widget *, void *data) { static_cast<CueWindow *>(data)->preview(); },
                     this);
    buttons.action(preview);
    auto &ok = *new Fl_Button(0, 0, 0, metric(Metric::control_height), "OK");
    auto &cancel = *new Fl_Button(0, 0, 0, metric(Metric::control_height), "Cancel");
    buttons.action(ok);
    buttons.action(cancel);
    buttons.end();
    end();
    ok.callback([](Fl_Widget *, void *data) { static_cast<CueWindow *>(data)->accept(); }, this);
    cancel.callback([](Fl_Widget *widget, void *) { widget->window()->hide(); });
    primary_button(ok);
    dialog_actions(ok, cancel);
    set_modal();
    screen_num(owner.screen_num());
    position(owner.x(), owner.y());
    frame_.emplace(*this, form, buttons, 520, 0, kit::DialogSizing::resizable);
    position(owner.x() + (owner.w() - w()) / 2, owner.y() + (owner.h() - h()) / 2);
    frame_->place();
    apply_editor_window_appearance(*this);
    rebuild();
  }

  bool run() {
    show();
    frame_->refit();
    row_->take_focus();
    while (shown()) {
      Fl::wait();
      if (player_ && shown()) {
        const auto status = player_->status();
        if (!status.reason.empty()) {
          player_.reset();
          error("Could not preview the sound: " + status.reason);
        }
      }
    }
    return accepted_;
  }

private:
  bool error(const std::string &message, Fl_Widget *field = nullptr) {
    message_prompt(this, title, message, StatusKind::failure);
    if (field) field->take_focus();
    return false;
  }
  bool current() {
    return generation_ == session_.edit_generation() ||
           error("The profile changed. Cancel and open Sound cues again.");
  }
  bool editable() const { return selected_ < cues_.size() && !cues_[selected_].unsupported; }
  void enable_fields() {
    const bool enabled = editable();
    for (auto *field :
         std::array<Fl_Widget *, 13>{event_, offset_, length_, sound_, pitch_, pitch_end_, gain_,
                                     gain_end_, pulse_, attack_, release_, each_, preview_}) {
      if (enabled)
        field->activate();
      else
        field->deactivate();
    }
    if (sound_->value() >= static_cast<int>(core::CueSound::noise)) {
      pitch_->deactivate();
      pitch_end_->deactivate();
    }
    if (event_->value() != 0) each_->deactivate();
#ifndef LAYERC_EDITOR_SOUND_CUES
    preview_->deactivate();
#endif
    if (enabled)
      remove_->activate();
    else
      remove_->deactivate();
  }
  void rebuild() {
    row_->clear();
    if (cues_.empty()) row_->add("No cues");
    for (std::size_t i = 0; i < cues_.size(); ++i) {
      const auto &cue = cues_[i];
      const auto label = cue.unsupported                            ? "Unsupported cue"
                         : cue.anchor == core::CueAnchor::ready     ? "Ready"
                         : cue.anchor == core::CueAnchor::triggered ? "Triggered"
                                                                    : "Active time ends";
      row_->add((std::to_string(i + 1) + ": " + label).c_str());
    }
    if (cues_.size() < core::max_cooldown_cues) {
      row_->add("Add cue|Add rising tone");
      if (cues_.size() + 2 <= core::max_cooldown_cues) row_->add("Add warning and chime");
    }
    row_->value(static_cast<int>(selected_));
    const auto cue = editable() ? cues_[selected_] : core::CueDefinition{};
    event_->value(static_cast<int>(cue.anchor));
    put(*offset_, cue.offset.count());
    if (cue.length)
      put(*length_, cue.length->count());
    else
      length_->value("");
    chosen_sound_ = static_cast<int>(cue.shape.sound);
    sound_->value(chosen_sound_);
    asset_ = cue.asset;
    put(*pitch_, cue.shape.pitch_hz);
    put(*pitch_end_, cue.shape.pitch_end_hz);
    put(*gain_, cue.shape.gain);
    put(*gain_end_, cue.shape.gain_end);
    put(*pulse_, cue.shape.pulse_hz);
    put(*attack_, cue.shape.attack.count());
    put(*release_, cue.shape.release.count());
    each_->value(cue.each_charge);
    enable_fields();
  }
  bool stage() {
    if (!current()) return false;
    if (!editable()) return true;
    auto next = cues_[selected_];
    next.anchor = static_cast<core::CueAnchor>(event_->value());
    next.each_charge = each_->active() && each_->value() != 0;
    next.shape.sound = static_cast<core::CueSound>(sound_->value());
    next.asset = next.shape.sound == core::CueSound::file ? asset_ : std::string{};
    const auto duration = [&](Fl_Input &input, core::Milliseconds &value, long long low,
                              long long high) {
      long long parsed{};
      if (!number(input, parsed) || parsed < low || parsed > high)
        return error("Enter a whole number from " + std::to_string(low) + " to " +
                         std::to_string(high) + ".",
                     &input);
      value = core::Milliseconds{parsed};
      return true;
    };
    const bool trigger = next.anchor == core::CueAnchor::triggered;
    if (!duration(*offset_, next.offset, trigger ? 0 : -core::max_cue_offset.count(),
                  trigger ? core::max_cue_offset.count() : 0))
      return false;
    next.length.reset();
    if (length_->size()) {
      core::Milliseconds length{};
      if (!duration(*length_, length, core::min_cue_length.count(), core::max_cue_length.count()))
        return false;
      next.length = length;
    }
    for (const auto &[input, value] :
         std::array<std::pair<Fl_Input *, double *>, 5>{{{pitch_, &next.shape.pitch_hz},
                                                         {pitch_end_, &next.shape.pitch_end_hz},
                                                         {gain_, &next.shape.gain},
                                                         {gain_end_, &next.shape.gain_end},
                                                         {pulse_, &next.shape.pulse_hz}}})
      if (input->active() && !number(*input, *value))
        return error("Enter a number using a decimal point.", input);
    if (!duration(*attack_, next.shape.attack, 0, core::max_cue_edge.count()) ||
        !duration(*release_, next.shape.release, 0, core::max_cue_edge.count()))
      return false;
    auto profile = session_.document().profile();
    profile.cooldowns[index_].cues = cues_;
    profile.cooldowns[index_].cues[selected_] = next;
    if (const auto invalid = core::validate_profile(profile))
      return error(profile_error_line(*invalid));
    cues_[selected_] = std::move(next);
    return true;
  }
  void select() {
    const int selected = row_->value();
    if (selected < 0 || !stage()) {
      row_->value(static_cast<int>(selected_));
      return;
    }
    if (cues_.empty() && !selected) return;
    const auto first_action = std::max<std::size_t>(1, cues_.size());
    if (static_cast<std::size_t>(selected) >= first_action) {
      const auto preset = static_cast<std::size_t>(selected) - first_action;
      selected_ = cues_.size();
      auto &cue = cues_.emplace_back();
      if (preset == 1) {
        cue.offset = -500ms;
        cue.shape.pitch_hz = 400;
        cue.shape.pitch_end_hz = 900;
        cue.shape.release = 5ms;
      } else if (preset == 2) {
        cue.offset = -3000ms;
        cue.length = 150ms;
        cue.shape.pitch_hz = cue.shape.pitch_end_hz = 440;
        cues_.emplace_back().shape.sound = core::CueSound::triangle;
      }
    } else
      selected_ = static_cast<std::size_t>(selected);
    rebuild();
  }
  void remove_current() {
    if (!editable()) return;
    cues_.erase(cues_.begin() + static_cast<std::ptrdiff_t>(selected_));
    if (selected_ && selected_ == cues_.size()) --selected_;
    rebuild();
  }
  void choose_sound() {
    if (!editable()) return;
    if (sound_->value() == static_cast<int>(core::CueSound::file)) {
      sound_->value(chosen_sound_);
      const auto path = choose_editor_file(
          {app_, EditorFileRequest::Mode::open, "Choose sound", "Open", "WAV audio", {"wav"}});
      if (path) {
        auto result = platform::import_cue_sound(*path);
        if (auto *clip = std::get_if<platform::EncodedCueSound>(&result)) {
          sound_->value(static_cast<int>(core::CueSound::file));
          asset_ = clip->asset;
          if (std::ranges::find(sounds_, asset_, &platform::EncodedCueSound::asset) ==
              sounds_.end())
            sounds_.push_back(std::move(*clip));
          std::erase_if(sounds_, [&](const auto &sound) {
            if (sound.asset == asset_) return false;
            return std::ranges::none_of(cues_,
                                        [&](const auto &cue) { return cue.asset == sound.asset; });
          });
        } else
          error(std::get<core::CueSoundError>(result).message, sound_);
      }
    }
    chosen_sound_ = sound_->value();
    enable_fields();
  }
  void preview() {
    if (!stage() || !editable()) return;
    const auto settings = platform::read_cue_audio_settings();
    if (!settings.fault.empty()) {
      error(settings.fault);
      return;
    }
    if (settings.value.muted || !settings.value.volume_percent) {
      error("Sound is muted. Check the volume and mute settings in Options.");
      return;
    }
    const auto &cue = cues_[selected_];
    audio::CuePlayer::Clip clip;
    if (cue.shape.sound == core::CueSound::file) {
      auto profile = session_.document().profile();
      profile.cooldowns[index_].cues = cues_;
      auto owned = session_.owned_cue_sounds();
      std::vector<platform::EncodedCueSound> combined(owned.begin(), owned.end());
      combined.insert(combined.end(), sounds_.begin(), sounds_.end());
      clip = platform::load_profile_cue_sounds(session_.document().path(), profile, combined)
                 .find(cue.asset);
      if (!clip) {
        error("Could not load this sound. Choose a WAV file again.", sound_);
        return;
      }
    }
    if (!player_) player_.emplace();
    player_->release_all();
    player_->set_volume(settings.value.volume_percent, false);
    core::CueStart start;
    start.voice = ++voice_;
    start.start = core::MonotonicClock::now();
    start.latest_start = start.start + core::max_timed_cue_lateness;
    start.shape = cue.shape;
    start.length = cue.length;
    if (core::cue_sustains(cue)) start.anchor = start.start - cue.offset;
    core::CueUpdate update;
    update.starts.push_back(start);
    player_->apply(update, [&](const auto &) { return clip; });
  }
  void accept() {
    if (!stage()) return;
    if (const auto failure = session_.edit_cues(index_, cues_, sounds_)) {
      error(*failure);
      return;
    }
    accepted_ = true;
    hide();
  }

  EditorApp &app_;
  EditorSession &session_;
  std::size_t index_;
  std::uint64_t generation_;
  std::size_t selected_{};
  std::vector<core::CueDefinition> cues_;
  std::vector<platform::EncodedCueSound> sounds_;
  std::string asset_;
  int chosen_sound_{};
  EditorChoice *row_{}, *event_{}, *sound_{};
  Fl_Input *offset_{}, *length_{}, *pitch_{}, *pitch_end_{}, *gain_{}, *gain_end_{}, *pulse_{},
      *attack_{}, *release_{};
  kit::CheckBox *each_{};
  Fl_Button *remove_{}, *preview_{};
  std::optional<kit::DialogFrame> frame_;
  std::optional<audio::CuePlayer> player_;
  core::CueVoiceId voice_{};
  bool accepted_{};
};
} // namespace

bool edit_sound_cues(EditorApp &app, EditorSession &session, Fl_Window &owner, std::size_t index) {
  CueWindow dialog(app, session, owner, index);
  return dialog.run();
}
} // namespace layerc::editor
