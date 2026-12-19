#include "a11y/fltk_tree.hpp"
#include "binding_capture.hpp"
#include "editor_popup.hpp"
#include "editor_style.hpp"
#include "kit/access_keys.hpp"
#include "kit/dialog_keys.hpp"
#include "kit/menus.hpp"
#include "kit/metrics.hpp"
#include "linux_editor_test_access.hpp"
#include "editor_test_environment.hpp"
#ifdef _WIN32
#include "a11y/uia/context.hpp"
#include <FL/platform.H>
#endif

#include <FL/Fl_Box.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

namespace {
namespace editor = layerc::editor;
namespace kit = editor::kit;
namespace a11y = editor::a11y;
using kit::AccessKeyCues;
using layerc::test::expect;
using AppAccess = editor::EditorAppTestAccess;

void key(Fl_Window &window, int symbol, int modifiers = 0, int event = FL_KEYDOWN) {
  const auto old_event = Fl::e_number, old_key = Fl::e_keysym, original = Fl::e_original_keysym,
             length = Fl::e_length;
  const auto state = Fl::e_state;
  auto *const text = Fl::e_text;
  char input[]{symbol >= 0x20 && symbol <= 0x7e ? static_cast<char>(symbol) : '\0', '\0'};
  Fl::e_keysym = Fl::e_original_keysym = symbol;
  Fl::e_state = modifiers;
  Fl::e_text = input;
  Fl::e_length = input[0] ? 1 : 0;
  (void)Fl::handle(event, &window);
  Fl::e_number = old_event;
  Fl::e_keysym = old_key;
  Fl::e_original_keysym = original;
  Fl::e_length = length;
  Fl::e_state = state;
  Fl::e_text = text;
}

void click_strip_end(Fl_Window &window) {
  const auto old_event = Fl::e_number, old_key = Fl::e_keysym;
  const auto old_x = Fl::e_x, old_y = Fl::e_y, root_x = Fl::e_x_root, root_y = Fl::e_y_root;
  const auto state = Fl::e_state;
  Fl::e_keysym = FL_Button + FL_LEFT_MOUSE;
  Fl::e_x = window.w() - 2;
  Fl::e_y = 2;
  Fl::e_x_root = window.x_root() + Fl::e_x;
  Fl::e_y_root = window.y_root() + Fl::e_y;
  Fl::e_state = FL_ALT | FL_BUTTON1;
  (void)Fl::handle(FL_PUSH, &window);
  Fl::e_state = FL_ALT;
  (void)Fl::handle(FL_RELEASE, &window);
  Fl::e_number = old_event;
  Fl::e_keysym = old_key;
  Fl::e_x = old_x; Fl::e_y = old_y;
  Fl::e_x_root = root_x; Fl::e_y_root = root_y;
  Fl::e_state = state;
}

std::filesystem::path captures() {
#ifdef _WIN32
  const auto size = GetEnvironmentVariableW(L"LAYERC_TEST_D2_CAPTURES", nullptr, 0);
  if (!size) return {};
  std::wstring value(size, L'\0');
  const auto copied = GetEnvironmentVariableW(L"LAYERC_TEST_D2_CAPTURES", value.data(), size);
  if (!copied || copied >= size) return {};
  value.resize(copied);
  return value;
#else
  const auto *value = std::getenv("LAYERC_TEST_D2_CAPTURES");
  return value ? std::filesystem::path(value) : std::filesystem::path{};
#endif
}

struct Pixels {
  std::unique_ptr<Fl_RGB_Image> image;
  bool valid() const { return image && image->d() == 3 && image->data_w() > 0 && image->data_h() > 0; }
  int stride() const { return image->ld() ? image->ld() : 3 * image->data_w(); }
  std::uint32_t at(int x, int y) const {
    const auto *p = image->array + y * stride() + x * 3;
    return (static_cast<std::uint32_t>(p[0]) << 16U) | (static_cast<std::uint32_t>(p[1]) << 8U) | p[2];
  }
  std::optional<std::pair<int, int>> difference(const Pixels &other) const {
    if (!valid() || !other.valid() || image->data_w() != other.image->data_w() ||
        image->data_h() != other.image->data_h()) return {};
    for (int y = 0; y < image->data_h(); ++y)
      for (int x = 0; x < image->data_w(); ++x)
        if (at(x, y) != other.at(x, y)) return std::pair{x, y};
    return {};
  }
  void save(const std::filesystem::path &dir, const char *name, const char *sample, int x, int y) const {
    if (dir.empty() || !valid()) return;
    std::ofstream ppm(dir / (std::string(name) + ".ppm"), std::ios::binary);
    ppm << "P6\n" << image->data_w() << ' ' << image->data_h() << "\n255\n";
    for (int y0 = 0; y0 < image->data_h(); ++y0)
      ppm.write(image->data()[0] + y0 * stride(), 3 * image->data_w());
    std::ofstream rgb(dir / (std::string(name) + ".samples"));
    rgb << sample << '@' << x << ',' << y << "=#" << std::uppercase << std::hex
        << std::setfill('0') << std::setw(6) << at(x, y) << '\n';
    expect(ppm && rgb, "save D2 offscreen probe and RGB sample");
  }
};

Pixels capture(Fl_Widget &widget, Fl_Window &window) {
  window.make_current();
  Fl_Image_Surface surface(widget.w(), widget.h());
  surface.draw(&widget);
  return {std::unique_ptr<Fl_RGB_Image>(surface.image())};
}

Pixels capture_menu_row(Fl_Window &window) {
  const int edge = kit::metric(kit::Metric::outline);
  const int width = window.w(), height = kit::metric(kit::Metric::menu_item) + 2 * edge;
  Fl_Image_Surface surface(width, height);
  Fl_Surface_Device::push_current(&surface);
  const auto ink = kit::menu_ink(editor::EditorRole::toolbar);
  kit::paint_menu_frame({0, 0, width, height}, ink);
  kit::paint_menu_row({edge, edge, width - 2 * edge, height - 2 * edge}, ink,
                     {"&Name", FL_HELVETICA, static_cast<Fl_Fontsize>(kit::body()), &window}, {});
  Fl_Surface_Device::pop_current();
  return {std::unique_ptr<Fl_RGB_Image>(surface.image())};
}

void cue_rendering(const std::filesystem::path &dir) {
  const int margin = kit::metric(kit::Metric::margin);
  const int height = kit::metric(kit::Metric::control_height);
  kit::DialogWindow dialog(180, height + 2 * margin, "Cue probe");
  Fl_Box field(margin, margin, 180 - 2 * margin, height, "&Name");
  field.align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  field.shortcut_label(1);
  dialog.end();
  dialog.show();
  Fl::check();
  kit::set_access_key_cue_query_for_test(+[]() noexcept { return false; });
  kit::reset_access_key_cues(dialog);
  const auto before = capture(dialog, dialog);
  const auto row_before = capture_menu_row(dialog);
  field.label("Name");
  const auto plain = capture(dialog, dialog);
  field.label("&Name");
  key(dialog, FL_Alt_L, FL_ALT);
  const auto shown = capture(dialog, dialog);
  const auto row_shown = capture_menu_row(dialog);
  const auto underline = shown.difference(plain);
  expect(kit::access_key_cues(&dialog) == AccessKeyCues::shown && underline.has_value(),
         "Alt shows the field-label underline");
#ifdef _WIN32
  expect(before.valid() && plain.valid() && !before.difference(plain),
         "Windows hidden cue draws the label without underline or ampersand");
  expect(row_shown.difference(row_before).has_value(), "Windows menu rows obey cue visibility too");
#else
  expect(before.valid() && row_before.valid() && row_shown.valid() &&
             !before.difference(shown) && !row_before.difference(row_shown),
         "Linux labels and menu rows always show their cues");
#endif
  if (underline) {
    const auto [x, y] = *underline;
    before.save(dir, "dialog-before", "underline", x, y);
    shown.save(dir, "dialog-shown", "underline", x, y);
  }
  (void)Fl::handle(FL_UNFOCUS, &dialog);
#ifdef _WIN32
  expect(kit::access_key_cues(&dialog) == AccessKeyCues::hidden && !capture(dialog, dialog).difference(plain),
         "window deactivation resets Windows cues and their pixels");
#endif
  kit::set_access_key_cue_query_for_test(+[]() noexcept { return true; });
  const auto always = capture(dialog, dialog);
  expect(kit::access_key_cues(&dialog) == AccessKeyCues::shown && always.valid() && !always.difference(shown),
         "always-show setting draws the cue even after deactivation");
  kit::set_access_key_cue_query_for_test(nullptr);
  dialog.hide();
}

struct PopupCheck {
  Fl_Menu_ *bar{};
  int title{-1};
  bool seen{};
  a11y::FltkTree *tree{}; // context probes also inspect the snapshot
  bool parent_ok{}, child_ok{};
  a11y::NodeId parent_id{}, child_id{}; // stale check after Escape; ids only
  static void inspect(void *data) {
    auto &probe = *static_cast<PopupCheck *>(data);
    auto *const owner = editor::popup_owner();
    auto *const grab = Fl::grab();
    probe.seen = owner && grab && (probe.bar ? owner == probe.bar && a11y::popup_expanded(*owner, probe.title)
                                          : dynamic_cast<Fl_Menu_Button *>(owner) != nullptr);
    if (!probe.bar && owner && probe.tree) {
      const auto snapshot = probe.tree->snapshot();
      const a11y::Node *parent{};
      const a11y::Node *child{};
      const a11y::Node *window_node{};
      std::optional<a11y::Target> parent_target;
      int child_index{-1};
      auto *document = owner->top_window();
      for (const auto &[id, node] : snapshot.nodes) {
        const auto target = probe.tree->target(id);
        if (!target) continue;
        if (document && target->widget == document &&
            target->kind == a11y::TargetKind::widget)
          window_node = &node;
        if (target->widget != owner) continue;
        if (target->kind == a11y::TargetKind::widget) {
          parent = &node;
          parent_target = target;
        } else if (target->kind == a11y::TargetKind::menu_item && !child) {
          child = &node;
          child_index = target->index;
        }
      }
      probe.parent_id = parent ? parent->id : a11y::no_node;
      probe.child_id = child ? child->id : a11y::no_node;
      // local_bounds are document-logical; snapshot bounds are physical
      // screen pixels (window origin + rounded scaled local values).
      a11y::Bounds local{};
      bool has_local{};
      if (parent_target)
        if (const auto bounds = a11y::local_bounds(*parent_target)) {
          local = *bounds;
          has_local = true;
        }
      const double scale = document ? Fl::screen_scale(document->screen_num()) : 0;
      const auto scaled = [scale](const double value) { return std::round(value * scale); };
      bool logical{};
      bool scaled_ok{};
      if (has_local && parent && grab && document) {
        logical = local.left == grab->x_root() - document->x_root() &&
                  local.top == grab->y_root() - document->y_root() &&
                  local.width == grab->w() && local.height == grab->h();
        scaled_ok = window_node &&
                    parent->bounds.left == window_node->bounds.left + scaled(local.left) &&
                    parent->bounds.top == window_node->bounds.top + scaled(local.top) &&
                    parent->bounds.width == scaled(local.width) &&
                    parent->bounds.height == scaled(local.height);
      }
      probe.parent_ok = parent && parent_target && window_node &&
                        parent->name == "Context menu" && parent->states.showing &&
                        parent->bounds.width > 0 && parent->bounds.height > 0 && logical &&
                        scaled_ok;
      probe.child_ok = child && parent && child->states.showing && child->bounds.width > 0 &&
                       child->bounds.height > 0 && child->parent == parent->id &&
                       child->bounds.left >= parent->bounds.left - 1 &&
                       child->bounds.top >= parent->bounds.top - 1 &&
                       child->bounds.left + child->bounds.width <=
                           parent->bounds.left + parent->bounds.width + 1 &&
                       child->bounds.top + child->bounds.height <=
                           parent->bounds.top + parent->bounds.height + 1 &&
                       child_index >= 0 &&
                       child->states.disabled == !owner->menu()[child_index].active();
      probe.seen = probe.seen && probe.parent_ok && probe.child_ok;
    }
    if (grab) key(*grab, FL_Escape);
  }
  void open(Fl_Window &window, int symbol, int modifiers = 0) {
    Fl::add_timeout(0.0, inspect, this);
    key(window, symbol, modifiers);
    Fl::remove_timeout(inspect, this);
    if (tree && (parent_id != a11y::no_node || child_id != a11y::no_node)) {
      const auto snapshot = tree->snapshot();
      expect(!tree->target(parent_id) && !tree->target(child_id) &&
                 !snapshot.nodes.count(parent_id) && !snapshot.nodes.count(child_id),
             "no stale context-popup nodes or actions remain after Escape");
    }
  }
};

const a11y::Node *menu_node(const a11y::Snapshot &snapshot, const a11y::FltkTree &tree,
                            Fl_Menu_ &menu, int index) {
  for (const auto &[id, node] : snapshot.nodes) {
    const auto target = tree.target(id);
    if (target && target->widget == &menu && target->kind == a11y::TargetKind::menu_item &&
        target->index == index) return &node;
  }
  return nullptr;
}

#ifdef _WIN32
bool uia_text(IRawElementProviderSimple &provider, PROPERTYID property, std::wstring_view expected) {
  VARIANT value{};
  const HRESULT result = provider.GetPropertyValue(property, &value);
  const bool matches = SUCCEEDED(result) && value.vt == VT_BSTR && value.bstrVal &&
      std::wstring_view(value.bstrVal, SysStringLen(value.bstrVal)) == expected;
  VariantClear(&value);
  return matches;
}
#endif

void menu_keybindings(Fl_Window &window, editor::EditorMenuBar &bar, a11y::FltkTree &tree,
                      int first, int nested) {
  const auto snapshot = tree.snapshot();
#ifdef _WIN32
  auto context = std::make_shared<a11y::uia::Context>(fl_xid(&window));
  expect(!context->model.publish(snapshot), "menu keybinding snapshot validates for UIA");
#else
  (void)window;
#endif
  for (const auto &[index, binding, access, accelerator] : {
           std::tuple{first, "f;<Alt>f;", L"Alt+F", L""},
           std::tuple{bar.find_index("&File/&New profile"), "n;<Alt>f:n;<Control>n", L"N", L"Ctrl+N"},
           std::tuple{nested, "z;<Alt>t:m:z;<Control>F2", L"Z", L"Ctrl+F2"}}) {
    const auto *node = menu_node(snapshot, tree, bar, index);
    if (!expect(node && node->keybinding == binding, "menu publishes mnemonic, path and accelerator"))
      continue;
#ifdef _WIN32
    auto *provider = a11y::uia::make_provider(context, node->id);
    if (expect(provider != nullptr, "UIA has a provider for the menu node")) {
      expect(uia_text(*provider, UIA_AccessKeyPropertyId, access) &&
                 uia_text(*provider, UIA_AcceleratorKeyPropertyId, accelerator),
             "UIA AccessKey and AcceleratorKey are independent");
      provider->Release();
    }
#else
    (void)access; (void)accelerator;
#endif
  }
}

void keyboard_mode(Fl_Window &window, editor::EditorMenuBar &bar, Fl_Widget &list,
                   const std::filesystem::path &dir) {
  // Adding under Tools shifts every later title, so read indices afterwards.
  const int nested = bar.add("&Tools/Test &modes/&Zoom", FL_CTRL | (FL_F + 2), nullptr);
  const int first = bar.find_index("&File"), last = bar.find_index("&Help");
  a11y::FltkTree tree;
  Fl::focus(&list);
  key(window, FL_Alt_L, FL_ALT);
  expect(bar.keyboard_title() == -1 && Fl::focus() == &list, "pressing Alt alone has not moved focus yet");
  key(window, FL_Alt_L, 0, FL_KEYUP);
  expect(bar.keyboard_title() == first && Fl::focus() == &bar, "Alt tap focuses the first title");
  const auto focused = [&](int index) {
    const auto snapshot = tree.snapshot();
    const auto *node = menu_node(snapshot, tree, bar, index);
    return node && node->states.focused &&
           std::ranges::count_if(snapshot.nodes, [](const auto &entry) { return entry.second.states.focused; }) == 1;
  };
  expect(focused(first) && !editor::popup_owner(), "only the highlighted title has model focus before a popup opens");
  if (const auto bounds = editor::popup_item_bounds(bar, first)) {
    const auto pixels = capture(bar, window);
    const auto ink = kit::menu_ink(editor::EditorRole::toolbar);
    const int x = bounds->x - bar.x() + 2, y = bounds->y - bar.y() + 2;
    expect(pixels.valid() && pixels.at(x, y) == ink.hover_fill,
           "the keyboard title paints the toolbar role highlight");
    pixels.save(dir, "bar", "highlight", x, y);
  }
  key(window, FL_Left);
  expect(bar.keyboard_title() == last && focused(last), "Left wraps to Help and transfers model focus");
  key(window, FL_Right);
  expect(bar.keyboard_title() == first && focused(first), "Right wraps to File and transfers model focus");
  key(window, 'q');
  expect(bar.keyboard_title() == first && Fl::focus() == &bar && !editor::popup_owner(),
         "an unmatched letter stays in bar mode instead of reaching a label shortcut");
  key(window, FL_Escape);
  expect(bar.keyboard_title() == -1 && Fl::focus() == &list && window.shown(),
         "Esc exits keyboard mode and restores the remembered focus");

  for (int open : std::array<int, 4>{FL_Down, FL_Enter, ' ', 'h'}) {
    key(window, FL_F + 10);
    expect(bar.keyboard_title() == first, "plain F10 enters the bar mode");
    PopupCheck probe{&bar, open == 'h' ? last : first};
    probe.open(window, open);
    expect(probe.seen && bar.keyboard_title() < 0 && Fl::focus() == &list,
           "keyboard popup opens its title and closing it restores focus");
  }
  key(window, FL_F + 10);
  key(window, FL_Alt_L, FL_ALT);
  key(window, FL_Alt_L, 0, FL_KEYUP);
  expect(bar.keyboard_title() < 0 && Fl::focus() == &list, "Alt exits without re-entering on key-up");
  key(window, FL_Alt_L, FL_ALT);
  click_strip_end(window);
  key(window, FL_Alt_L, 0, FL_KEYUP);
  expect(bar.keyboard_title() < 0, "Alt+click cancels the Alt tap");
  key(window, FL_F + 10);
  click_strip_end(window);
  expect(bar.keyboard_title() < 0 && Fl::focus() == &list, "click elsewhere leaves mode and restores focus");

  key(window, FL_Alt_L, FL_ALT);
  PopupCheck mnemonic{&bar, last};
  Fl::belowmouse(&bar);
  mnemonic.open(window, 'h', FL_ALT);
  key(window, FL_Alt_L, 0, FL_KEYUP);
  expect(mnemonic.seen && bar.keyboard_title() < 0, "legacy Alt+letter opens the same popup without latching");
  for (const auto &[symbol, mods] : {std::pair{FL_F + 10, FL_SHIFT}, std::pair{FL_Menu, 0}}) {
    Fl::focus(&list);
    PopupCheck context;
    context.tree = &tree;
    context.open(window, symbol, mods);
    expect(context.seen && bar.keyboard_title() < 0 && Fl::focus() == &list,
           symbol == FL_Menu ? "Menu key opens the focused list context" : "Shift+F10 opens the focused list context");
  }
  menu_keybindings(window, bar, tree, first, nested);
}

void preserve_capture_keys(Fl_Window &window, editor::EditorMenuBar &bar, Fl_Widget &list) {
  Fl_Window grab(100, 60);
  grab.end();
  grab.show();
  Fl::grab(&grab);
  key(window, FL_F + 10);
  key(window, FL_Alt_L, FL_ALT);
  key(window, FL_Alt_L, 0, FL_KEYUP);
  expect(bar.keyboard_title() < 0 && Fl::grab() == &grab, "a grab keeps the bar mode out");
  Fl::grab(nullptr);
  grab.hide();
  Fl::focus(&list);
  Fl::compose_state = 1;
  key(window, FL_F + 10);
  expect(bar.keyboard_title() < 0 && Fl::focus() == &list, "F10 does not enter during text composition");
  Fl::compose_reset();

  struct Probe {
    Fl_Window &document;
    editor::EditorMenuBar &bar;
    bool kept_keys{};
    bool footer{};
    bool enter_kept{};
  } probe{window, bar};
  const auto check_capture = +[](void *data) {
    auto &test = *static_cast<Probe *>(data);
    auto *capture = Fl::modal();
    if (!capture || capture == &test.document) return;
    Fl::focus(capture);
    key(*capture, FL_F + 10);
    key(*capture, FL_Alt_L, FL_ALT);
    key(*capture, FL_Alt_L, 0, FL_KEYUP);
    key(test.document, FL_F + 10);
    test.kept_keys = test.bar.keyboard_title() < 0 && Fl::focus() == capture;
    const std::function<Fl_Button *(Fl_Group &, const char *)> find_button =
        [&find_button](Fl_Group &group, const char *label) -> Fl_Button * {
      for (int i = 0; i < group.children(); ++i) {
        auto *child = group.child(i);
        if (auto *candidate = dynamic_cast<Fl_Button *>(child); candidate && candidate->label() &&
            std::string(candidate->label()) == label)
          return candidate;
        if (auto *nested = dynamic_cast<Fl_Group *>(child))
          if (auto *match = find_button(*nested, label)) return match;
      }
      return nullptr;
    };
    if (auto *clear = find_button(*capture, "Clear")) {
      auto *use = find_button(*capture, "Use chord");
      auto *cancel = find_button(*capture, "Cancel");
      test.footer = use && cancel && clear->x() < use->x() && use->x() < cancel->x() &&
                    clear->y() == use->y() && use->y() == cancel->y() &&
                    std::string(use->label()).find('&') == std::string::npos &&
                    std::string(cancel->label()).find('&') == std::string::npos &&
                    std::string(clear->label()).find('&') == std::string::npos;
    }
    key(*capture, FL_Enter);
    test.enter_kept = Fl::modal() == capture && capture->shown();
    capture->hide();
  };
  Fl::add_timeout(0.0, check_capture, &probe);
  (void)editor::capture_focused_binding();
  Fl::remove_timeout(check_capture, &probe);
  expect(probe.kept_keys && !Fl::modal(), "focused binding capture keeps its keys and never enters bar mode");
  expect(probe.footer, "binding capture footer orders Clear, Use chord, Cancel with no access keys");
  expect(probe.enter_kept, "Enter reaches the binding capture instead of activating a button");
}
} // namespace

void fltk_kit_access_keys_contracts() {
  const layerc::test::EditorTestEnvironment store("layerc-kit-access-keys", layerc::test::EditorTestScope::widget);
  editor::install_editor_style();
  editor::EditorApp app;
  app.build();
  auto &window = *app.main_window();
  auto *bar = dynamic_cast<editor::EditorMenuBar *>(&AppAccess::menus(app)->bar());
  if (!expect(bar != nullptr, "editor has its own menu bar")) return;
  window.show();
  Fl::check();
  const auto dir = captures();
  cue_rendering(dir);
  auto &list = *AppAccess::profiles(app);
  keyboard_mode(window, *bar, list, dir);
  preserve_capture_keys(window, *bar, list);
  window.hide();
}
