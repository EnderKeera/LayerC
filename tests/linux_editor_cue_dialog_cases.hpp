#pragma once

// The Sound cues dialog, driven through its real widgets and nested prompts.
// Included once, by linux_editor_dialog_tests.cpp.

#include "cue_window.hpp"
#include "editor_file_chooser.hpp"
#include "linux_editor_dialog_fixture.hpp"
#include "options_window.hpp"

#include "layerc/core/cue_sound.hpp"
#include "layerc/core/hash.hpp"
#include "layerc/platform/profile_cue_sounds.hpp"

// The editor library keeps its audio dependency private.
#include "../src/audio/include/layerc/audio/audio_output.hpp"

#include <cctype>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <set>

namespace {
namespace audio = layerc::audio;
using namespace std::chrono_literals;

// Runs steps against whatever dialog is modal, one for each timer tick, also
// while a step waits inside a nested prompt. A step returns false to be asked
// again. The last one has to close its dialog.
class ModalScript final {
public:
  using Step = std::function<bool(Fl_Window &)>;
  explicit ModalScript(std::vector<Step> steps) : steps_(std::move(steps)) {
    Fl::add_timeout(0.01, tick, this);
  }
  ~ModalScript() {
    Fl::remove_timeout(tick, this);
    expect(next_ == steps_.size(), "every step of the dialog script ran");
  }
  ModalScript(const ModalScript &) = delete;
  ModalScript &operator=(const ModalScript &) = delete;

private:
  static void tick(void *data) {
    auto &self = *static_cast<ModalScript *>(data);
    Fl::add_timeout(0.01, tick, data);
    auto *modal = Fl::modal();
    if (!modal) return;
    const bool finished = self.next_ == self.steps_.size();
    if (++self.idle_ > (finished ? 50 : 500)) {
      // Never leave a failed script blocking the suite.
      expect(false, "the dialog script left no dialog open");
      modal->hide();
      return;
    }
    if (finished) return;
    const auto step = self.steps_[self.next_];
    const auto idle = std::exchange(self.idle_, 0);
    ++self.next_; // first: a nested prompt runs the following steps
    if (!step(*modal)) {
      --self.next_;
      self.idle_ = idle;
    }
  }

