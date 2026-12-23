#include "hovertab.h"

#include <windows.h>

#include <optional>

#include "chromewindow.h"
#include "config.h"
#include "debuglog.h"
#include "inputhook.h"
#include "uia.h"

namespace {

constexpr UINT_PTR kTimerId = 0x68764254;  // 'hvBT'
// Non-null while a dwell timer is armed on that top-level window.
HWND timer_window = nullptr;
// Screen position of the last WM_MOUSEMOVE handled by OnHoverMove.
// Windows posts a synthetic same-position WM_MOUSEMOVE to the window under
// the cursor whenever the HWND arrangement beneath it may have changed
// (https://devblogs.microsoft.com/oldnewthing/20031001-00/?p=42343), and a
// tab switch does exactly that by showing/hiding
// `Chrome_RenderWidgetHostHWND`. Chromium drops such moves too, see
// `HWNDMessageHandler::OnMouseRange` in ui/views/win/hwnd_message_handler.cc.
std::optional<POINT> last_move_point;
// Set by `SuspendHover`.
std::optional<POINT> suspended_at;

bool IsAnyMouseButtonPressed() {
  return IsKeyPressed(VK_LBUTTON) || IsKeyPressed(VK_RBUTTON) ||
         IsKeyPressed(VK_MBUTTON);
}

void CALLBACK TimerProc(HWND hwnd, UINT, UINT_PTR event_id, DWORD) {
  // SetTimer is periodic, not one-shot; kill it immediately so a dwell only
  // ever fires once, before any of the checks below can early-return.
  KillTimer(hwnd, event_id);
  // KillTimer does not flush a WM_TIMER already generated, so a stale fire
  // for a previously canceled window may still land here; do not clobber the
  // bookkeeping of a timer since armed on another window.
  if (timer_window == hwnd) {
    timer_window = nullptr;
  }

  // A stale fire may also land after a wheel switch already canceled the
  // timer; hover stays suspended until real cursor movement, so activating
  // here would revert the switch.
  if (suspended_at) {
    return;
  }

  // The timer firing only proves the mouse went quiet; the window, cursor,
  // and capture state must all be re-checked here since they may have
  // changed since the timer was armed.
  if (IsAnyMouseButtonPressed() || GetCapture() != nullptr) {
    return;
  }

  POINT pt;
  if (!GetCursorPos(&pt)) {
    return;
  }

  if (GetChromeRootWindowAt(pt) != hwnd) {
    return;
  }

  if (GetForegroundWindow() != hwnd) {
    if (IsDebugLogEnabled() && IsOnTabBar(pt)) {
      DebugLog(L"Hover at {}: the window isn't in the foreground",
               PointText(pt));
    }
    return;
  }

  const auto hit = FindTabAt(pt);
  if (!hit || hit->on_close_button) {
    return;
  }

  if (SelectTab(*hit)) {
    DebugLog(L"Hover at {}: switched to the tab", PointText(pt));
  }
}

}  // namespace

void OnHoverMove(const MOUSEHOOKSTRUCT& mouse) {
  if (!config.hover_tab) {
    return;
  }

  // A same-position move is synthetic (see `last_move_point`), not
  // hover intent; leave any pending dwell untouched.
  if (last_move_point && last_move_point->x == mouse.pt.x &&
      last_move_point->y == mouse.pt.y) {
    return;
  }
  last_move_point = mouse.pt;

  if (suspended_at) {
    if (!IsPastDragDistance(*suspended_at, mouse.pt, mouse.hwnd)) {
      return;
    }
    suspended_at.reset();
  }

  if (IsAnyMouseButtonPressed() || GetCapture() != nullptr) {
    CancelHover();
    return;
  }

  // Moves over web content target the Chrome_RenderWidgetHostHWND child, so
  // this class gate keeps the hot path off the page area entirely with no
  // UIA involvement; tab-strip moves target the Chrome_WidgetWin_* frame
  // itself.
  if (!IsChromeWindow(mouse.hwnd)) {
    CancelHover();
    return;
  }

  const HWND root = GetAncestor(mouse.hwnd, GA_ROOT);
  if (!root) {
    CancelHover();
    return;
  }

  if (root != timer_window) {
    CancelHover();
  }

  // Re-issuing SetTimer with the same hwnd/id restarts the countdown, which
  // is exactly the stationary-dwell semantics: any movement resets the
  // clock. A zero delay is clamped by the system to USER_TIMER_MINIMUM.
  if (SetTimer(root, kTimerId, config.hover_tab_delay, TimerProc)) {
    timer_window = root;
  } else {
    timer_window = nullptr;
  }
}

void CancelHover() {
  if (!timer_window) {
    return;
  }
  KillTimer(timer_window, kTimerId);
  timer_window = nullptr;
}

void SuspendHover(POINT pt) {
  suspended_at = pt;
}
