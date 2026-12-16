#include "windows_fltk_patterns_fixture.hpp"

void expand_collapse_and_scroll() {
  const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (!ok(apartment, "initialize expansion fixture STA")) return;
  struct Sta { ~Sta() { CoUninitialize(); } } sta;
  Fl::lock();
  Fixture fixture;
  FakePopups::install();
  const HWND hwnd = fl_xid(&fixture.window);
  std::thread worker([&] {
    const CloseOnExit close_on_exit{fixture};
    try {
      Client client;
      if (!client) return;
      Ref<IUIAutomationElement> root;
      if (!ok(client.automation->ElementFromHandle(hwnd, root.put()), "client finds FLTK HWND") ||
          !root)
        return;
      Ref<EventLog> log;
      *log.put() = new ::EventLog;
      Subscription subscription{client.automation.get(), log.get()};
      const PROPERTYID watched[] = {UIA_ExpandCollapseExpandCollapseStatePropertyId,
                                    UIA_ScrollVerticalScrollPercentPropertyId,
                                    UIA_ValueValuePropertyId};
      if (!subscription.add(*root.get(), watched, 3)) return;

      auto choice = find(*client.automation.get(), *root.get(), L"Units");
      auto pane = find(*client.automation.get(), *root.get(), L"Scrollable pane");
      auto button = find(*client.automation.get(), *root.get(), L"Pin overlay");
      if (!choice || !pane || !button) return;

      Ref<IUIAutomationValuePattern> choice_value;
      if (!pattern(*choice.get(), UIA_ValuePatternId, IID_IUIAutomationValuePattern, choice_value))
        return;
      const auto value_is = [&](const std::wstring &expected) {
        BSTR value{};
        const auto read = choice_value->get_CurrentValue(&value);
        const bool matches = SUCCEEDED(read) && value &&
                             std::wstring_view(value, SysStringLen(value)) == expected;
        SysFreeString(value);
        return matches;
      };
      expect(value_is(L"Millimetres"), "the choice publishes its displayed label");
      BOOL readonly{FALSE};
      ok(choice_value->get_CurrentIsReadOnly(&readonly), "read whether the choice value is editable");
      expect(readonly != FALSE, "the non-editable combo publishes a read-only value");
      if (BSTR proposed = SysAllocString(L"Inches")) {
        const HRESULT set = choice_value->SetValue(proposed);
        SysFreeString(proposed);
        expect(FAILED(set), "the combo refuses a text setter");
      } else {
        expect(false, "allocate the proposed combo value");
      }
      expect(value_is(L"Millimetres"), "a failed text setter leaves the selection alone");
      fixture.on_fltk([&] { fixture.units.value(1); });
      expect(wait([&] { return value_is(L"Inches"); }),
             "the published value follows the widget's committed selection");
      expect(wait([&] { return log->property_count(UIA_ValueValuePropertyId) > 0; }),
             "the changed label raises a UIA value event");

      Ref<IUIAutomationExpandCollapsePattern> expand;
      if (!pattern(*choice.get(), UIA_ExpandCollapsePatternId,
                   IID_IUIAutomationExpandCollapsePattern, expand))
        return;
      ExpandCollapseState state = ExpandCollapseState_Expanded;
      ok(expand->get_CurrentExpandCollapseState(&state), "read the expansion state");
      expect(state == ExpandCollapseState_Collapsed, "a closed drop-down is collapsed");
      expect(expand->Expand() == S_OK, "expand the drop-down through the frontend popup");
      expect(wait([&] {
               ExpandCollapseState now = ExpandCollapseState_Collapsed;
               return SUCCEEDED(expand->get_CurrentExpandCollapseState(&now)) &&
                      now == ExpandCollapseState_Expanded;
             }),
             "the open drop-down publishes Expanded");
      expect(FakePopups::opens.load() == 1, "the frontend's own popup was opened");
      expect(FakePopups::picks.load() == 0, "opening the popup chooses nothing");
      expect(wait([&] {
               return log->property_count(UIA_ExpandCollapseExpandCollapseStatePropertyId) > 0;
             }),
             "an expansion change raises a property-changed event");
      expect(expand->Expand() == kInvalidOperation, "expanding an open drop-down is refused");
      expect(expand->Collapse() == S_OK, "collapse the drop-down");
      expect(FakePopups::dismisses.load() == 1, "the popup closed without choosing an item");
      expect(wait([&] {
               ExpandCollapseState now = ExpandCollapseState_Expanded;
               return SUCCEEDED(expand->get_CurrentExpandCollapseState(&now)) &&
                      now == ExpandCollapseState_Collapsed;
             }),
             "the closed drop-down publishes Collapsed");
      expect(expand->Collapse() == kInvalidOperation,
             "collapsing a closed drop-down is refused");
      expect(!has_pattern<IUIAutomationExpandCollapsePattern>(
                 *button.get(), UIA_ExpandCollapsePatternId,
                 IID_IUIAutomationExpandCollapsePattern),
             "a plain button does not publish ExpandCollapse");

      Ref<IUIAutomationScrollPattern> scroll;
      if (!pattern(*pane.get(), UIA_ScrollPatternId, IID_IUIAutomationScrollPattern, scroll))
        return;
      BOOL horizontal{TRUE};
      BOOL vertical{FALSE};
      ok(scroll->get_CurrentHorizontallyScrollable(&horizontal), "read horizontal scrolling");
      ok(scroll->get_CurrentVerticallyScrollable(&vertical), "read vertical scrolling");
      expect(horizontal == VARIANT_FALSE && vertical != FALSE,
             "the pane scrolls only where it overflows");
      double percent{};
      ok(scroll->get_CurrentHorizontalScrollPercent(&percent), "read horizontal percent");
      expect(percent == kNoScroll, "a fixed axis reports NoScroll");
      ok(scroll->get_CurrentVerticalScrollPercent(&percent), "read vertical percent");
      expect(percent >= 0.0 && percent <= 100.0, "the scrolling axis reports a percentage");
      expect(scroll->SetScrollPercent(kNoScroll, 100.0) == S_OK,
             "scroll to the bottom of the pane");
      expect(wait([&] {
               double now = 0.0;
               return SUCCEEDED(scroll->get_CurrentVerticalScrollPercent(&now)) && now > 90.0;
             }),
             "the pane vertically scrolls to the requested percentage");
      int position = 0;
      int last_row = 0;
      fixture.on_fltk([&] {
        const int bar = fixture.pane.scrollbar_size() > 0 ? fixture.pane.scrollbar_size()
                                                         : Fl::scrollbar_size();
        const int view = fixture.pane.h() - Fl::box_dh(fixture.pane.box()) -
                         (fixture.pane.hscrollbar.visible() ? bar : 0);
        position = fixture.pane.yposition();
        last_row = 400 - view; // the pane's child spans 0..400 inside the pane.
      });
      expect(position == last_row,
             "the pane scrolls to its last content row, scrollbar included");
      // The vertical bar narrows this pane's viewport until the content
      // overflows sideways, which only a scrollbar-aware extent reports.
      auto wide = find(*client.automation.get(), *root.get(), L"Wide pane");
      Ref<IUIAutomationScrollPattern> wide_scroll;
      if (wide && pattern(*wide.get(), UIA_ScrollPatternId, IID_IUIAutomationScrollPattern,
                          wide_scroll)) {
        BOOL widens{FALSE};
        ok(wide_scroll->get_CurrentHorizontallyScrollable(&widens),
           "read the wide pane's horizontal axis");
        expect(widens != FALSE,
               "the vertical scrollbar narrows the viewport until the content overflows");
        expect(wide_scroll->SetScrollPercent(kNoScroll, 100.0) == S_OK,
               "scroll the wide pane to its bottom");
        expect(wait([&] {
                 double now = -1.0;
                 return SUCCEEDED(wide_scroll->get_CurrentVerticalScrollPercent(&now)) &&
                        now >= 99.5;
               }),
               "a scrollbar-aware viewport reaches the last content row");
      }
      expect(wait([&] { return log->property_count(UIA_ScrollVerticalScrollPercentPropertyId) > 0; }),
             "a scroll change raises a property-changed event");
      const double before = [&] {
        double now = 0.0;
        ok(scroll->get_CurrentVerticalScrollPercent(&now), "read percentage before stepping");
        return now;
      }();
      expect(scroll->Scroll(ScrollAmount_NoAmount, ScrollAmount_LargeDecrement) == S_OK,
             "step the pane up by one large increment");
      expect(wait([&] {
               double now = 0.0;
               return SUCCEEDED(scroll->get_CurrentVerticalScrollPercent(&now)) &&
                      now < before - 5.0;
             }),
             "a large decrement moves the published percentage down");
      expect(scroll->SetScrollPercent(150.0, 50.0) == E_INVALIDARG,
             "an out-of-range percentage is rejected");
      expect(scroll->SetScrollPercent(50.0, 50.0) == E_INVALIDARG,
             "a percentage on a fixed axis is rejected");
      Ref<IUIAutomationScrollPattern> list_scroll;
      auto list = find(*client.automation.get(), *root.get(), L"Long rows");
      if (list && pattern(*list.get(), UIA_ScrollPatternId, IID_IUIAutomationScrollPattern,
                          list_scroll)) {
        BOOL scrolls{FALSE};
        ok(list_scroll->get_CurrentVerticallyScrollable(&scrolls), "read list vertical scrolling");
        expect(scrolls != FALSE, "a long list reports its vertical axis without being drawn");
        expect(list_scroll->SetScrollPercent(kNoScroll, 100.0) == S_OK,
               "scroll the list to its last row");
        expect(wait([&] {
                 double now = -1.0;
                 return SUCCEEDED(list_scroll->get_CurrentVerticalScrollPercent(&now)) &&
                        now >= 99.5;
               }),
               "a list reaches its last row");
        int list_position = 0;
        int list_last = 0;
        fixture.on_fltk([&] {
          const auto &rows = fixture.long_rows;
          const int bar = rows.scrollbar_size() > 0 ? rows.scrollbar_size() : Fl::scrollbar_size();
          const int content_height = (rows.*ListHeight::height)();
          const int content_width = (rows.*ListHeight::width)();
          int view_width = rows.w() - Fl::box_dw(rows.box());
          int view_height = rows.h() - Fl::box_dh(rows.box());
          // Only a scrollbar on the other axis shortens the measured one.
          if (content_height > view_height) view_width -= bar;
          if (content_width > view_width) view_height -= bar;
          list_position = rows.vposition();
          list_last = content_height - view_height;
        });
        expect(list_position == list_last,
               "a list scrolls to its last row, scrollbar included (" +
                   std::to_string(list_position) + " vs " + std::to_string(list_last) + ")");
      }

      fixture.close_from_client();
      expect(wait([&] { return fixture.closed.load(); }), "the fixture window closes");
    } catch (const std::exception &exception) { expect(false, exception.what()); }
    catch (...) { expect(false, "unexpected UIA pattern exception"); }
  });
  Fl::run();
  worker.join();
}

