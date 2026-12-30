#include "chromewindow.h"

#include <windows.h>

#include <array>
#include <cstddef>
#include <string_view>

HWND GetTopWnd(HWND hwnd) {
  while (::GetParent(hwnd) && ::IsWindowVisible(::GetParent(hwnd))) {
    hwnd = ::GetParent(hwnd);
  }
  return hwnd;
}

void ExecuteCommand(int id, HWND hwnd) {
  if (hwnd == 0) {
    hwnd = GetForegroundWindow();
  }
  // A null hwnd would turn the PostMessage below into a thread message.
  if (!hwnd) {
    return;
  }
  // Browser commands are window-scoped. Callers often pass the HWND under the
  // cursor (child widget / render host); route to the top-level frame.
  if (const HWND root = ::GetAncestor(hwnd, GA_ROOT)) {
    hwnd = root;
  }
  // Post, do not Send: frequently called from the UI-thread mouse hook
  // (double-click close). A synchronous SendMessageTimeout can re-enter
  // Chrome while the hook is still on the stack and break the next
  // window gesture after close.
  ::PostMessageW(hwnd, WM_SYSCOMMAND, id, 0);
}

bool IsChromeWindow(HWND hwnd) {
  std::array<wchar_t, 256> class_name_buffer{};
  const int length =
      ::GetClassNameW(hwnd, class_name_buffer.data(),
                      static_cast<int>(class_name_buffer.size()));
  if (length == 0) {
    return false;
  }
  const std::wstring_view class_name_view{class_name_buffer.data(),
                                          static_cast<std::size_t>(length)};
  constexpr std::wstring_view target_prefix = L"Chrome_WidgetWin_";
  return class_name_view.starts_with(target_prefix);
}

HWND GetChromeRootWindowAt(POINT pt) {
  const HWND hwnd = ::WindowFromPoint(pt);
  const HWND root = hwnd ? ::GetAncestor(hwnd, GA_ROOT) : nullptr;
  return root && IsChromeWindow(root) ? root : nullptr;
}

bool IsWindowFullScreen(HWND hwnd) {
  RECT window_rect;
  MONITORINFO monitor{.cbSize = sizeof(monitor)};
  return ::GetWindowRect(hwnd, &window_rect) &&
         ::GetMonitorInfoW(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST),
                           &monitor) &&
         ::EqualRect(&window_rect, &monitor.rcMonitor);
}