  std::vector<Step> steps_;
  std::size_t next_{};
  int idle_{};
};

// A control by its own label or by the label beside it, never that label itself.
template <class Widget>
Widget *cue_control(Fl_Group &group, const std::string_view name) {
  for (int i = 0; i < group.children(); ++i) {
    auto *child = group.child(i);
    const auto *side = editor::accessibility::accessible_label(*child);
    const char *label = side ? side->label() : child->label();
    if (auto *control = dynamic_cast<Widget *>(child);
        control && !dynamic_cast<Fl_Box *>(child) && label && name == label)
      return control;
    if (auto *nested = child->as_group())
      if (auto *control = cue_control<Widget>(*nested, name)) return control;
  }
  return nullptr;
}

bool press_cue_button(Fl_Window &dialog, const std::string &label) {
  auto *button = find_button(dialog, label);
  if (!expect(button && button->active_r(), "the dialog offers " + label)) return true;
  button->do_callback();
  return true;
}

std::string prompt_text(const Fl_Group &group) {
  std::string text;
  for (int i = 0; i < group.children(); ++i) {
    const auto *child = group.child(i);
    if (child == nullptr) continue;
    if (const auto *nested = child->as_group())
      text += prompt_text(*nested);
    else if (child->label() && !dynamic_cast<const Fl_Button *>(child))
      text += child->label();
  }
  return text;
}

// Reads a message and answers it with one of its buttons.
ModalScript::Step answer(std::string expected, std::string button = "OK") {
  return [expected = std::move(expected), button = std::move(button)](Fl_Window &prompt) {
    const auto text = prompt_text(prompt);
    expect(text == expected, "the message reads: " + expected + "\nbut was: " + text);
    if (auto *control = find_button(prompt, button))
      control->do_callback();
    else
      expect(false, "the message offers " + button);
    return true;
  };
}

void key_to(Fl_Widget &widget, const int key, std::string text = {}) {
  auto *const old_text = Fl::e_text;
  const int old_key = Fl::e_keysym, old_state = Fl::e_state, old_length = Fl::e_length;
  Fl::e_keysym = key;
  Fl::e_state = 0;
  Fl::e_text = text.data();
  Fl::e_length = static_cast<int>(text.size());
  (void)widget.handle(FL_KEYBOARD);
  Fl::e_text = old_text;
  Fl::e_keysym = old_key;
  Fl::e_state = old_state;
  Fl::e_length = old_length;
}

std::string described(Fl_Window &dialog, const std::string_view label) {
  const auto *control = cue_control<Fl_Widget>(dialog, label);
  return expect(control != nullptr, "the dialog has " + std::string(label))
             ? editor::accessibility::accessible_description(*control)
             : std::string();
}

// The device Preview plays on. The editor owns the output, so what happened to
// it is kept here.
struct PreviewDevice {
  std::mutex mutex;
  std::condition_variable changed;
  bool woken{}, is_open{}, destroyed{};
  int opens{};
  std::string_view refuse;
};
std::shared_ptr<PreviewDevice> preview_device;

class PreviewOutput final : public audio::AudioOutput {
public:
  explicit PreviewOutput(std::shared_ptr<PreviewDevice> device) : device_(std::move(device)) {}
  ~PreviewOutput() override {
    const std::scoped_lock lock(device_->mutex);
    device_->destroyed = true;
  }
  void wake() noexcept override {
    const std::scoped_lock lock(device_->mutex);
    device_->woken = true;
    device_->changed.notify_all();
  }
  std::optional<audio::AudioFault> open() noexcept override {
    const std::scoped_lock lock(device_->mutex);
    ++device_->opens;
    if (!device_->refuse.empty()) return audio::AudioFault{device_->refuse};
    device_->is_open = true;
    return std::nullopt;
  }
  audio::AudioEvent wait(const core::Milliseconds timeout) noexcept override {
    std::unique_lock lock(device_->mutex);
    const auto limit = device_->is_open ? std::min(timeout, core::Milliseconds{2}) : timeout;
    device_->changed.wait_for(lock, limit, [&] { return device_->woken; });
    device_->woken = false;
    return device_->is_open ? audio::AudioEvent::ready : audio::AudioEvent::none;
  }
  std::uint32_t sample_rate() const noexcept override { return 48'000; }
  std::optional<audio::AudioSpace> space(const core::TimePoint now) noexcept override {
    return audio::AudioSpace{.frames = frames_, .first = now};
  }
  bool submit() noexcept override { return true; }
  std::string_view fault() const noexcept override { return "audio_device_lost"; }
  void close() noexcept override {
    const std::scoped_lock lock(device_->mutex);
    device_->is_open = false;
  }

private:
  std::shared_ptr<PreviewDevice> device_;
  std::array<float, 96> frames_{};
};

std::unique_ptr<audio::AudioOutput> make_preview_output() {
  return std::make_unique<PreviewOutput>(preview_device);
}

struct FilePick {
  explicit FilePick(std::filesystem::path path) {
    editor::set_native_file_presenter_for_test(
        [this, path = std::move(path)](
            const auto &, const std::string &) -> std::optional<std::filesystem::path> {
          ++asked;
          return path;
        });
  }
  ~FilePick() { editor::set_native_file_presenter_for_test({}); }
  FilePick(const FilePick &) = delete;
  FilePick &operator=(const FilePick &) = delete;
  int asked{};
};

bool run_cue_dialog(editor::EditorApp &app, editor::EditorSession &session,
                    std::vector<ModalScript::Step> steps) {
  const ModalScript script(std::move(steps));
  return editor::edit_sound_cues(app, session, *app.main_window(), 0, make_preview_output);
}

const std::vector<core::CueDefinition> &stored_cues(const editor::EditorSession &session) {
  return session.document().profile().cooldowns.front().cues;
}

void cue_dialog_transactions(editor::EditorApp &app, editor::EditorSession &session) {
  const auto original = session.document().profile();
  const auto name = original.cooldowns.front().name;
  const bool saved = run_cue_dialog(
      app, session,
      {[&](Fl_Window &dialog) {
         expect(std::string_view(dialog.label()) == "Sound cues for " + name + " — LayerE",
                "the caption names the cooldown");
         const auto *offset = cue_control<Fl_Input>(dialog, "O&ffset (ms)");
         const auto *remove = find_button(dialog, "&Remove cue");
         expect(offset && !offset->active() && remove && !remove->active(),
                "no cues starts silent with disabled fields");
         return press_cue_button(dialog, "Add &warning and chime");
       },
       [](Fl_Window &dialog) {
         auto *row = cue_control<Fl_Choice>(dialog, "&Cue");
         auto *offset = cue_control<Fl_Input>(dialog, "O&ffset (ms)");
         if (!expect(row && offset, "cue fields have accessible labels")) return true;
         expect(offset->active() && std::string_view(offset->value()) == "-3000",
                "warning and chime starts with an editable early cue");
         offset->value("-1250");
         row->value(1);
         row->do_callback();
         expect(std::string_view(offset->value()) == "0", "second cue starts at ready");
         return press_cue_button(dialog, "Save cues");
       }});
  const auto edited = session.document().profile();
  const auto &cues = edited.cooldowns.front().cues;
  expect(saved && cues.size() == 2 && cues[0].offset == -1250ms && cues[1].offset == 0ms &&
             cues[0].shape.sound != cues[1].shape.sound,
         "switching rows stages both sounds in one draft");
  expect(!run_cue_dialog(app, session, {[](Fl_Window &dialog) {
                           if (auto *offset = cue_control<Fl_Input>(dialog, "O&ffset (ms)"))
                             offset->value("-2000");
                           return press_cue_button(dialog, "Cancel");
                         }}) &&
             session.document().profile() == edited,
         "Cancel leaves the cue timeline intact");
  expect(session.undo() && session.document().profile() == original,
         "one undo removes the entire cue edit");
}

void cue_lists_only_select(editor::EditorApp &app, editor::EditorSession &session) {
  const FilePick pick{std::filesystem::path{}};
  (void)run_cue_dialog(
      app, session,
      {[](Fl_Window &dialog) { return press_cue_button(dialog, "Add &warning and chime"); },
       [&](Fl_Window &dialog) {
         auto *row = cue_control<Fl_Choice>(dialog, "&Cue");
         auto *sound = cue_control<Fl_Choice>(dialog, "&Sound");
         if (!expect(row && sound, "the dialog has both lists")) return true;
         const int rows = row->size();
         for (const int key : {FL_Down, FL_Down, FL_Down, FL_End, FL_Home, FL_End})
           key_to(*row, key);
         for (const auto *text : {"a", "A"}) key_to(*row, text[0], text);
         expect(row->size() == rows && row->value() == 1,
                "keys on the Cue list move between cues and never add one");
         key_to(*row, FL_Home);
         expect(row->value() == 0, "Home selects the first cue");
         for (int step = 0; step < 6; ++step) key_to(*sound, FL_Down);
         key_to(*sound, FL_End);
         key_to(*sound, 'w', "w");
         expect(sound->value() == static_cast<int>(core::CueSound::noise) && pick.asked == 0,
                "keys on the Sound list stop before a WAV file nobody chose");
         // Access keys reach every action, each with a letter of its own.
         std::set<char> letters;
         const std::function<void(Fl_Group &)> collect = [&](Fl_Group &group) {
           for (int i = 0; i < group.children(); ++i) {
             auto *child = group.child(i);
             if (child->visible() && child->label())
               if (const auto *mark = std::strchr(child->label(), '&'); mark && mark[1])
                 expect(letters
                            .insert(static_cast<char>(
                                std::tolower(static_cast<unsigned char>(mark[1]))))
                            .second,
                        std::string("a unique access key: ") + child->label());
             if (auto *nested = child->as_group(); nested && !dynamic_cast<Fl_Choice *>(child))
               collect(*nested);
           }
         };
         collect(dialog);
         for (const auto *label : {"&Add cue", "Add rising t&one", "Add &warning and chime",
                                   "&Browse for WAV file...", "&Remove cue", "&Preview"})
           expect(find_button(dialog, label) != nullptr, std::string("a button for ") + label);
         return press_cue_button(dialog, "Save cues");
       }});
  expect(stored_cues(session).size() == 2 &&
             stored_cues(session).front().shape.sound == core::CueSound::noise,
         "only the button added cues");
  (void)session.undo();

  // A full cooldown says why it takes no more.
  (void)run_cue_dialog(
      app, session, {[](Fl_Window &dialog) {
        for (std::size_t cue = 1; cue < core::max_cooldown_cues; ++cue)
          (void)press_cue_button(dialog, "&Add cue");
        auto *pair = find_button(dialog, "Add &warning and chime");
        auto *add = find_button(dialog, "&Add cue");
        if (!expect(pair && add, "the add buttons stay in place")) return true;
        expect(!pair->active() && add->active() &&
                   described(dialog, "Add &warning and chime").find("room for 2") !=
                       std::string::npos,
               "two cues do not fit in one place");
        (void)press_cue_button(dialog, "&Add cue");
        expect(!add->active() && described(dialog, "&Add cue") ==
                                     "A cooldown can have 8 cues. Remove one to add another.",
               "a full cooldown turns adding off with the reason");
        return press_cue_button(dialog, "Cancel");
      }});
}

void cue_fields_are_refused_by_name(editor::EditorApp &app, editor::EditorSession &session) {
  const auto refuse = [](const char *label, const char *value) {
    return [=](Fl_Window &dialog) {
      if (auto *field = cue_control<Fl_Input>(dialog, label)) field->value(value);
      return press_cue_button(dialog, "Save cues");
    };
  };
  const auto focused = [](const char *label, const char *good) {
    return [=](Fl_Window &dialog) {
      auto *field = cue_control<Fl_Input>(dialog, label);
      if (!expect(field && Fl::focus() == field, std::string("focus returns to ") + label))
        return true;
      field->value(good);
      return true;
    };
  };
  const bool saved = run_cue_dialog(
      app, session,
      {[](Fl_Window &dialog) { return press_cue_button(dialog, "&Add cue"); },
       refuse("Start pitch (&Hz)", "20"),
       answer("Start pitch (Hz) must be a number from 60 to 8000. Use a point for decimals."),
       focused("Start pitch (&Hz)", "440"), refuse("&Length (ms)", "5"),
       answer("Length (ms) must be a whole number from 20 to 5000, or blank."),
       focused("&Length (ms)", ""), refuse("O&ffset (ms)", "10"),
       answer("Offset (ms) must be a whole number from -600000 to 0."),
       focused("O&ffset (ms)", "0"), refuse("En&d volume (%)", "abc"),
       answer("End volume (%) must be a number from 0 to 100. Use a point for decimals."),
       focused("En&d volume (%)", "50"),
       [](Fl_Window &dialog) { return press_cue_button(dialog, "Save cues"); }});
  expect(saved && stored_cues(session).size() == 1 &&
             stored_cues(session).front().shape.pitch_hz == 440 &&
             stored_cues(session).front().shape.gain_end == 50,
         "corrected fields are saved");
  (void)session.undo();
}

void cue_files_are_chosen_and_kept(editor::EditorApp &app, editor::EditorSession &session) {
  const layerc::test::TempDirectory files("cue-dialog");
  const auto text = files.path() / "notes.wav", wav = files.path() / "sound.wav";
  const core::CueClip clip{48'000, std::vector<std::int16_t>(4'800, 100)};
  const auto bytes = core::encode_cue_wav(clip);
  expect(layerc::test::write_file(text, "no sound") &&
             layerc::test::write_file(wav,
                                      {reinterpret_cast<const char *>(bytes.data()), bytes.size()}),
         "write the picked files");
  std::optional<FilePick> pick;
  pick.emplace(text);
  const bool saved = run_cue_dialog(
      app, session,
      {[](Fl_Window &dialog) { return press_cue_button(dialog, "&Add cue"); },
       [](Fl_Window &dialog) { return press_cue_button(dialog, "&Browse for WAV file..."); },
       answer("Could not use this sound because the file is not a WAV file. Choose a file saved "
              "as WAV."),
       [&](Fl_Window &dialog) {
         const auto *sound = cue_control<Fl_Choice>(dialog, "&Sound");
         expect(sound && sound->value() == 0, "a refused file leaves the sound as it was");
         pick.reset();
         pick.emplace(wav);
         return press_cue_button(dialog, "&Browse for WAV file...");
       },
       [&](Fl_Window &dialog) {
         const auto *sound = cue_control<Fl_Choice>(dialog, "&Sound");
         expect(sound && sound->value() == static_cast<int>(core::CueSound::file) &&
                    pick->asked == 1 && described(dialog, "&Sound") == "WAV file, 100 ms.",
                "the chosen file becomes the sound and says its length");
         return press_cue_button(dialog, "Save cues");
       }});
  expect(saved && stored_cues(session).size() == 1 &&
             stored_cues(session).front().asset == core::sha256(bytes),
         "the cue refers to the chosen file");
  (void)session.undo();

