#include "cue_window.hpp"

#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "editor_file_chooser.hpp"
#include "editor_session.hpp"
#include "editor_style.hpp"
#include "kit/check_box.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "options_window.hpp"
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
#include <chrono>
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

struct FaultText {
  std::string_view code;
  std::string_view why;
  std::string_view fix;
};

// Every code src/audio and its PipeWire owner report.
constexpr std::array fault_texts{
    FaultText{"audio_access_denied", "Windows denied access to the playback device",
              "Allow it in Windows sound settings"},
    FaultText{"audio_device_failed", "the playback device could not be started",
              "Check that other programs can play sound"},
    FaultText{"audio_device_in_use", "another program is using the playback device alone",
              "Close that program or choose another output device"},
    FaultText{"audio_device_lost", "the playback device was disconnected or changed",
              "Check that it is connected"},
    FaultText{"audio_device_missing", "there is no playback device",
              "Connect speakers or headphones"},
    FaultText{"audio_not_streaming", "the playback device did not respond",
              "Reconnect it or choose another output device"},
    FaultText{"audio_not_supported", "this Windows installation cannot open playback devices",
              "Install Windows updates, restart LayerE"},
    FaultText{"audio_output_missing", "this copy of LayerC cannot play sound",
              "Install a release with sound cues"},
    FaultText{"audio_service_not_running", "the Windows Audio service is not running",
              "Start it or restart Windows"},
    FaultText{"audio_stalled", "the playback device stopped responding",
              "Reconnect it or choose another output device"},
    FaultText{"audio_thread_failed", "LayerE could not run its audio thread",
              "Close other programs or restart LayerE"},
    FaultText{"pipewire_allocation_failed", "PipeWire playback ran out of memory",
              "Close other programs"},
    FaultText{"pipewire_config_override",
              "PIPEWIRE_CONFIG_NAME selects a custom PipeWire configuration",
              "Restart LayerE without that variable"},
    FaultText{"pipewire_connection_lost", "the connection to PipeWire was lost",
              "Check that PipeWire is running"},
    FaultText{"pipewire_library_missing", "the PipeWire library is not installed",
              "Install PipeWire 1.0 or later"},
    FaultText{"pipewire_library_unusable", "the installed PipeWire library does not work",
              "Install PipeWire 1.0 or later, restart LayerE"},
    FaultText{"pipewire_modules_missing", "some PipeWire modules are not installed",
              "Reinstall PipeWire"},
    FaultText{"pipewire_not_built", "this copy of LayerC was built without PipeWire",
              "Install a release with sound cues"},
    FaultText{"pipewire_not_running", "PipeWire is not running", "Start PipeWire or sign in again"},
    FaultText{"pipewire_start_failed", "PipeWire playback could not be started",
              "Restart PipeWire"},
    FaultText{"pipewire_stream_lost", "PipeWire stopped the playback",
              "Check that an output device is connected"},
    FaultText{"pipewire_version_requires_1_0", "the installed PipeWire is too old",
              "Install PipeWire 1.0 or later, restart LayerE"},
    FaultText{"sound_cues_not_built", "this copy of LayerC was built without sound cues",
              "Install a release with sound cues"},
};

constexpr const char *adding_hint =
    "Add a cue, or start from a rising tone or a warning and chime.";
constexpr const char *full_hint = "A cooldown can have 8 cues. Remove one to add another.";
constexpr const char *no_room_hint = "Adding a warning and chime needs room for 2 cues.";
constexpr const char *unsupported_hint =
    "This cue was made by a newer LayerC, so it is silent and cannot be edited here. Keep it as it "
    "is, or remove it.";
constexpr const char *own_sound_hint = "Browse for a WAV file to use your own sound.";
static_assert(core::max_cooldown_cues == 8);

// Use the shortest round-trippable decimal, not a rounded display value. An
// untouched pitch or envelope must survive switching cues and saving.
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

// Text without the marker of its access key.
std::string plain(const std::string_view label) {
  std::string text(label);
  std::erase(text, '&');
  return text;
}

