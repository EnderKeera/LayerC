#include "a11y/fltk_hooks.hpp"
#include "a11y/fltk_tree.hpp"
#include "a11y/uia/adaptor.hpp"
#include "accessible_widgets.hpp"
#include "windows_fltk_uia_client.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Menu_Window.H>
#include <FL/platform.H>

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
using layerc::editor::a11y::FltkTree;
using layerc::editor::a11y::Role;
using layerc::editor::a11y::uia::Adaptor;
using layerc::editor::accessibility::set_accessible_name;
using layerc::editor::accessibility::set_accessible_role;
using layerc::test::expect;
using layerc::test::uia::Apartment;
using layerc::test::uia::Client;
using layerc::test::uia::ok;
using layerc::test::uia::Ref;

// Only this process's announcements count: the desktop-wide subscription also
// relays whatever other applications post.
class Notifications final : public IUIAutomationNotificationEventHandler {
public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **result) override {
    if (result == nullptr) return E_POINTER;
    *result = nullptr;
    if (IsEqualIID(iid, IID_IUnknown) || IsEqualIID(iid, IID_IAgileObject) ||
        IsEqualIID(iid, IID_IUIAutomationNotificationEventHandler))
      *result = static_cast<IUIAutomationNotificationEventHandler *>(this);
    else
      return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const auto remaining = --references_;
    if (remaining == 0) delete this;
    return remaining;
  }
  HRESULT STDMETHODCALLTYPE HandleNotificationEvent(IUIAutomationElement *sender, NotificationKind,
                                                    NotificationProcessing, BSTR text,
                                                    BSTR) override {
    int process{};
    if (sender == nullptr || FAILED(sender->get_CurrentProcessId(&process)) ||
        static_cast<DWORD>(process) != GetCurrentProcessId())
      return S_OK;
    try {
      const std::lock_guard lock(mutex);
      texts.emplace_back(text, SysStringLen(text));
      return S_OK;
    } catch (...) {
      return E_OUTOFMEMORY;
    }
  }
  [[nodiscard]] std::size_t count() const {
    const std::lock_guard lock(mutex);
    return texts.size();
  }
  mutable std::mutex mutex;
  std::vector<std::wstring> texts;

private:
  std::atomic<ULONG> references_{1};
};

struct Fixture {
  // Disposable component fixture: no profile store, daemon or production paths.
  Fl_Double_Window window{320, 120, "LayerE UIA announcements"};
  Fl_Box status{20, 44, 280, 24, "Waiting"};
  FltkTree tree;
  std::unique_ptr<Adaptor> adaptor;
  Fixture() {
    window.end();
    set_accessible_role(status, Role::status);
    set_accessible_name(status, "Announcement status");
    window.show();
    Fl::check();
    adaptor = std::make_unique<Adaptor>(tree);
  }
  void close_from_client() {
    Fl::awake(
        [](void *data) {
          auto &self = *static_cast<Fixture *>(data);
          self.window.hide();
        },
        this);
  }
};

// Keep the FLTK thread serving UIA until the client's handlers and COM
// references are released, including on a failed assertion or early return.
struct CloseOnExit {
  Fixture &fixture;
  ~CloseOnExit() { fixture.close_from_client(); }
};

struct AnnounceStep {
  Fixture *fixture{};
  const char *text{};
  bool sourceless{};
};

// Announcements belong to the FLTK thread; the client asks for one through the
// loop the way a status callback would.
void announce_ui(void *data) {
  std::unique_ptr<AnnounceStep> step(static_cast<AnnounceStep *>(data));
  step->fixture->adaptor->announce(step->sourceless ? nullptr : &step->fixture->status, step->text);
}

