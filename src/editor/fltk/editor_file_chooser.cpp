#include "editor_file_chooser.hpp"

#include "layerc/platform/text.hpp"
#include "platform/editor_options.hpp"
#include "platform/services.hpp"

#include <FL/Fl_Native_File_Chooser.H>

#include <utility>

#ifdef _WIN32
#include "accessible_widgets.hpp"
#include "appearance_window.hpp"
#include "editor_app.hpp"
#include "editor_style.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/layout.hpp"
#include "platform/window_chrome.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Input.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <array>
#include <memory>
#include <string_view>
#include <variant>
#endif

namespace layerc::editor {
namespace {

NativeFilePresenter native_presenter;
FilePromptObserver prompt_observer;

std::string *remembered_directory(const EditorFileRequest::DirectoryMemory memory) {
  static std::string profiles, traces;
  switch (memory) {
  case EditorFileRequest::DirectoryMemory::profiles: return &profiles;
  case EditorFileRequest::DirectoryMemory::traces: return &traces;
  default: return nullptr;
  }
}

std::optional<std::filesystem::path> present_native_file(const EditorFileRequest &request,
                                                         const std::string &directory) {
  const bool save = request.mode == EditorFileRequest::Mode::save;
  Fl_Native_File_Chooser chooser(save ? Fl_Native_File_Chooser::BROWSE_SAVE_FILE
                                     : Fl_Native_File_Chooser::BROWSE_FILE);
  chooser.title(request.title.c_str());
  if (!directory.empty()) chooser.directory(directory.c_str());
  if (request.extensions.size() != 0) {
    auto filter = request.filter_name + "\t*.";
    const bool multiple = request.extensions.size() > 1;
    if (multiple) filter += '{';
    for (auto it = request.extensions.begin(); it != request.extensions.end(); ++it) {
      if (it != request.extensions.begin()) filter += ',';
      filter += *it;
    }
    if (multiple) filter += '}';
    chooser.filter(filter.c_str());
  }
  if (save) chooser.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM);
  if (chooser.show() != 0 || !chooser.filename() || !*chooser.filename()) return std::nullopt;
  return platform::path_from_utf8(chooser.filename());
}

#ifdef _WIN32
constexpr auto capture_notice =
    "Screenshots, screen sharing and Magnifier can see the Windows file dialog, including its folders "
    "and file names; the editor cannot hide it. Type the file's full path here, or open the file dialog anyway.";
constexpr auto capture_refusal =
    "Could not hide this window from screen capture, so typing a path is off. Open the file dialog anyway, or cancel.";
constexpr auto replace_question = "That file already exists. Replace it?";
constexpr auto drive_error =
    "Could not use that path: typed paths start with a drive letter, like C:\\. Use Open file dialog... for other locations.";
constexpr auto name_error =
    "Could not use that path: Windows does not allow that file name. Type a full path with a valid file name.";
constexpr auto extension_error =
    "Could not use that path: the file extension is not supported. Type a file name for this file type.";
constexpr auto file_error =
    "Could not use that path: no file is there. Type the full path to an existing file.";
constexpr auto parent_error =
    "Could not use that path: the parent folder does not exist or is unavailable. Type a path in an existing folder.";
constexpr auto target_error =
    "Could not use that path: the destination is not an available file. Type a path to a file, not a folder.";
constexpr std::array reason_texts{capture_refusal, replace_question, drive_error, name_error,
                                  extension_error, file_error, parent_error, target_error};

std::string_view trim_blanks(std::string_view text) {
  const auto first = text.find_first_not_of(" \t");
  if (first == text.npos) return {};
  return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

char ascii_lower(const char value) {
  return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

bool ascii_matches(const std::string_view left, const std::string_view right) {
  return std::ranges::equal(left, right, {}, ascii_lower, ascii_lower);
}

bool reserved_device(const std::string_view component) {
  const auto name = trim_blanks(component.substr(0, component.find('.')));
  constexpr std::array devices{"CON", "PRN", "AUX", "NUL"};
  if (std::ranges::any_of(devices, [&](const auto *device) { return ascii_matches(name, device); }))
    return true;
  return name.size() == 4 && name[3] >= '1' && name[3] <= '9' &&
         (ascii_matches(name.substr(0, 3), "COM") || ascii_matches(name.substr(0, 3), "LPT"));
}

struct TypedPath {
  std::filesystem::path path;
  bool replace{};
};

std::variant<TypedPath, const char *> typed_path(const EditorFileRequest &request,
                                                std::string_view input) {
  input = trim_blanks(input);
  if (input.size() >= 2 && input.front() == '"' && input.back() == '"') {
    input.remove_prefix(1);
    input.remove_suffix(1);
  }
  if (input.size() < 3 || ascii_lower(input[0]) < 'a' || ascii_lower(input[0]) > 'z' ||
      input[1] != ':' || (input[2] != '\\' && input[2] != '/'))
    return drive_error;

  auto rest = input.substr(3);
  while (!rest.empty()) {
    const auto next = rest.find_first_of("\\/");
    const auto component = rest.substr(0, next);
    if (!component.empty() &&
        (component.back() == '.' || component.back() == ' ' || reserved_device(component) ||
         component.find_first_of(":*?\"<>|") != component.npos ||
         std::ranges::any_of(component, [](const char c) { return static_cast<unsigned char>(c) < 32; })))
      return name_error;
    if (next == rest.npos) break;
    rest.remove_prefix(next + 1);
  }
  auto path = platform::path_from_utf8(input);
  if (!path) return name_error;

  const bool save = request.mode == EditorFileRequest::Mode::save;
  std::error_code ec;
  if (path->has_filename() && request.extensions.size() != 0) {
    const auto extension = platform::path_to_utf8(path->extension());
    if (!extension) return name_error;
    if (extension->empty()) {
      // A directory is never an extensionless file name to complete.
      if (std::filesystem::is_directory(*path, ec)) return save ? target_error : file_error;
      *path += ".";
      *path += *request.extensions.begin();
    } else if (!std::ranges::any_of(request.extensions, [&](const auto &allowed) {
                 return ascii_matches(std::string_view(*extension).substr(1), allowed);
               })) {
      return extension_error;
    }
  }

  if (!save) {
    if (!std::filesystem::is_regular_file(*path, ec)) return file_error;
    return TypedPath{std::move(*path)};
  }
  if (!path->has_filename() || !std::filesystem::is_directory(path->parent_path(), ec))
    return !path->has_filename() ? target_error : parent_error;
  const auto status = std::filesystem::status(*path, ec);
  if (status.type() == std::filesystem::file_type::not_found)
    return TypedPath{std::move(*path)};
  if (ec || !std::filesystem::is_regular_file(status)) return target_error;
  return TypedPath{std::move(*path), true};
}

int measured_width(const char *text) {
  int width = 0, height = 0;
  const auto saved = fl_draw_shortcut;
  fl_draw_shortcut = 2;
  fl_measure(text, width, height, 0);
  fl_draw_shortcut = saved;
  return width;
}

int longest_word(const char *text) {
  int widest{};
  std::string_view rest = text;
  while (!rest.empty()) {
    const auto space = rest.find(' ');
    const std::string word(rest.substr(0, space));
    int width{};
    int height{};
    fl_measure(word.c_str(), width, height);
    widest = std::max(widest, width);
    if (space == std::string_view::npos) break;
    rest.remove_prefix(space + 1);
  }
  return widest;
}

std::string action_label(const std::string &label) { return '&' + label; }

// Wrapped text drawn at exactly the width the layout measured. A plain
// Fl_Box insets a left-aligned label by 3 px on each side, so text measured
// at the box width would wrap one line later than it draws (the kit's form
// hints draw the same way).
class WrappedText final : public Fl_Box {
public:
  using Fl_Box::Fl_Box;

private:
  void draw() override {
    draw_box();
    draw_label(x(), y(), w(), h());
  }
};

class FilePathDialog final : public kit::DialogWindow {
  class Content final : public Fl_Group, public kit::DialogContent {
  public:
    Content() : Fl_Group(0, 0, 0, 0) {
      fl_font(FL_HELVETICA, kit::body());
      const int control = kit::metric(kit::Metric::control_height);
      notice_ = new EditorStatusMark(0, 0, 0, 0);
      notice_->kind(StatusKind::warning);
      message_ = new WrappedText(0, 0, 0, 0, capture_notice);
      message_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
      input_ = new EditorField<Fl_Input>(0, 0, 0, control, "&File path");
      input_->shortcut_label(1);
      mark_ = new EditorStatusMark(0, 0, 0, 0);
      reason_ = new WrappedText(0, 0, 0, 0);
      reason_->align(FL_ALIGN_INSIDE | FL_ALIGN_TOP_LEFT | FL_ALIGN_WRAP);
      end();
    }

    [[nodiscard]] Fl_Group &group() override { return *this; }

    [[nodiscard]] int minimum_width() const override {
      fl_font(FL_HELVETICA, kit::body());
      const int gap = kit::metric(kit::Metric::gap_dialog);
      const int indent = kit::metric(kit::Metric::status_glyph) + gap;
      int widest = indent + longest_word(capture_notice);
      for (const auto *text : reason_texts)
        widest = std::max(widest, indent + longest_word(text));
      widest = std::max(widest, kit::button_width("&Replace") + gap +
                                     kit::button_width("Open file &dialog...") + gap +
                                     kit::button_width("&Cancel"));
      widest = std::max(widest, measured_width("&File path") + gap + kit::scaled(160));
      return widest;
    }

    [[nodiscard]] int natural_width() const override { return kit::scaled(560); }

    [[nodiscard]] int height_for(const int width) const override {
      return place(0, 0, width, false);
    }

    void resize(const int x, const int y, const int w, const int h) override {
      Fl_Group::resize(x, y, w, h);
      (void)place(x, y, w, true);
    }

    EditorStatusMark *notice_{};
    EditorStatusMark *mark_{};
    Fl_Box *message_{};
    Fl_Box *reason_{};
    EditorField<Fl_Input> *input_{};

  private:
    [[nodiscard]] int place(const int x, const int y, const int w, const bool apply) const {
      fl_font(FL_HELVETICA, kit::body());
      const int gap = kit::metric(kit::Metric::gap_dialog);
      const int control = kit::metric(kit::Metric::control_height);
      const int glyph = kit::metric(kit::Metric::status_glyph);
      const int indent = glyph + gap;
      const int text_w = w - indent;
      // Measure with exactly the font, size and width the WrappedText boxes
      // draw with; kit::wrapped_height forces FL_NORMAL_SIZE instead.
      message_->labelsize(kit::body());
      reason_->labelsize(kit::body());
      const auto wrapped = [](const Fl_Box &box, const char *text, int width) {
        fl_font(box.labelfont(), box.labelsize());
        const int inset = box.box() ? Fl::box_dx(box.box()) : 0;
        int measure_w = std::max(1, width - 2 * inset);
        int measure_h = 0;
        fl_measure(text, measure_w, measure_h, 0);
        return measure_h;
      };
      const auto put = [apply](Fl_Widget *widget, const int px, const int py, const int pw,
                               const int ph) {
        if (apply) widget->resize(px, py, pw, ph);
      };
      int cy = y;
      const int notice_h = wrapped(*message_, capture_notice, text_w);
      put(notice_, x, cy, glyph, notice_h);
      put(message_, x + indent, cy, text_w, notice_h);
      cy += notice_h + gap;
      const int label_w = measured_width("&File path");
      put(input_, x + label_w + gap, cy, w - label_w - gap, control);
      cy += control + gap;
      int reason_h = glyph;
      for (const auto *text : reason_texts)
        reason_h = std::max(reason_h, wrapped(*reason_, text, text_w));
      put(mark_, x, cy, glyph, reason_h);
      put(reason_, x + indent, cy, text_w, reason_h);
      cy += reason_h;
      return cy - y;
    }
  };

public:
  FilePathDialog(const EditorFileRequest &request, EditorAccessibility *accessibility)
      : kit::DialogWindow(1, 1, request.title.c_str()), request_(request),
        accessibility_(accessibility), action_label_(action_label(request.action)) {
    begin();
    content_ = new Content;
    input_ = content_->input_;
    message_ = content_->message_;
    reason_ = content_->reason_;
    mark_ = content_->mark_;
    accessibility::describe_with(*input_, *message_);
    auto &buttons = *new kit::ButtonRow;
    const int control = kit::metric(kit::Metric::control_height);
    primary_ = new Fl_Button(0, 0, 0, control, action_label_.c_str());
    primary_button(*primary_);
    primary_->callback(
        [](Fl_Widget *, void *self) { static_cast<FilePathDialog *>(self)->submit(); }, this);
    alternative_ = new Fl_Button(0, 0, 0, control, "Open file &dialog...");
    alternative_->shortcut(FL_ALT | 'd');
    alternative_->callback(
        [](Fl_Widget *, void *self) { static_cast<FilePathDialog *>(self)->alternate(); }, this);
    cancel_ = new Fl_Button(0, 0, 0, control, "&Cancel");
    cancel_->callback([](Fl_Widget *, void *self) { static_cast<FilePathDialog *>(self)->hide(); }, this);
    // Request action (primary) · Open file dialog... · Cancel, right-aligned
    // in that order (DesignSystem.md, FilePathDialog).
    buttons.action(*primary_);
    buttons.action(*alternative_);
    buttons.action(*cancel_);
    buttons.end();
    dialog_actions(*primary_, *cancel_);
    input_->deactivate();
    primary_->deactivate();
    callback([](Fl_Widget *, void *self) { static_cast<FilePathDialog *>(self)->hide(); }, this);
    end();
    set_modal();
    auto &owner = *request.app.main_window();
    screen_num(owner.screen_num());
    position(owner.x(), owner.y());
    frame_ = std::make_unique<kit::DialogFrame>(*this, *content_, buttons, 560, 0,
                                                kit::DialogSizing::fixed);
    position(owner.x() + (owner.w() - w()) / 2, owner.y() + (owner.h() - h()) / 2);
    frame_->place();
    apply_editor_window_appearance(*this);
  }

  void run() {
    auto &owner = *request_.app.main_window();
    if (owner.shown()) Fl::first_window(&owner);
    apply_editor_appearance(request_.app.appearance(), *this, nullptr, nullptr);
    show();
    frame_->refit();
    // Nothing private is in the prompt until the user types. Verify capture
    // exclusion synchronously after show(), before control returns to
    // Fl::wait and before any key or drop can reach the input.
    if (verify_editor_window_capture(*this)) {
      input_->activate();
      primary_->activate();
      input_->take_focus();
    } else {
      reason(capture_refusal, StatusKind::warning);
      accessibility::describe_with(*input_, *reason_);
      accessibility::describe_with_tooltip(*primary_, capture_refusal);
      cancel_->take_focus();
    }
    observe(FilePromptStage::shown_and_verified);
    while (shown()) Fl::wait();
  }

  std::optional<std::filesystem::path> path;
  bool consent{};

private:
  int handle(const int event) override {
    if (event == FL_SHORTCUT && input_->active() && input_->test_shortcut())
      return input_->take_focus();
    return kit::DialogWindow::handle(event);
  }

  void draw() override {
    ++draw_count_;
    kit::DialogWindow::draw();
  }

  void observe(const FilePromptStage stage) {
    if (prompt_observer)
      prompt_observer({*this, *input_, *primary_, *alternative_, *cancel_,
                       *message_, *reason_, draw_count_}, stage);
  }

  void reason(const char *text, const StatusKind kind) {
    reason_->copy_label(text);
    reason_->redraw();
    mark_->kind(kind);
  }

  void submit() {
    if (!primary_->active()) return;
    if (replacement_) {
      path = std::move(replacement_);
      hide();
      return;
    }
    auto result = typed_path(request_, std::string_view(input_->value(), static_cast<std::size_t>(input_->size())));
    if (const auto *error = std::get_if<const char *>(&result)) {
      reason(*error, StatusKind::failure);
      if (accessibility_) accessibility_->announce(reason_, *error);
      input_->take_focus();
      observe(FilePromptStage::error);
      return;
    }
    auto &accepted = std::get<TypedPath>(result);
    if (!accepted.replace) {
      path = std::move(accepted.path);
      hide();
      return;
    }
    replacement_ = std::move(accepted.path);
    input_->deactivate();
    primary_->copy_label("&Replace");
    alternative_->copy_label("&Back");
    alternative_->shortcut(0);
    reason(replace_question, StatusKind::warning);
    if (accessibility_) accessibility_->announce(reason_, replace_question);
    primary_->take_focus();
    observe(FilePromptStage::confirm_replace);
  }

  void alternate() {
    if (replacement_) {
      replacement_.reset();
      primary_->copy_label(action_label_.c_str());
      alternative_->copy_label("Open file &dialog...");
      alternative_->shortcut(FL_ALT | 'd');
      reason(nullptr, StatusKind::none);
      input_->activate();
      input_->take_focus();
      return;
    }
    consent = true;
    hide();
  }

  const EditorFileRequest &request_;
  EditorAccessibility *accessibility_;
  const std::string action_label_;
  std::optional<std::filesystem::path> replacement_;
  Fl_Input *input_{};
  Fl_Box *message_{}, *reason_{};
  EditorStatusMark *mark_{};
  Fl_Button *primary_{}, *alternative_{}, *cancel_{};
  Content *content_{};
  std::unique_ptr<kit::DialogFrame> frame_;
  unsigned draw_count_{};
};
#endif

} // namespace

std::optional<std::filesystem::path> choose_editor_file(const EditorFileRequest &request) {
  std::optional<std::filesystem::path> chosen;
  if (editor_capture_exclusion_requested()) {
#ifdef _WIN32
    FilePathDialog prompt(request, request.app.accessibility.get());
    prompt.run();
    chosen = std::move(prompt.path);
    if (!chosen && !prompt.consent) return std::nullopt;
#else
    return std::nullopt;
#endif
  }
  auto *remembered = remembered_directory(request.memory);
  if (!chosen) {
    const auto directory = !remembered ? std::string{} :
        remembered->empty() ? file_chooser_start_directory() : *remembered;
    chosen = native_presenter ? native_presenter(request, directory) : present_native_file(request, directory);
  }
  if (chosen && remembered) *remembered = platform::path_to_utf8(chosen->parent_path()).value_or("");
  return chosen;
}

void set_native_file_presenter_for_test(NativeFilePresenter presenter) {
  native_presenter = std::move(presenter);
}

void set_file_prompt_observer_for_test(FilePromptObserver observer) {
  prompt_observer = std::move(observer);
}

} // namespace layerc::editor