class CueWindow final : public kit::DialogWindow {
public:
  CueWindow(EditorApp &app, EditorSession &session, Fl_Window &owner, std::size_t index,
            const CuePreviewOutput output)
      : DialogWindow(1, 1), app_(app), session_(session), index_(index), output_(output),
        generation_(session.edit_generation()),
        title_("Sound cues for " + session.document().profile().cooldowns[index].name +
               " — LayerE"),
        cues_(session.document().profile().cooldowns[index].cues) {
    copy_label(title_.c_str());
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
    // Actions under the control they belong to, in its column.
    const auto actions = [&](auto... buttons) {
      auto &group = *new kit::ButtonRow;
      (group.leading(*buttons), ...);
      group.end();
      const int width = group.width();
      form.field_row("", group, width * 100 / std::max(1, kit::scaled(100)) + 1);
      return &group;
    };
    const auto button = [&](const char *label, Fl_Callback *callback) {
      auto *control = new Fl_Button(0, 0, 0, metric(Metric::control_height), label);
      control->callback(callback, this);
      return control;
    };
    add_ = button("&Add cue", [](Fl_Widget *, void *data) {
      static_cast<CueWindow *>(data)->add_cues({core::CueDefinition{}});
    });
    add_rising_ = button("Add rising t&one", [](Fl_Widget *, void *data) {
      core::CueDefinition cue;
      cue.offset = -500ms;
      cue.shape.pitch_hz = 400;
      cue.shape.pitch_end_hz = 900;
      cue.shape.release = 5ms;
      static_cast<CueWindow *>(data)->add_cues({cue});
    });
    add_warning_ = button("Add &warning and chime", [](Fl_Widget *, void *data) {
      core::CueDefinition warning, chime;
      warning.offset = -3000ms;
      warning.length = 150ms;
      warning.shape.pitch_hz = warning.shape.pitch_end_hz = 440;
      chime.shape.sound = core::CueSound::triangle;
      static_cast<CueWindow *>(data)->add_cues({warning, chime});
    });
    cue_hint_ = &form.hint(*actions(add_, add_rising_, add_warning_), adding_hint,
                           {full_hint, no_room_hint, unsupported_hint});
    for (auto *control : std::array<Fl_Widget *, 4>{row_, add_, add_rising_, add_warning_})
      accessibility::describe_with(*control, *cue_hint_);
    event_ = choice("&Event", "Ready|Triggered|Active time ends");
    event_->callback(
        [](Fl_Widget *, void *data) { static_cast<CueWindow *>(data)->enable_fields(); }, this);
    offset_ = field("O&ffset (ms)");
    form.hint(*offset_, "Use a negative offset before ready or active time ends, or a positive one "
                        "after a trigger.");
    length_ = field("&Length (ms)");
    form.hint(*length_,
              "Leave blank to play until the event, or for 200 ms or the full file at the event.");
    sound_ = choice("&Sound", "Sine|Triangle|Square|Noise|WAV file");
    sound_->callback(
        [](Fl_Widget *, void *data) {
          auto &dialog = *static_cast<CueWindow *>(data);
          dialog.enable_fields();
          dialog.describe_sound();
        },
        this);
    browse_ = button("&Browse for WAV file...", [](Fl_Widget *, void *data) {
      static_cast<CueWindow *>(data)->browse_sound();
    });
    sound_hint_ =
        &form.hint(*actions(browse_), own_sound_hint,
                   {silent_sound_hint("the profile's sounds are larger than 4 MiB together")});
    for (auto *control : std::array<Fl_Widget *, 2>{sound_, browse_})
      accessibility::describe_with(*control, *sound_hint_);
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
    if (!can_preview()) {
      form.hint(*each_, unavailable_hint);
      accessibility::set_accessible_description(*each_, {}); // it is about Preview
    }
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
    if (!can_preview()) accessibility::describe_with_tooltip(preview, unavailable_hint);
    buttons.action(preview);
    auto &ok = *new Fl_Button(0, 0, 0, metric(Metric::control_height), "Save cues");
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
          error(cue_preview_error(status.reason), preview_);
        }
      }
    }
    return accepted_;
  }

