#include "layerc/platform/editor_instance.hpp"

#include "layerc/platform/text.hpp"
#include "layerc/platform/window_query.hpp"

#include <cwchar>

namespace layerc::platform {

std::wstring editor_single_instance_name() {
  HANDLE raw_token{};
  TOKEN_STATISTICS statistics{};
  DWORD required{};
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw_token) != FALSE) {
    const OwnedHandle token(raw_token);
    if (GetTokenInformation(token.get(), TokenStatistics, &statistics,
                            sizeof(statistics), &required) != FALSE) {
      wchar_t name[96]{};
      swprintf_s(
          name, L"Local\\LayerC.LayerE.%08lX%08lX.v1",
          static_cast<unsigned long>(statistics.AuthenticationId.HighPart),
          static_cast<unsigned long>(statistics.AuthenticationId.LowPart));
      return name;
    }
  }
  return L"Local\\LayerC.LayerE.SingleInstance.v1";
}

HWND raise_existing_editor(const EditorImageMatch matches_image) {
  struct Context {
    EditorImageMatch matches_image;
    std::wstring fltk_class;
    HWND found{};
  } search{matches_image, utf8_to_wide(editor_fltk_window_class)};
  EnumWindows(
      [](const HWND window, const LPARAM raw) -> BOOL {
        auto &context = *reinterpret_cast<Context *>(raw);
        if (GetWindow(window, GW_OWNER) != nullptr)
          return TRUE;
        const auto window_type = window_class(window);
        // An earlier release's Win32 editor, when this one replaced it in place.
        const bool win32_editor =
            window_type == L"#32770" &&
            window_text(window).ends_with(L"LayerC Editor");
        const bool fltk_editor =
            window_type == context.fltk_class && IsWindowVisible(window) &&
            (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) == 0;
        if (!win32_editor && !fltk_editor)
          return TRUE;
        DWORD process_id{};
        GetWindowThreadProcessId(window, &process_id);
        if (process_id == 0 || !context.matches_image(process_id, L"layere.exe"))
          return TRUE;
        context.found = window;
        return FALSE;
      },
      reinterpret_cast<LPARAM>(&search));
  if (search.found != nullptr) {
    // Posted, not sent: an editor that hangs must not block this start too.
    if (IsIconic(search.found))
      ShowWindowAsync(search.found, SW_RESTORE);
    ShowWindowAsync(search.found, SW_SHOW);
    SetForegroundWindow(search.found);
  }
  return search.found;
}

bool raise_existing_editor() {
  return raise_existing_editor(is_sibling_process_image) != nullptr;
}

RunningEditor join_running_editor(SingleInstanceGuard &guard,
                                  const EditorImageMatch matches_image,
                                  const std::chrono::milliseconds patience) {
  // How long a raised editor must stay before this start may end: one in the
  // last moment of its close still shows its window.
  constexpr DWORD settle_milliseconds = 500;
  const auto deadline = std::chrono::steady_clock::now() + patience;
  for (;;) {
    if (const HWND raised = raise_existing_editor(matches_image)) {
      if (guard.take_over(settle_milliseconds))
        return RunningEditor::ended;
      if (IsWindowVisible(raised) != FALSE)
        return RunningEditor::raised;
    } else if (guard.take_over(50))
      return RunningEditor::ended;
    if (std::chrono::steady_clock::now() >= deadline)
      return RunningEditor::not_found;
  }
}

RunningEditor join_running_editor(SingleInstanceGuard &guard) {
  return join_running_editor(guard, is_sibling_process_image,
                             std::chrono::seconds(3));
}

} // namespace layerc::platform
