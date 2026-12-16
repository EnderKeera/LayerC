#pragma once

#include "a11y/fltk_hooks.hpp"
#include "a11y/fltk_tree.hpp"
#include "a11y/uia/adaptor.hpp"
#include "accessible_widgets.hpp"
#include "test_support.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Browser.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Radio_Button.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Slider.H>
#include <FL/Fl_Tabs.H>
#include <FL/platform.H>
#include <ole2.h>
#include <uiautomation.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
constexpr HRESULT kInvalidOperation = static_cast<HRESULT>(UIA_E_INVALIDOPERATION);
// MinGW does not declare the UI Automation NoScroll sentinel.
constexpr double kNoScroll = -1.0;
#ifdef UIA_ScrollPatternNoScroll
static_assert(kNoScroll == UIA_ScrollPatternNoScroll);
#endif
using layerc::test::expect;
using layerc::editor::a11y::FltkTree;
using layerc::editor::a11y::PopupMenus;
using layerc::editor::a11y::set_popup_menus;
using layerc::editor::a11y::uia::Adaptor;
using layerc::editor::accessibility::set_accessible_name;

template <typename T> class Ref {
public:
  Ref() = default;
  ~Ref() { if (value_) value_->Release(); }
  Ref(const Ref &) = delete;
  Ref &operator=(const Ref &) = delete;
  Ref(Ref &&other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
  Ref &operator=(Ref &&other) noexcept {
    if (this != &other) {
      if (value_) value_->Release();
      value_ = std::exchange(other.value_, nullptr);
    }
    return *this;
  }
  T *operator->() const { return value_; }
  T *get() const { return value_; }
  T **put() { if (value_) value_->Release(); value_ = nullptr; return &value_; }
  explicit operator bool() const { return value_ != nullptr; }
private:
  T *value_{};
};

struct Apartment {
  HRESULT result{CoInitializeEx(nullptr, COINIT_MULTITHREADED)};
  ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

inline bool ok(HRESULT result, const char *message) {
  if (FAILED(result))
    std::cerr << message << ": HRESULT=" << std::hex
              << static_cast<unsigned long>(result) << std::dec << '\n';
  return expect(SUCCEEDED(result), message);
}

// A real UI Automation client with bounded timeouts, so a stuck provider fails
// the case instead of hanging the suite.
struct Client {
  Apartment apartment;
  Ref<IUIAutomation> automation;
  Client() {
    if (!ok(apartment.result, "initialize client MTA")) return;
    if (!ok(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                             IID_IUIAutomation,
                             reinterpret_cast<void **>(automation.put())),
            "create real IUIAutomation client"))
      return;
    Ref<IUIAutomation2> timeouts;
    if (ok(automation->QueryInterface(IID_IUIAutomation2,
                                      reinterpret_cast<void **>(timeouts.put())),
           "UIA timeout interface")) {
      ok(timeouts->put_ConnectionTimeout(2000), "bound connection timeout");
      ok(timeouts->put_TransactionTimeout(2000), "bound transaction timeout");
    }
  }
  explicit operator bool() const { return static_cast<bool>(automation); }
};

// Property-changed and automation events arrive on UIA's own thread; the client
// thread only counts them under the lock.
class EventLog final : public IUIAutomationPropertyChangedEventHandler,
                       public IUIAutomationEventHandler {
public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **result) override {
    if (result == nullptr) return E_POINTER;
    *result = nullptr;
    if (IsEqualIID(iid, IID_IUnknown) || IsEqualIID(iid, IID_IAgileObject) ||
        IsEqualIID(iid, IID_IUIAutomationPropertyChangedEventHandler))
      *result = static_cast<IUIAutomationPropertyChangedEventHandler *>(this);
    else if (IsEqualIID(iid, IID_IUIAutomationEventHandler))
      *result = static_cast<IUIAutomationEventHandler *>(this);
    else return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const auto remaining = --references_;
    if (remaining == 0) delete this;
    return remaining;
  }
  HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(IUIAutomationElement *sender,
                                                       PROPERTYID id, VARIANT) override {
    int process{};
    if (sender == nullptr || FAILED(sender->get_CurrentProcessId(&process)) ||
        static_cast<DWORD>(process) != GetCurrentProcessId())
      return S_OK;
    const std::lock_guard lock(mutex);
    properties.push_back(id);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE HandleAutomationEvent(IUIAutomationElement *sender,
                                                  EVENTID id) override {
    int process{};
    if (sender == nullptr || FAILED(sender->get_CurrentProcessId(&process)) ||
        static_cast<DWORD>(process) != GetCurrentProcessId())
      return S_OK;
    const std::lock_guard lock(mutex);
    events.push_back(id);
    return S_OK;
  }
  [[nodiscard]] std::size_t property_count(PROPERTYID id) const {
    const std::lock_guard lock(mutex);
    std::size_t count = 0;
    for (const auto seen : properties) count += seen == id ? 1u : 0u;
    return count;
  }
  [[nodiscard]] std::size_t event_count(EVENTID id) const {
    const std::lock_guard lock(mutex);
    std::size_t count = 0;
    for (const auto seen : events) count += seen == id ? 1u : 0u;
    return count;
  }
  mutable std::mutex mutex;
  std::vector<PROPERTYID> properties;
  std::vector<EVENTID> events;
private:
  std::atomic<ULONG> references_{1};
};

// The frontend's own popup menus are replaced by this recorder, so the test can
// watch an expansion without opening a window or running a modal loop.
struct FakePopups {
  static inline std::atomic<Fl_Menu_ *> open_owner{};
  static inline std::atomic<int> open_title{-1};
  static inline std::atomic<int> opens{};
  static inline std::atomic<int> dismisses{};
  static inline std::atomic<int> picks{};

  static Fl_Menu_ *owner() { return open_owner.load(); }
  static bool current(const Fl_Menu_ &, int) { return false; }
  static std::optional<layerc::editor::EditorBounds> item_bounds(const Fl_Menu_ &, int) {
    return std::nullopt;
  }
  static Fl_Window *document_window(const Fl_Window *) { return nullptr; }
  static bool pick(Fl_Menu_ &owner_menu, int index) {
    if (open_owner.load() != &owner_menu) return false;
    ++picks;
    (void)index;
    return true;
  }
  static bool open(Fl_Menu_ &owner_menu, int title) {
    open_owner.store(&owner_menu);
    open_title.store(title);
    ++opens;
    return true;
  }
  static bool dismiss(Fl_Menu_ &owner_menu, int index) {
    if (!expanded(owner_menu, index)) return false;
    open_owner.store(nullptr);
    open_title.store(-1);
    ++dismisses;
    return true;
  }
  static bool expanded(const Fl_Menu_ &owner_menu, int index) {
    return open_owner.load() == &owner_menu && open_title.load() == index;
  }
  static void install() {
    set_popup_menus(PopupMenus{&owner, &current, &item_bounds, &document_window, &pick, &open,
                               &dismiss, &expanded});
  }
  static void reset() {
    set_popup_menus(PopupMenus{});
    open_owner.store(nullptr);
    open_title.store(-1);
    opens.store(0);
    dismisses.store(0);
    picks.store(0);
  }
};

// Every FLTK group's constructor makes it the current group, so a group member
// is closed right after its last child; otherwise later members nest inside it.
struct EndGroup {
  explicit EndGroup(Fl_Group &group) { group.end(); }
};

// Every pattern case shares this fixture: each widget publishes the one pattern
// the case exercises, and nothing else in the window claims it.
// Reads a browser's protected content height through a base-class member
// pointer; no object is cast to a helper type.
struct ListHeight : Fl_Browser_ {
  static constexpr int (Fl_Browser_::*height)() const = &ListHeight::full_height;
  static constexpr int (Fl_Browser_::*width)() const = &ListHeight::full_width;
};

struct Fixture {
  Fl_Double_Window window{720, 470, "LayerE UIA patterns"};
  Fl_Check_Button check{20, 20, 240, 24, "Track cooldowns"};
  Fl_Button pin{300, 20, 140, 24, "Pin overlay"};
  Fl_Slider opacity{20, 60, 260, 24, "Opacity"};
  Fl_Hold_Browser rows{20, 100, 220, 80, "Rows"};
  Fl_Tabs tabs{300, 100, 220, 80, "Sections"};
  Fl_Group general{300, 120, 220, 60, "General"};
  EndGroup general_end{general};
  Fl_Group advanced{300, 120, 220, 60, "Advanced"};
  EndGroup advanced_end{advanced};
  EndGroup tabs_end{tabs};
  Fl_Group radio_group{20, 185, 260, 50, "Measurement system"};
  Fl_Radio_Button metric{20, 187, 120, 22, "Metric"};
  Fl_Radio_Button imperial{150, 187, 120, 22, "Imperial"};
  Fl_Check_Button radio_neighbor{20, 210, 220, 22, "Show measurements"};
  EndGroup radio_group_end{radio_group};
  Fl_Choice units{300, 200, 160, 24, "Units"};
  Fl_Scroll pane{20, 240, 320, 110, "Scrollable pane"};
  EndGroup pane_end{pane};
  Fl_Scroll wide{20, 360, 320, 90, "Wide pane"};
  EndGroup wide_end{wide};
  Fl_Hold_Browser long_rows{380, 300, 90, 80, "Long rows"};
  Fl_Box label{380, 240, 200, 24, "Plain label"};
  EndGroup window_end{window};
  FltkTree tree;
  std::unique_ptr<Adaptor> adaptor;
  std::atomic<bool> closed{};

  Fixture() {
    window.begin();
    pin.type(FL_TOGGLE_BUTTON);
    opacity.bounds(0, 100);
    opacity.step(5);
    opacity.value(20);
    set_accessible_name(opacity, "Opacity");
    rows.add("Alpha");
    rows.add("Beta");
    rows.add("Gamma");
    rows.value(1);
    set_accessible_name(rows, "Rows");
    tabs.value(&general);
    set_accessible_name(tabs, "Sections");
    metric.value(1);
    radio_neighbor.value(1);
    units.add("&Millimetres");
    units.add("&Inches");
    units.value(0);
    set_accessible_name(units, "Units");
    pane.begin();
    new Fl_Box(20, 240, 300, 400);
    pane.end();
    set_accessible_name(pane, "Scrollable pane");
    // Fits the pane until the vertical scrollbar takes its width away.
    wide.begin();
    new Fl_Box(20, 360, wide.w() - Fl::box_dw(wide.box()) - 5, 300);
    wide.end();
    set_accessible_name(wide, "Wide pane");
    for (int row = 1; row <= 200; ++row)
      long_rows.add(("row " + std::to_string(row) + " alpha beta gamma").c_str());
    set_accessible_name(long_rows, "Long rows");
    window.end();
    set_accessible_name(check, "Track cooldowns");
    set_accessible_name(pin, "Pin overlay");
    window.show();
    Fl::check();
    adaptor = std::make_unique<Adaptor>(tree);
  }
  ~Fixture() { FakePopups::reset(); }
  // Runs fn on the FLTK thread: a client thread never touches widgets directly.
  template <class Fn> void on_fltk(Fn fn) {
    struct Task {
      Fn fn;
      std::atomic<bool> done{};
    };
    auto *task = new Task{std::move(fn)};
    Fl::awake(
        [](void *data) {
          auto *task = static_cast<Task *>(data);
          task->fn();
          task->done.store(true);
        },
        task);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!task->done.load() && std::chrono::steady_clock::now() < deadline)
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (task->done.load()) delete task;
  }
  void close_from_client() {
    Fl::awake([](void *data) {
      auto &self = *static_cast<Fixture *>(data);
      self.window.hide();
      self.closed.store(true);
    }, this);
  }
};