// D1: an announcement made while no client is listening must not be replayed,
// stale, to the first client that connects later.
void stale_announcement_is_not_replayed() {
  const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (!ok(apartment, "initialize announcement fixture STA")) return;
  struct Sta {
    ~Sta() { CoUninitialize(); }
  } sta;
  Fl::lock();
  Fixture fixture;
  // No client has asked for this window, so nobody can hear it: dropping the
  // announcement must not walk the tree either.
  const auto walks = fixture.adaptor->walks_for_testing();
  fixture.adaptor->announce(&fixture.status, "stale");
  expect(fixture.adaptor->walks_for_testing() == walks,
         "an announcement nobody can hear does not walk the tree");
  const HWND hwnd = fl_xid(&fixture.window);
  std::thread worker([&] {
    CloseOnExit close{fixture};
    try {
      Client client;
      if (!client) return;
      // Listen from the desktop root so the handler covers this window's first
      // published generation.
      Ref<IUIAutomationElement> desktop;
      if (!ok(client.automation->GetRootElement(desktop.put()), "desktop root") || !desktop) return;
      Ref<Notifications> seen;
      *seen.put() = new Notifications;
      struct Unsubscribe {
        IUIAutomation *client;
        ~Unsubscribe() { client->RemoveAllEventHandlers(); }
      } unsubscribe{client.automation.get()};
      Ref<IUIAutomation5> notifications;
      if (!ok(client.automation->QueryInterface(IID_IUIAutomation5,
                                                reinterpret_cast<void **>(notifications.put())),
              "UIA notifications interface") ||
          !notifications)
        return;
      if (!ok(notifications->AddNotificationEventHandler(desktop.get(), TreeScope_Children, nullptr,
                                                         seen.get()),
              "subscribe status notifications"))
        return;
      // First contact: the provider publishes a generation for this client.
      Ref<IUIAutomationElement> root;
      if (!ok(client.automation->ElementFromHandle(hwnd, root.put()), "client finds FLTK HWND") ||
          !root)
        return;
      const auto quiet = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
      while (seen->count() == 0 && std::chrono::steady_clock::now() < quiet)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      expect(seen->count() == 0, "an announcement made with no client is not replayed");
      Fl::awake(announce_ui, new AnnounceStep{&fixture, "fresh"});
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
      while (seen->count() == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      {
        const std::lock_guard lock(seen->mutex);
        std::string detail = "exactly one announcement reaches the client that is listening (saw";
        detail += std::to_string(seen->texts.size());
        for (const auto &text : seen->texts) {
          detail += " '";
          for (const auto unit : text) detail += unit < 128 ? static_cast<char>(unit) : '?';
          detail += "'";
        }
        detail += ")";
        expect(seen->texts.size() == 1, detail);
        expect(!seen->texts.empty() && seen->texts.front() == L"fresh",
               "the connected client receives the new announcement, not the dropped one");
      }
      // The editor's own status line names no control.
      Fl::awake(announce_ui, new AnnounceStep{&fixture, "sourceless", true});
      const auto spoken = std::chrono::steady_clock::now() + std::chrono::seconds(3);
      while (seen->count() < 2 && std::chrono::steady_clock::now() < spoken)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      {
        const std::lock_guard lock(seen->mutex);
        expect(seen->texts.size() == 2 && seen->texts.back() == L"sourceless",
               "a message without a control is spoken once");
      }
    } catch (const std::exception &exception) {
      expect(false, exception.what());
    } catch (...) {
      expect(false, "unexpected UIA notification exception");
    }
  });
  Fl::run();
  worker.join();
}
// Both subscriptions are element-scoped: child invalidation must come from
// the parent, while the Name property must come from the existing status.
class Changes final : public IUIAutomationStructureChangedEventHandler,
                      public IUIAutomationPropertyChangedEventHandler {
public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **result) override {
    if (result == nullptr) return E_POINTER;
    *result = nullptr;
    if (iid == IID_IUnknown || iid == IID_IAgileObject ||
        iid == IID_IUIAutomationStructureChangedEventHandler)
      *result = static_cast<IUIAutomationStructureChangedEventHandler *>(this);
    else if (iid == IID_IUIAutomationPropertyChangedEventHandler)
      *result = static_cast<IUIAutomationPropertyChangedEventHandler *>(this);
    else
      return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const auto left = --references_;
    if (left == 0) delete this;
    return left;
  }
  HRESULT STDMETHODCALLTYPE HandleStructureChangedEvent(IUIAutomationElement *,
                                                        StructureChangeType change,
                                                        SAFEARRAY *) override {
    if (change == StructureChangeType_ChildrenInvalidated) invalidated.store(true);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(IUIAutomationElement *, PROPERTYID property,
                                                       VARIANT value) override {
    if (property == UIA_NamePropertyId && value.vt == VT_BSTR && value.bstrVal &&
        std::wstring_view(value.bstrVal, SysStringLen(value.bstrVal)) == L"Ready")
      renamed.store(true);
    return S_OK;
  }
  std::atomic<bool> invalidated{}, renamed{};

private:
  std::atomic<ULONG> references_{1};
};

Ref<IUIAutomationElement> named_child(IUIAutomation &client, IUIAutomationElement &parent,
                                      const wchar_t *name) {
  Ref<IUIAutomationElement> child;
  VARIANT value{};
  value.vt = VT_BSTR;
  value.bstrVal = SysAllocString(name);
  if (!expect(value.bstrVal != nullptr, "allocate child name")) return child;
  Ref<IUIAutomationCondition> condition;
  const HRESULT made = client.CreatePropertyCondition(UIA_NamePropertyId, value, condition.put());
  VariantClear(&value);
  if (ok(made, "make child name condition") && condition)
    ok(parent.FindFirst(TreeScope_Children, condition.get(), child.put()),
       "read the parent's children");
  return child;
}

void child_and_name_changes_reach_subscribers() {
  const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (!ok(apartment, "initialize change fixture STA")) return;
  struct Sta {
    ~Sta() { CoUninitialize(); }
  } sta;
  Fl::lock();
  Fixture fixture;
  const HWND hwnd = fl_xid(&fixture.window);
  std::thread worker([&] {
    CloseOnExit close{fixture};
    Client client;
    if (!client) return;
    Ref<IUIAutomationElement> root;
    if (!ok(client.automation->ElementFromHandle(hwnd, root.put()), "find changes fixture") ||
        !root)
      return;
    auto status = named_child(*client.automation.get(), *root.get(), L"Announcement status");
    if (!expect(status.get() != nullptr, "the unchanged status is a child")) return;
    expect(!named_child(*client.automation.get(), *root.get(), L"Added child"),
           "the new child is not in the original tree");
    Ref<Changes> seen;
    *seen.put() = new Changes;
    struct Unsubscribe {
      IUIAutomation *client;
      ~Unsubscribe() { client->RemoveAllEventHandlers(); }
    } unsubscribe{client.automation.get()};
    PROPERTYID property = UIA_NamePropertyId;
    if (!ok(client.automation->AddStructureChangedEventHandler(root.get(), TreeScope_Element,
                                                               nullptr, seen.get()),
            "subscribe to the parent's structure") ||
        !ok(client.automation->AddPropertyChangedEventHandlerNativeArray(
                status.get(), TreeScope_Element, nullptr, seen.get(), &property, 1),
            "subscribe to the child's name"))
      return;
    Fl::awake(
        [](void *data) {
          auto &ui = *static_cast<Fixture *>(data);
          auto *child = new Fl_Box(20, 80, 280, 24, "Added child");
          ui.window.add(child); // window owns the child
          set_accessible_name(*child, "Added child");
          set_accessible_name(ui.status, "Ready");
        },
        &fixture);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while ((!seen->invalidated.load() || !seen->renamed.load()) &&
           std::chrono::steady_clock::now() < deadline)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    expect(seen->invalidated.load(), "the parent emits ChildrenInvalidated after a child is added");
    expect(seen->renamed.load(), "the status emits a Name change with its new name");
    expect(named_child(*client.automation.get(), *root.get(), L"Added child").get() != nullptr,
           "the parent's tree contains the added child");
    expect(named_child(*client.automation.get(), *root.get(), L"Ready").get() != nullptr,
           "the tree exposes the renamed status");
  });
  Fl::run();
  worker.join();
}

// An open menu as the editor shows it: a menu window over the document window,
// with row bounds given in the document window.
struct OpenMenu {
  static constexpr int left = 20, top = 30, width = 160, row_height = 30;
  static inline Fl_Menu_ *menu{};
  static Fl_Menu_ *owner() { return menu; }
  static bool current(const Fl_Menu_ &, int) { return false; }
  static std::optional<layerc::editor::EditorBounds> item_bounds(const Fl_Menu_ &, int index) {
    // 0 is the File title; 1 and 2 are its rows.
    if (menu == nullptr || index < 1 || index > 2) return std::nullopt;
    return layerc::editor::EditorBounds{left, top + (index - 1) * row_height, width, row_height};
  }
  static bool expanded(const Fl_Menu_ &, int index) { return index == 0; }
};

void open_menu_rows_are_found_in_their_window() {
  const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (!ok(apartment, "initialize menu fixture STA")) return;
  struct Sta {
    ~Sta() { CoUninitialize(); }
  } sta;
  Fl::lock();
  Fixture fixture;
  auto *bar = new Fl_Menu_Bar(0, 0, 320, 24); // window owns the bar
  fixture.window.add(bar);
  bar->add("File/Open");
  bar->add("File/Quit");
  layerc::editor::a11y::PopupMenus menus;
  menus.owner = &OpenMenu::owner;
  menus.current = &OpenMenu::current;
  menus.item_bounds = &OpenMenu::item_bounds;
  menus.expanded = &OpenMenu::expanded;
  OpenMenu::menu = bar;
  layerc::editor::a11y::set_popup_menus(menus);
  struct Uninstall {
    ~Uninstall() {
      layerc::editor::a11y::set_popup_menus({});
      OpenMenu::menu = nullptr;
    }
  } uninstall;
  Fl_Menu_Window pane(fixture.window.x() + OpenMenu::left, fixture.window.y() + OpenMenu::top,
                      OpenMenu::width, 2 * OpenMenu::row_height);
  pane.end();
  pane.set_menu_window();
  pane.clear_border();
  pane.show();
  Fl::check();
  const HWND hwnd = fl_xid(&pane);
  std::thread worker([&] {
    struct Close {
      Fixture &fixture;
      Fl_Window &pane;
      ~Close() {
        Fl::awake([](void *data) { static_cast<Fl_Window *>(data)->hide(); }, &pane);
        fixture.close_from_client();
      }
    } close{fixture, pane};
    Client client;
    if (!client) return;
    Ref<IUIAutomationElement> root;
    if (!ok(client.automation->ElementFromHandle(hwnd, root.put()), "find the menu window") ||
        !root)
      return;
    BSTR title{};
    ok(root->get_CurrentName(&title), "read the menu window's name");
    expect(title != nullptr && std::wstring_view(title, SysStringLen(title)) == L"File",
           "the menu window is the menu that opened it");
    SysFreeString(title);
    const auto quit = named_child(*client.automation.get(), *root.get(), L"Quit");
    if (!expect(quit.get() != nullptr, "the menu window contains its rows")) return;
    RECT bounds{};
    ok(quit->get_CurrentBoundingRectangle(&bounds), "read the row's bounds");
    const POINT middle{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
    if (!expect(WindowFromPoint(middle) == hwnd, "the row is drawn in the menu window")) return;
    Ref<IUIAutomationElement> hit;
    if (!ok(client.automation->ElementFromPoint(middle, hit.put()), "hit-test the row") || !hit)
      return;
    BSTR name{};
    ok(hit->get_CurrentName(&name), "read the row's name");
    expect(name != nullptr && std::wstring_view(name, SysStringLen(name)) == L"Quit",
           "the pointer finds the row below it");
    SysFreeString(name);
  });
  Fl::run();
  worker.join();
}
} // namespace

LAYERC_TEST_MAIN(LAYERC_TEST_CASE(stale_announcement_is_not_replayed),
                 LAYERC_TEST_CASE(open_menu_rows_are_found_in_their_window),
                 LAYERC_TEST_CASE(child_and_name_changes_reach_subscribers))