// CTest runs every case; passing a case name runs just that one, which keeps a
// single failing case cheap to reproduce.
// D2: an idle client costs at most one walk per refresh interval, and an
// app-side change is published without any client request.
void idle_and_app_side_changes() {
  const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (!ok(apartment, "initialize idle fixture STA")) return;
  struct Sta {
    ~Sta() { CoUninitialize(); }
  } sta;
  Fl::lock();
  Fixture fixture;
  const HWND hwnd = fl_xid(&fixture.window);
  // The FLTK thread owns the loop, so it times the waits; the client thread
  // connects, waits for the timing to finish, then makes the app-side change.
  std::atomic<int> stage{0};  // 0 connecting, 1 ready, 2 timed, 3 finished
  std::thread worker([&] {
    const CloseOnExit close_on_exit{fixture};
    try {
      Client client;
      if (!client) return;
      Ref<IUIAutomationElement> root;
      if (!ok(client.automation->ElementFromHandle(hwnd, root.put()), "client finds FLTK HWND") ||
          !root)
        return;
      std::this_thread::sleep_for(std::chrono::milliseconds(400));
      stage = 1;
      while (stage.load() < 2 && !fixture.closed.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

      // The application moves its own slider from a timeout: no client call and
      // no input, so only the periodic publish can carry it.
      auto slider = find(*client.automation.get(), *root.get(), L"Opacity");
      Ref<IUIAutomationRangeValuePattern> range;
      if (slider &&
          pattern(*slider.get(), UIA_RangeValuePatternId, IID_IUIAutomationRangeValuePattern,
                  range)) {
        const auto mark = std::chrono::steady_clock::now();
        // FLTK timeouts belong to its own thread, so the client asks that thread
        // to schedule the change rather than calling add_timeout from here.
        Fl::awake(
            [](void *data) {
              Fl::add_timeout(
                  0.05, [](void *slider) { static_cast<Fl_Slider *>(slider)->value(42.5); },
                  data);
            },
            &fixture.opacity);
        const bool landed = wait(
            [&] {
              double now{};
              return SUCCEEDED(range->get_CurrentValue(&now)) && std::abs(now - 42.5) < 0.01;
            },
            1500);
        const auto change = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - mark);
        std::cerr << "[activity] the change reached the client in " << change.count()
                  << " ms\n";
        expect(landed, "an app-side change reaches the client");
        expect(change.count() <= 400, "the change arrives within two refresh intervals");
      }
      stage = 3;
      fixture.close_from_client();
      expect(wait([&] { return fixture.closed.load(); }), "the fixture window closes");
    } catch (const std::exception &exception) { expect(false, exception.what()); }
    catch (...) { expect(false, "unexpected UIA pattern exception"); }
    stage = 3;
  });
  // Serve the loop until the client is connected.
  while (stage.load() == 0 && !fixture.closed.load()) (void)Fl::wait(0.02);
  expect(UiaClientsAreListening() != FALSE, "the client keeps demand true");
  // Two warm-up waits settle the interval the connection left armed; then an
  // idle loop must sleep through each whole slice instead of waking for us.
  for (int warm = 0; warm < 2; ++warm) (void)Fl::wait(0.5);
  int short_waits = 0;
  for (int pass = 0; pass < 5; ++pass) {
    const auto before = std::chrono::steady_clock::now();
    (void)Fl::wait(0.5);
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - before)
                          .count();
    std::cerr << "[idle] wait " << pass << " took " << took << " ms\n";
    if (took < 400) ++short_waits;
  }
  stage = 2;
  // A wait lasts at least its slice unless something wakes the loop early, and
  // slowness can only lengthen it. The refresh runs every 100 ms, so a refresh
  // that woke the loop would cut every wait short; one short wait is a single
  // stray message (the in-process UIA client's own housekeeping), not the timer.
  expect(short_waits <= 1, "an idle loop is not woken by the accessibility refresh");
  while (!fixture.closed.load()) (void)Fl::wait(0.02);
  worker.join();
}