  core::CueDefinition missing;
  missing.shape.sound = core::CueSound::file;
  missing.asset = std::string(64, 'a');
  if (!expect(!session.edit_cues(0, {missing}, {}), "store a cue whose sound is gone")) return;
  expect(run_cue_dialog(app, session, {[](Fl_Window &dialog) {
                          expect(described(dialog, "&Sound") ==
                                     "This cue plays a sine tone instead because the sound file is "
                                     "missing. Browse for a WAV file to replace it.",
                                 "a missing sound says what plays and how to replace it");
                          return press_cue_button(dialog, "Save cues");
                        }}) &&
             stored_cues(session) == std::vector{missing},
         "saving keeps the missing reference as it is");
  (void)session.undo();
}

void cue_unsupported_can_be_removed(editor::EditorApp &app, editor::EditorSession &session) {
  core::CueDefinition unknown;
  unknown.unsupported = core::json::Value(
      core::json::Value::Object{{"sound", core::json::Value(std::string("warble"))}});
  if (!expect(!session.edit_cues(0, {unknown}, {}), "store a cue of a newer LayerC")) return;
  const bool saved = run_cue_dialog(
      app, session, {[](Fl_Window &dialog) {
        const auto *offset = cue_control<Fl_Input>(dialog, "O&ffset (ms)");
        expect(offset && !offset->active() &&
                   described(dialog, "&Cue").starts_with("This cue was made by a newer LayerC"),
               "an unsupported cue stays closed to edits and says why");
        (void)press_cue_button(dialog, "&Remove cue");
        return press_cue_button(dialog, "Save cues");
      }});
  expect(saved && stored_cues(session).empty(), "an unsupported cue can be taken out");
  (void)session.undo();
}

void cue_preview_faults_are_sentences() {
  const auto unknown = editor::cue_preview_error("something_new");
  expect(unknown == "Could not preview the sound because of an unexpected sound problem. Check "
                    "that other programs can play sound, then preview again.",
         "an unknown code still gets a sentence with a fix");
  for (const auto *code : {"audio_access_denied",       "audio_device_failed",
                           "audio_device_in_use",       "audio_device_lost",
                           "audio_device_missing",      "audio_not_streaming",
                           "audio_not_supported",       "audio_output_missing",
                           "audio_service_not_running", "audio_stalled",
                           "audio_thread_failed",       "pipewire_allocation_failed",
                           "pipewire_config_override",  "pipewire_connection_lost",
                           "pipewire_library_missing",  "pipewire_library_unusable",
                           "pipewire_modules_missing",  "pipewire_not_built",
                           "pipewire_not_running",      "pipewire_start_failed",
                           "pipewire_stream_lost",      "pipewire_version_requires_1_0",
                           "sound_cues_not_built"}) {
    const auto text = editor::cue_preview_error(code);
    expect(text != unknown && text.starts_with("Could not preview the sound because ") &&
               text.ends_with(", then preview again.") && text.find(code) == std::string::npos,
           std::string("a sentence for ") + code);
  }
}

// Only the audio thread can end this wait: no timer of the test runs meanwhile.
void cue_preview_fault_wakes_the_dialog(editor::EditorApp &app, editor::EditorSession &session) {
  preview_device = std::make_shared<PreviewDevice>();
  preview_device->refuse = "audio_device_missing";
  struct Watch {
    Fl_Window *dialog{};
    std::string text;
    bool late{};
    static void start(void *data) {
      auto &self = *static_cast<Watch *>(data);
      self.dialog = Fl::modal();
      if (!expect(self.dialog != nullptr, "the dialog is open")) return;
      Fl::add_timeout(5.0, stop, data);
      (void)press_cue_button(*self.dialog, "&Add cue");
      (void)press_cue_button(*self.dialog, "&Preview");
    }
    static void stop(void *data) {
      auto &self = *static_cast<Watch *>(data);
      self.late = true;
      while (auto *modal = Fl::modal()) modal->hide();
    }
    // Runs whenever the loop turns, so it adds no wake before the message.
    static void check(void *data) {
      auto &self = *static_cast<Watch *>(data);
      auto *modal = Fl::modal();
      if (!self.dialog || !modal || modal == self.dialog || !modal->shown()) return;
      self.text = prompt_text(*modal);
      modal->hide();
      self.dialog->hide();
      // The message was seen. A check runs before the loop sleeps, so wake it to
      // notice that both windows are gone.
      Fl::awake();
    }
  } watch;
  Fl::add_timeout(0.01, Watch::start, &watch);
  Fl::add_check(Watch::check, &watch);
  (void)editor::edit_sound_cues(app, session, *app.main_window(), 0, make_preview_output);
  Fl::remove_check(Watch::check, &watch);
  Fl::remove_timeout(Watch::start, &watch);
  Fl::remove_timeout(Watch::stop, &watch);
  expect(!watch.late && watch.text == editor::cue_preview_error("audio_device_missing"),
         "a fault on the audio thread is shown without another event: " + watch.text);
  preview_device.reset();
}

void cue_preview_stops_with_the_dialog(editor::EditorApp &app, editor::EditorSession &session) {
  const auto device = preview_device = std::make_shared<PreviewDevice>();
  (void)run_cue_dialog(app, session,
                       {[](Fl_Window &dialog) { return press_cue_button(dialog, "&Add cue"); },
                        [](Fl_Window &dialog) { return press_cue_button(dialog, "&Preview"); },
                        [&](Fl_Window &dialog) {
                          {
                            const std::scoped_lock lock(device->mutex);
                            if (!device->is_open) return false;
                          }
                          return press_cue_button(dialog, "Cancel");
                        }});
  const std::scoped_lock lock(device->mutex);
  expect(device->opens == 1 && !device->is_open && device->destroyed,
         "closing the dialog stops the preview and releases the device");
  preview_device.reset();
}

void damaged_sound_settings_are_repaired_on_request(editor::EditorApp &app) {
  const platform::CueAudioSettingsRead damaged{
      .value = {}, .fault = "the stored sound volume is not between 0 and 100"};
  const std::string text =
      "Could not use the saved sound settings because the stored sound volume is not between 0 and "
      "100. LayerC plays sound cues at 70 % instead. Repair settings saves these values, and "
      "nothing changes until you choose it.";
  int stores = 0;
  bool works = true;
  const auto store = [&](const platform::CueAudioSettings &settings) {
    ++stores;
    expect(settings == damaged.value, "a repair saves the values in use");
    return works;
  };
  auto &owner = *app.main_window();
  expect(editor::usable_cue_audio_settings(owner, {.value = {30, true}, .fault = {}}, store) ==
             platform::CueAudioSettings{30, true},
         "good settings need no question");
  {
    const ModalScript script({answer(text, "Cancel")});
    expect(!editor::usable_cue_audio_settings(owner, damaged, store) && stores == 0,
           "declining writes nothing");
  }
  {
    const ModalScript script({answer(text, "Repair settings")});
    expect(editor::usable_cue_audio_settings(owner, damaged, store) == damaged.value && stores == 1,
           "a repair is written once and used");
  }
  works = false;
  const ModalScript script(
      {answer(text, "Repair settings"),
       answer("Could not repair the sound settings because they could not be saved. Check that you "
              "can change your LayerC settings, then try again.")});
  expect(!editor::usable_cue_audio_settings(owner, damaged, store),
         "a repair that fails is not used");
}

void cue_dialog_cases(editor::EditorSession &session) {
  editor::EditorApp app;
  app.build();
  cue_dialog_transactions(app, session);
  cue_lists_only_select(app, session);
  cue_fields_are_refused_by_name(app, session);
  cue_files_are_chosen_and_kept(app, session);
  cue_unsupported_can_be_removed(app, session);
  cue_preview_faults_are_sentences();
  cue_preview_fault_wakes_the_dialog(app, session);
  cue_preview_stops_with_the_dialog(app, session);
  damaged_sound_settings_are_repaired_on_request(app);
}
} // namespace