// Closes the fixture window however a client thread leaves, so a failed early
// check ends the case's FLTK loop instead of hanging it.
struct CloseOnExit {
  Fixture &fixture;
  ~CloseOnExit() {
    if (!fixture.closed.load()) fixture.close_from_client();
  }
};

inline Ref<IUIAutomationElement> find(IUIAutomation &automation, IUIAutomationElement &root,
                               const wchar_t *name) {
  VARIANT value{};
  value.vt = VT_BSTR;
  value.bstrVal = SysAllocString(name);
  Ref<IUIAutomationCondition> condition;
  const auto result = automation.CreatePropertyCondition(UIA_NamePropertyId, value,
                                                          condition.put());
  VariantClear(&value);
  Ref<IUIAutomationElement> element;
  if (ok(result, "build name condition") && condition)
    ok(root.FindFirst(TreeScope_Descendants, condition.get(), element.put()),
       "find real UIA descendant");
  expect(static_cast<bool>(element), "fixture element is in the client tree");
  return element;
}

template <typename Pattern>
inline bool pattern(IUIAutomationElement &element, PATTERNID id, REFIID iid, Ref<Pattern> &out) {
  return ok(element.GetCurrentPatternAs(id, iid, reinterpret_cast<void **>(out.put())),
            "read a published pattern") && out;
}

