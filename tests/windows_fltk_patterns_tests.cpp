#include "windows_fltk_patterns_fixture.hpp"

namespace {
void toggle_and_range_patterns() {
  const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (!ok(apartment, "initialize pattern fixture STA")) return;
  struct Sta { ~Sta() { CoUninitialize(); } } sta;
  Fl::lock();
  Fixture fixture;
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
      const PROPERTYID watched[] = {UIA_ToggleToggleStatePropertyId,
                                    UIA_RangeValueValuePropertyId,
                                    UIA_ExpandCollapseExpandCollapseStatePropertyId,
                                    UIA_ScrollVerticalScrollPercentPropertyId};
      if (!subscription.add(*root.get(), watched, 4)) return;

      auto check = find(*client.automation.get(), *root.get(), L"Track cooldowns");
      auto slider = find(*client.automation.get(), *root.get(), L"Opacity");
      auto plain = find(*client.automation.get(), *root.get(), L"Pin overlay");
      if (!check || !slider || !plain) return;

      Ref<IUIAutomationTogglePattern> toggle;
      if (!pattern(*check.get(), UIA_TogglePatternId, IID_IUIAutomationTogglePattern, toggle))
        return;
      ToggleState state = ToggleState_Off;
      if (ok(toggle->get_CurrentToggleState(&state), "read toggle state"))
        expect(state == ToggleState_Off, "an unchecked check box starts Off");
      expect(toggle->Toggle() == S_OK, "toggle the check box through its own callback");
      const bool on = wait([&] {
        ToggleState now = ToggleState_Off;
        return SUCCEEDED(toggle->get_CurrentToggleState(&now)) && now == ToggleState_On;
      });
      expect(on, "the check box publishes ToggleState_On after the action");
      expect(wait([&] { return log->property_count(UIA_ToggleToggleStatePropertyId) > 0; }),
             "a toggle state change raises a property-changed event");
      expect(toggle->Toggle() == S_OK, "toggle the check box back");
      expect(wait([&] {
               ToggleState now = ToggleState_On;
               return SUCCEEDED(toggle->get_CurrentToggleState(&now)) &&
                      now == ToggleState_Off;
             }),
             "the check box publishes ToggleState_Off again");

      // A plain button and a label are not checkable, so nothing offers Toggle.
      expect(!has_pattern<IToggleProvider>(*plain.get(), UIA_TogglePatternId,
                                           IID_IToggleProvider),
             "a momentary button does not publish Toggle");

      Ref<IUIAutomationRangeValuePattern> range;
      if (!pattern(*slider.get(), UIA_RangeValuePatternId, IID_IUIAutomationRangeValuePattern,
                   range))
        return;
      double minimum{};
      double maximum{};
      double value{};
      ok(range->get_CurrentMinimum(&minimum), "read range minimum");
      ok(range->get_CurrentMaximum(&maximum), "read range maximum");
      ok(range->get_CurrentValue(&value), "read range value");
      expect(minimum == 0.0 && maximum == 100.0, "the slider publishes its own bounds");
      expect(value == 20.0, "the slider publishes its current value");
      BOOL readonly{TRUE};
      ok(range->get_CurrentIsReadOnly(&readonly), "read range read-only state");
      expect(readonly == VARIANT_FALSE, "an editable slider is not read-only");
      expect(range->SetValue(50.0) == S_OK, "set the slider value through RangeValue");
      expect(wait([&] {
               double now = 0.0;
               return SUCCEEDED(range->get_CurrentValue(&now)) && now == 50.0;
             }),
             "the slider publishes the value RangeValue set");
      expect(wait([&] { return log->property_count(UIA_RangeValueValuePropertyId) > 0; }),
             "a range value change raises a property-changed event");
      expect(range->SetValue(500.0) == E_INVALIDARG, "an out-of-range value is rejected");
      expect(range->SetValue(-1.0) == E_INVALIDARG, "a negative value is rejected");
      expect(!has_pattern<IUIAutomationRangeValuePattern>(*check.get(), UIA_RangeValuePatternId,
                                                          IID_IUIAutomationRangeValuePattern),
             "a check box does not publish RangeValue");

      fixture.close_from_client();
      expect(wait([&] { return fixture.closed.load(); }), "the fixture window closes");
    } catch (const std::exception &exception) { expect(false, exception.what()); }
    catch (...) { expect(false, "unexpected UIA pattern exception"); }
  });
  Fl::run();
  worker.join();
}