private:
  static constexpr const char *unavailable_hint =
      "This copy of LayerC cannot play sound, so Preview is off. You can still edit cues.";

  [[nodiscard]] bool can_preview() const {
#ifdef LAYERC_EDITOR_SOUND_CUES
    return true;
#else
    return output_ != nullptr;
#endif
  }
  static std::string silent_sound_hint(const std::string &reason) {
    return "This cue plays a sine tone instead because " + reason +
           ". Browse for a WAV file to replace it.";
  }
  bool error(const std::string &message, Fl_Widget *field = nullptr) {
    message_prompt(this, title_, message, StatusKind::failure);
    // Closed under the message. Without an EWMH window manager, FLTK gives a
    // window the focus by showing it, which would open the dialog again.
    if (!shown()) return false;
    if (field) field->take_focus();
    if (auto *input = dynamic_cast<Fl_Input *>(field)) input->insert_position(input->size(), 0);
    return false;
  }
  // "Offset (ms) must be a whole number from 0 to 600000."
  template <class T>
  bool range_error(Fl_Input &input, const std::string_view kind, const T low, const T high,
                   const std::string_view more) {
    std::array<char, 64> buffer{};
    const auto text = [&](const T value) {
      const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value).ptr;
      return std::string(buffer.data(), end);
    };
    const auto *label = accessibility::accessible_label(input);
    return error(plain(label && label->label() ? label->label() : "This field") + " must be " +
                     std::string(kind) + " from " + text(low) + " to " + text(high) +
                     std::string(more),
                 &input);
  }
  bool current() {
    return generation_ == session_.edit_generation() ||
           error("The profile changed. Cancel and open Sound cues again.");
  }
  bool editable() const { return selected_ < cues_.size() && !cues_[selected_].unsupported; }
  void enable_fields() {
    const bool enabled = editable();
    for (auto *field : std::array<Fl_Widget *, 14>{event_, offset_, length_, sound_, browse_,
                                                   pitch_, pitch_end_, gain_, gain_end_, pulse_,
                                                   attack_, release_, each_, preview_}) {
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
    if (!can_preview()) preview_->deactivate();
    // A closed list skips what is off, so the keys never pick a missing file.
    constexpr int file = static_cast<int>(core::CueSound::file);
    sound_->mode(file, asset_.empty() && sound_->value() != file ? FL_MENU_INACTIVE : 0);
    // Taking an unsupported cue out needs no knowledge of what it holds.
    set_enabled(*remove_, selected_ < cues_.size());
    const auto room = core::max_cooldown_cues - cues_.size();
    set_enabled(*add_, room >= 1);
    set_enabled(*add_rising_, room >= 1);
    set_enabled(*add_warning_, room >= 2);
    const auto *full = room == 0 ? full_hint : no_room_hint;
    accessibility::set_tooltip(*add_, room >= 1 ? "" : full);
    accessibility::set_tooltip(*add_rising_, room >= 1 ? "" : full);
    accessibility::set_tooltip(*add_warning_, room >= 2 ? "" : full);
    cue_hint_->copy_label(selected_ < cues_.size() && !enabled ? unsupported_hint
                          : room < 2                           ? full
                                                               : adding_hint);
  }
  static void set_enabled(Fl_Widget &control, const bool enabled) {
    if (enabled)
      control.activate();
    else
      control.deactivate();
  }
  // Says which sound a file cue plays, or why it plays another one.
  void describe_sound() {
    std::string text = own_sound_hint;
    if (editable() && sound_->value() == static_cast<int>(core::CueSound::file)) {
      auto cue = cues_[selected_];
      cue.shape.sound = core::CueSound::file;
      cue.asset = asset_;
      std::string reason;
      if (const auto clip = load_clip(cue, reason))
        text = "WAV file, " +
               std::to_string(clip->frames.size() * 1000 / std::max(1U, clip->sample_rate)) +
               " ms.";
      else
        text = silent_sound_hint(reason);
    }
    sound_hint_->copy_label(text.c_str());
  }
  // The decoded sound of `cue` in place of the selected one.
  audio::CuePlayer::Clip load_clip(const core::CueDefinition &cue, std::string &reason) const {
    const auto asset = core::cue_asset(cue);
    if (asset.empty()) {
      reason = "no WAV file is stored for it";
      return nullptr;
    }
    auto profile = session_.document().profile();
    profile.cooldowns[index_].cues = cues_;
    profile.cooldowns[index_].cues[selected_] = cue;
    const auto owned = session_.owned_cue_sounds();
    std::vector<platform::EncodedCueSound> combined(owned.begin(), owned.end());
    combined.insert(combined.end(), sounds_.begin(), sounds_.end());
    const auto loaded =
        platform::load_profile_cue_sounds(session_.document().path(), profile, combined);
    const auto fault = std::ranges::find(loaded.faults, asset, &platform::CueSoundFault::asset);
    if (fault != loaded.faults.end()) reason = fault->message;
    return loaded.find(asset);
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
    row_->value(static_cast<int>(selected_));
    const auto cue = editable() ? cues_[selected_] : core::CueDefinition{};
    event_->value(static_cast<int>(cue.anchor));
    put(*offset_, cue.offset.count());
    if (cue.length)
      put(*length_, cue.length->count());
    else
      length_->value("");
    sound_->value(static_cast<int>(cue.shape.sound));
    asset_ = cue.asset;
    put(*pitch_, cue.shape.pitch_hz);
    put(*pitch_end_, cue.shape.pitch_end_hz);
    put(*gain_, cue.shape.gain);
    put(*gain_end_, cue.shape.gain_end);
    put(*pulse_, cue.shape.pulse_hz);
    put(*attack_, cue.shape.attack.count());
    put(*release_, cue.shape.release.count());
    each_->value(cue.each_charge);
    if (!editable()) {
      // Default values would look like the settings of a cue that is not there.
      event_->value(-1);
      sound_->value(-1);
      for (auto *input :
           {offset_, length_, pitch_, pitch_end_, gain_, gain_end_, pulse_, attack_, release_})
        input->value("");
    }
    enable_fields();
    describe_sound();
    redraw();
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
                              long long high, const std::string_view more = ".") {
      long long parsed{};
      if (!number(input, parsed) || parsed < low || parsed > high)
        return range_error(input, "a whole number", low, high, more);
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
      if (!duration(*length_, length, core::min_cue_length.count(), core::max_cue_length.count(),
                    ", or blank."))
        return false;
      next.length = length;
    }
    const auto decimal = [&](Fl_Input &input, double &value, const double low, const double high) {
      if (!input.active()) return true;
      double parsed{};
      if (!number(input, parsed) || parsed < low || parsed > high)
        return range_error(input, "a number", low, high, ". Use a point for decimals.");
      value = parsed;
      return true;
    };
    if (!decimal(*pitch_, next.shape.pitch_hz, core::min_cue_pitch_hz, core::max_cue_pitch_hz) ||
        !decimal(*pitch_end_, next.shape.pitch_end_hz, core::min_cue_pitch_hz,
                 core::max_cue_pitch_hz) ||
        !decimal(*gain_, next.shape.gain, 0.0, core::max_cue_gain) ||
        !decimal(*gain_end_, next.shape.gain_end, 0.0, core::max_cue_gain) ||
        !decimal(*pulse_, next.shape.pulse_hz, 0.0, core::max_cue_pulse_hz))
      return false;
    if (!duration(*attack_, next.shape.attack, 0, core::max_cue_edge.count()) ||
        !duration(*release_, next.shape.release, 0, core::max_cue_edge.count()))
      return false;
    auto profile = session_.document().profile();
    profile.cooldowns[index_].cues = cues_;
    profile.cooldowns[index_].cues[selected_] = next;
    if (const auto invalid = core::validate_profile(profile))
      return error("Could not use these cue settings. " + profile_error_line(*invalid) + ".");
    cues_[selected_] = std::move(next);
    return true;
  }
  void select() {
    const int selected = row_->value();
    if (selected < 0 || !stage()) {
      row_->value(static_cast<int>(selected_));
      return;
    }
    if (cues_.empty()) return;
    selected_ = static_cast<std::size_t>(selected);
    rebuild();
  }
  // Selects the first added cue.
  void add_cues(const std::initializer_list<core::CueDefinition> added) {
    if (cues_.size() + added.size() > core::max_cooldown_cues || !stage()) return;
    selected_ = cues_.size();
    cues_.insert(cues_.end(), added);
    rebuild();
    keep_focus();
  }
  void remove_current() {
    if (selected_ >= cues_.size()) return;
    cues_.erase(cues_.begin() + static_cast<std::ptrdiff_t>(selected_));
    if (selected_ && selected_ == cues_.size()) --selected_;
    rebuild();
    keep_focus();
  }
  // The pressed button may have gone off.
  void keep_focus() {
    if (const auto *focus = Fl::focus(); !focus || !focus->active_r()) row_->take_focus();
  }
  void browse_sound() {
    if (!editable()) return;
    const auto path = choose_editor_file(
        {app_, EditorFileRequest::Mode::open, "Choose sound", "Open", "WAV audio", {"wav"}});
    if (!path) return;
    auto result = platform::import_cue_sound(*path);
    auto *clip = std::get_if<platform::EncodedCueSound>(&result);
    if (!clip) {
      error(core::cue_sound_error_text(std::get<core::CueSoundError>(result)), browse_);
      return;
    }
    sound_->value(static_cast<int>(core::CueSound::file));
    asset_ = clip->asset;
    if (std::ranges::find(sounds_, asset_, &platform::EncodedCueSound::asset) == sounds_.end())
      sounds_.push_back(std::move(*clip));
    std::erase_if(sounds_, [&](const auto &sound) {
      if (sound.asset == asset_) return false;
      return std::ranges::none_of(cues_, [&](const auto &cue) { return cue.asset == sound.asset; });
    });
    enable_fields();
    describe_sound();
  }
  void preview() {
    if (!can_preview() || !stage() || !editable()) return;
    const auto settings = usable_cue_audio_settings(*this, platform::read_cue_audio_settings());
    if (!settings) return;
    if (settings->muted || !settings->volume_percent) {
      error(settings->muted ? "Could not preview the sound because sound cues are muted. Turn off "
                              "Mute sound cues in Options, then preview again."
                            : "Could not preview the sound because the volume is 0 %. Raise Sound "
                              "volume in Options, then preview again.",
            preview_);
      return;
    }
    const auto &cue = cues_[selected_];
    audio::CuePlayer::Clip clip;
    if (cue.shape.sound == core::CueSound::file) {
      std::string reason;
      clip = load_clip(cue, reason);
      if (!clip) {
        error("Could not preview the sound because " + reason +
                  ". Browse for a WAV file to replace it.",
              browse_);
        return;
      }
    }
    if (!player_) {
      // Lets the audio thread wake this loop, which then reads the status. It
      // carries nothing, so a wake that comes late has no dialog to reach.
      [[maybe_unused]] static const int wakes = Fl::lock();
      const auto wake = [] { Fl::awake(); };
      if (output_)
        player_.emplace(output_(), wake);
      else
        player_.emplace(audio::make_audio_output(), wake);
    }
    player_->release_all();
    player_->set_volume(settings->volume_percent, false);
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
  CuePreviewOutput output_;
  std::uint64_t generation_;
  std::string title_;
  std::size_t selected_{};
  std::vector<core::CueDefinition> cues_;
  std::vector<platform::EncodedCueSound> sounds_;
  std::string asset_;
  EditorChoice *row_{}, *event_{}, *sound_{};
  Fl_Input *offset_{}, *length_{}, *pitch_{}, *pitch_end_{}, *gain_{}, *gain_end_{}, *pulse_{},
      *attack_{}, *release_{};
  kit::CheckBox *each_{};
  Fl_Button *add_{}, *add_rising_{}, *add_warning_{}, *browse_{}, *remove_{}, *preview_{};
  Fl_Box *cue_hint_{}, *sound_hint_{};
  std::optional<kit::DialogFrame> frame_;
  std::optional<audio::CuePlayer> player_;
  core::CueVoiceId voice_{};
  bool accepted_{};
};
} // namespace

std::string cue_preview_error(const std::string_view code) {
  const auto found = std::ranges::find(fault_texts, code, &FaultText::code);
  const auto &text = found != fault_texts.end()
                         ? *found
                         : FaultText{{},
                                     "of an unexpected sound problem",
                                     "Check that other programs can play sound"};
  return "Could not preview the sound because " + std::string(text.why) + ". " +
         std::string(text.fix) + ", then preview again.";
}

bool edit_sound_cues(EditorApp &app, EditorSession &session, Fl_Window &owner, std::size_t index,
                     const CuePreviewOutput output) {
  CueWindow dialog(app, session, owner, index, output);
  return dialog.run();
}
} // namespace layerc::editor