template <typename Pattern>
inline bool has_pattern(IUIAutomationElement &element, PATTERNID id, REFIID iid) {
  Ref<Pattern> probe;
  const bool found = SUCCEEDED(element.GetCurrentPatternAs(id, iid,
                                                           reinterpret_cast<void **>(probe.put()))) &&
                     probe;
  return found;
}

// Bounded polling: every action lands from FLTK's loop, so the test waits for the
// published value it asked for instead of sleeping a fixed period.
template <typename Done> bool wait(Done done, int milliseconds = 3000) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
  while (std::chrono::steady_clock::now() < deadline) {
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return done();
}

inline std::string text_of(const std::wstring &wide) {
  std::string text;
  for (const auto unit : wide) text += unit < 128 ? static_cast<char>(unit) : '?';
  return text;
}

inline std::string name_of(IUIAutomationElement &element) {
  BSTR name{};
  if (FAILED(element.get_CurrentName(&name)) || name == nullptr) return {};
  std::wstring wide(name, SysStringLen(name));
  SysFreeString(name);
  return text_of(wide);
}

// Subscribes for the property and event ids the pattern cases watch, and drops
// every handler on the way out.
struct Subscription {
  IUIAutomation *automation{};
  ::EventLog *log{};
  ~Subscription() { if (automation != nullptr) automation->RemoveAllEventHandlers(); }
  bool add(IUIAutomationElement &root, const PROPERTYID *properties, int count) {
    SAFEARRAY *ids = SafeArrayCreateVector(VT_I4, 0, static_cast<ULONG>(count));
    if (ids == nullptr) return false;
    for (LONG index = 0; index < count; ++index) {
      LONG value = static_cast<LONG>(properties[index]);
      if (FAILED(SafeArrayPutElement(ids, &index, &value))) {
        SafeArrayDestroy(ids);
        return false;
      }
    }
    const auto subscribed = automation->AddPropertyChangedEventHandler(
        &root, TreeScope_Descendants, nullptr, log, ids);
    SafeArrayDestroy(ids);
    if (!ok(subscribed, "subscribe property changes")) return false;
    return ok(automation->AddAutomationEventHandler(UIA_SelectionItem_ElementSelectedEventId,
                                                    &root, TreeScope_Descendants, nullptr, log),
              "subscribe selection events");
  }
};

// The adaptor's own clock republishes at least every refresh interval, so a
// change the actions do not notify still reaches the client through the next
// walk; these waits are bounded by that interval plus the action's own path.
} // namespace

void expand_collapse_and_scroll();
void idle_and_app_side_changes();
