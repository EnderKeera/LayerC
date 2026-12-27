#pragma once

#include "windows_fltk_uia_client.hpp"

#include <string>

namespace layerc::test::uia_text {

using uia::Apartment;
using uia::Client;
using uia::find;
using uia::ok;
using uia::Ref;
using uia::String;
using uia::wait_for;

inline Ref<IUIAutomationTextPattern> text_of(IUIAutomationElement &element) {
  Ref<IUIAutomationTextPattern> text;
  ok(element.GetCurrentPatternAs(UIA_TextPatternId, IID_IUIAutomationTextPattern,
                                 reinterpret_cast<void **>(text.put())),
     "Text pattern");
  return text;
}

inline std::wstring range_text(IUIAutomationTextRange &range) {
  String text;
  ok(range.GetText(-1, &text.value), "read range text");
  return text.text();
}

inline Ref<IUIAutomationTextRange> document_of(IUIAutomationTextPattern &text) {
  Ref<IUIAutomationTextRange> document;
  ok(text.get_DocumentRange(document.put()), "document range");
  return document;
}

} // namespace layerc::test::uia_text