void selection_and_selection_item() {
  const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (!ok(apartment, "initialize selection fixture STA")) return;
  struct Sta { ~Sta() { CoUninitialize(); } } sta;
  Fl::lock();
  Fixture fixture;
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
      const PROPERTYID watched[] = {UIA_SelectionItemIsSelectedPropertyId,
                                    UIA_ToggleToggleStatePropertyId};
      if (!subscription.add(*root.get(), watched, 2)) return;

      auto list = find(*client.automation.get(), *root.get(), L"Rows");
      auto beta = find(*client.automation.get(), *root.get(), L"Beta");
      auto alpha = find(*client.automation.get(), *root.get(), L"Alpha");
      auto gamma = find(*client.automation.get(), *root.get(), L"Gamma");
      if (!list || !beta || !alpha || !gamma) return;
      for (IUIAutomationElement *each : {alpha.get(), beta.get(), gamma.get()}) {
        Ref<IUIAutomationSelectionItemPattern> probe;
        expect(pattern(*each, UIA_SelectionItemPatternId,
                       IID_IUIAutomationSelectionItemPattern, probe),
               "every row publishes SelectionItem");
      }

      Ref<IUIAutomationSelectionPattern> selection;
      if (!pattern(*list.get(), UIA_SelectionPatternId, IID_IUIAutomationSelectionPattern,
                   selection))
        return;
      BOOL multiple{TRUE};
      BOOL required{TRUE};
      ok(selection->get_CurrentCanSelectMultiple(&multiple), "read multiple selection");
      ok(selection->get_CurrentIsSelectionRequired(&required), "read required selection");
      expect(multiple == VARIANT_FALSE, "a single-choice list says so");
      expect(required == VARIANT_FALSE, "a list without a pinned choice says so");

      Ref<IUIAutomationSelectionItemPattern> item;
      if (!pattern(*beta.get(), UIA_SelectionItemPatternId,
                   IID_IUIAutomationSelectionItemPattern, item))
        return;
      expect(item->Select() == S_OK, "select the row through SelectionItem");
      expect(wait([&] {
               BOOL now{};
               return SUCCEEDED(item->get_CurrentIsSelected(&now)) && now != FALSE;
             }),
             "the selected row publishes IsSelected");
      expect(wait([&] {
               return log->event_count(UIA_SelectionItem_ElementSelectedEventId) > 0;
             }),
             "a selection change raises ElementSelected");
      Ref<IUIAutomationElementArray> selection_array;
      if (ok(selection->GetCurrentSelection(selection_array.put()), "read the list selection") &&
          selection_array) {
        int length{};
        ok(selection_array->get_Length(&length), "read the selection length");
        expect(length == 1, "a single-choice list publishes one selected row");
        Ref<IUIAutomationElement> selected;
        if (ok(selection_array->GetElement(0, selected.put()), "read the selected row") &&
            selected)
          expect(name_of(*selected.get()) == "Beta",
                 "the selection holds the row that was selected");
      }
      expect(!has_pattern<IUIAutomationSelectionPattern>(*beta.get(), UIA_SelectionPatternId,
                                                         IID_IUIAutomationSelectionPattern),
             "a row is not itself a selection container");

      // The list keeps one choice: adding to a non-empty selection and removing
      // the selected item are not expressible. The UIA runtime focuses the
      // element before it calls a selection-item method, and focus selects a row
      // in a single-selection browser, so every row this test reaches is already
      // selected here; the no-op removal is asserted on a tab below instead.
      Ref<IUIAutomationSelectionItemPattern> other;
      if (pattern(*alpha.get(), UIA_SelectionItemPatternId, IID_IUIAutomationSelectionItemPattern,
                  other))
        expect(other->AddToSelection() == kInvalidOperation,
               "adding to a single-choice selection is refused");
      expect(item->RemoveFromSelection() == kInvalidOperation,
             "removing the selected item is refused");
      Ref<IUIAutomationElement> container;
      if (ok(item->get_CurrentSelectionContainer(container.put()), "read selection container") &&
          container)
        expect(name_of(*container.get()) == "Rows",
               "the row publishes its list as its selection container");

      // Tabs: selecting a page moves the tab list's choice.
      auto sections = find(*client.automation.get(), *root.get(), L"Sections");
      expect(sections.get() != nullptr, "the client sees the tab list");
      auto general = find(*client.automation.get(), *root.get(), L"General");
      expect(general.get() != nullptr, "the client sees the first page");
      auto advanced = find(*client.automation.get(), *root.get(), L"Advanced");
      expect(advanced.get() != nullptr, "the client sees the second page");
      if (!sections || !general || !advanced) return;
      Ref<IUIAutomationSelectionItemPattern> page;
      expect(pattern(*advanced.get(), UIA_SelectionItemPatternId,
                     IID_IUIAutomationSelectionItemPattern, page),
             "a page publishes the selection item pattern");
      Ref<IUIAutomationSelectionItemPattern> first;
      expect(pattern(*general.get(), UIA_SelectionItemPatternId,
                     IID_IUIAutomationSelectionItemPattern, first),
             "an unselected page publishes the selection item pattern");
      Ref<IUIAutomationSelectionPattern> pages;
      expect(pattern(*sections.get(), UIA_SelectionPatternId, IID_IUIAutomationSelectionPattern,
                     pages),
             "the tab list publishes the selection pattern");
      if (!page || !first || !pages) return;
      BOOL selected{TRUE};
      ok(page->get_CurrentIsSelected(&selected), "read the page selection");
      expect(selected == VARIANT_FALSE, "the second page starts unselected");
      expect(page->Select() == S_OK, "select the second page");
      expect(wait([&] {
               BOOL now{};
               return SUCCEEDED(page->get_CurrentIsSelected(&now)) && now != FALSE;
             }),
             "the selected page publishes IsSelected");
      // Focus does not choose a page, so the first page is genuinely unselected:
      // removing it is a no-op that leaves the tabs unchanged.
      BOOL before{FALSE};
      ok(first->get_CurrentIsSelected(&before), "read the unselected page");
      expect(before == VARIANT_FALSE, "the first page starts unselected");
      expect(first->RemoveFromSelection() == S_OK,
             "removing an unselected item succeeds without effect");
      BOOL after{TRUE};
      ok(first->get_CurrentIsSelected(&after), "re-read the unselected page");
      expect(after == VARIANT_FALSE, "the removal leaves the page unselected");
      Ref<IUIAutomationElementArray> chosen;
      if (ok(pages->GetCurrentSelection(chosen.put()), "read the tab selection") && chosen) {
        int length{};
        ok(chosen->get_Length(&length), "read the tab selection length");
        Ref<IUIAutomationElement> kept;
        if (length == 1 && ok(chosen->GetElement(0, kept.put()), "read the kept page") && kept)
          expect(name_of(*kept.get()) == "Advanced",
                 "the removal leaves the chosen page selected");
        else
          expect(false, "the tab selection holds one page");
      }

      // Radios: the chosen button is the group's selection. UI Automation's
      // RadioButton control type never offers Toggle, so a radio's checked state
      // is published only as IsSelected.
      auto imperial = find(*client.automation.get(), *root.get(), L"Imperial");
      auto metric = find(*client.automation.get(), *root.get(), L"Metric");
      if (!imperial || !metric) return;
      Ref<IUIAutomationSelectionItemPattern> radio;
      expect(pattern(*imperial.get(), UIA_SelectionItemPatternId,
                     IID_IUIAutomationSelectionItemPattern, radio),
             "a radio button publishes the selection item pattern");
      expect(!has_pattern<IUIAutomationTogglePattern>(*imperial.get(), UIA_TogglePatternId,
                                                      IID_IUIAutomationTogglePattern),
             "a radio button does not publish the toggle pattern");
      Ref<IUIAutomationSelectionItemPattern> other_radio;
      expect(pattern(*metric.get(), UIA_SelectionItemPatternId,
                     IID_IUIAutomationSelectionItemPattern, other_radio),
             "the other radio button publishes the selection item pattern");
      if (!radio || !other_radio) return;
      Ref<IUIAutomationElement> mode;
      if (!ok(radio->get_CurrentSelectionContainer(mode.put()), "get the radio container") ||
          !expect(static_cast<bool>(mode), "the radio names a selection container"))
        return;
      expect(name_of(*mode.get()) == "Measurement system",
             "the radio container is its named group");
      Ref<IUIAutomationSelectionPattern> radios;
      if (!pattern(*mode.get(), UIA_SelectionPatternId, IID_IUIAutomationSelectionPattern, radios))
        return;
      const auto chosen_radio_is = [&](const std::string &name) {
        Ref<IUIAutomationElementArray> items;
        int count{};
        Ref<IUIAutomationElement> element;
        return SUCCEEDED(radios->GetCurrentSelection(items.put())) && items &&
               SUCCEEDED(items->get_Length(&count)) && count == 1 &&
               SUCCEEDED(items->GetElement(0, element.put())) && element &&
               name_of(*element.get()) == name;
      };
      expect(chosen_radio_is("Metric"),
             "the checked radio, not the checked checkbox, is the initial selection");

      // Listen only to Imperial so earlier row or tab events cannot satisfy this assertion.
      Ref<EventLog> radio_log;
      *radio_log.put() = new ::EventLog;
      constexpr auto selected_event = UIA_SelectionItem_ElementSelectedEventId;
      if (!ok(client.automation->AddAutomationEventHandler(
                  selected_event, imperial.get(), TreeScope_Element, nullptr, radio_log.get()),
              "subscribe to Imperial's selection event"))
        return;
      expect(radio->Select() == S_OK, "choose the radio button");
      expect(wait([&] {
               BOOL now{};
               return SUCCEEDED(radio->get_CurrentIsSelected(&now)) && now != FALSE;
             }),
              "the chosen radio reports IsSelected");
      expect(wait([&] { return chosen_radio_is("Imperial"); }),
             "the same group now returns the newly checked radio");
      expect(wait([&] { return radio_log->event_count(selected_event) > 0; }),
             "UIA delivers ElementSelected for the chosen radio");
      // A chosen radio is checked rather than selected; it still fills the group.
      expect(other_radio->AddToSelection() == kInvalidOperation,
             "a radio cannot join a group whose choice is already made");

      fixture.close_from_client();
      expect(wait([&] { return fixture.closed.load(); }), "the fixture window closes");
    } catch (const std::exception &exception) { expect(false, exception.what()); }
    catch (...) { expect(false, "unexpected UIA pattern exception"); }
  });
  Fl::run();
  worker.join();
}

} // namespace

int main(int argc, char **argv) {
  const std::string_view only = argc > 1 ? std::string_view{argv[1]} : std::string_view{};
  const layerc::test::Case cases[] = {
      LAYERC_TEST_CASE(toggle_and_range_patterns),
      LAYERC_TEST_CASE(selection_and_selection_item),
      LAYERC_TEST_CASE(expand_collapse_and_scroll),
      LAYERC_TEST_CASE(idle_and_app_side_changes),
  };
  std::size_t matched = 0;
  int code = 0;
  for (const auto &test_case : cases) {
    if (!only.empty() && test_case.name != only) continue;
    ++matched;
    code |= layerc::test::run({test_case});
  }
  if (matched == 0) {
    std::cerr << "no case named '" << only << "'\n";
    return EXIT_FAILURE;
  }
  return code;
}
