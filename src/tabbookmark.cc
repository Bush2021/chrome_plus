#include "tabbookmark.h"

#include <windows.h>

#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

#include "config.h"
#include "inputhook.h"
#include "uia.h"
#include "utils.h"

namespace {

constexpr UINT kDefaultDpi = 96;
POINT lbutton_down_point = {-1, -1};
POINT mbutton_down_point = {-1, -1};

constexpr UINT_PTR kHoverTabTimerId = 0x68764254;  // 'hvBT'
// Non-null while a dwell timer is armed on that top-level window.
HWND hover_tab_root = nullptr;
// Screen position of the last WM_MOUSEMOVE handled by HandleHoverTab.
// Windows posts a synthetic same-position WM_MOUSEMOVE to the window under
// the cursor whenever the HWND arrangement beneath it may have changed
// (https://devblogs.microsoft.com/oldnewthing/20031001-00/?p=42343), and a
// tab switch does exactly that by showing/hiding
// `Chrome_RenderWidgetHostHWND`. Chromium drops such moves too, see
// `HWNDMessageHandler::OnMouseRange` in ui/views/win/hwnd_message_handler.cc.
std::optional<POINT> last_hover_move_point;
// Anchor of the last wheel-driven tab switch. While set, hover activation is
// suspended: rolling the wheel nudges the cursor a pixel or two, which would
// otherwise re-arm the dwell and select the tab still under the cursor,
// reverting the switch the user just made. Cleared once the cursor travels
// beyond the jitter threshold.
std::optional<POINT> wheel_switch_point;
// Whether the wheel switched tabs with the right button held, whose release
// then opens no menu.
bool wheel_tab_ing_with_rbutton = false;

// Whether closing the tab under the cursor would close the window.
bool ClosesLastTab(const TabHitResult& hit) {
  return hit.tab_count == 1 && hit.tab_to_close;
}

// Closing the only tab this way leaves the window open.
void ReplaceLastTab(HWND hwnd) {
  ExecuteCommand(IDC_NEW_TAB, hwnd);
  ExecuteCommand(IDC_WINDOW_CLOSE_OTHER_TABS, hwnd);
}

// Logs a gesture left to Chrome with what was under the cursor, so a report
// shows why a tab gesture missed. Gestures over web content aren't logged:
// they are most clicks, and never Chrome++'s.
void LogPassedGesture(std::wstring_view gesture,
                      POINT pt,
                      std::wstring_view reason) {
  if (!IsDebugLogEnabled()) {
    return;
  }
  const std::wstring under = DescribeElementAt(pt);
  if (!under.empty()) {
    DebugLog(L"{} at {}: {}, passed to Chrome. Under the cursor: {}", gesture,
             PointText(pt), reason, under);
  }
}

// `HandleBookmark` sees every left click in Chrome, so only clicks on the
// bookmark bar or a menu are logged.
void LogPassedBookmark(POINT pt, std::wstring_view reason) {
  if (!IsDebugLogEnabled()) {
    return;
  }
  const std::wstring under = DescribeElementAt(pt);
  if (under.contains(L"Bookmark") || under.contains(L"MenuItemView")) {
    DebugLog(L"Bookmark at {}: {}, passed to Chrome. Under the cursor: {}",
             PointText(pt), reason, under);
  }
}

// A message swallowed because it finishes a gesture Chrome++ already acted on.
// One that belonged to the next gesture would show up as a click Chrome
// ignored, so each is logged.
bool Swallow(std::wstring_view message, POINT pt, std::wstring_view after) {
  DebugLog(L"{} at {}: swallowed after {}", message, PointText(pt), after);
  return true;
}

constexpr wchar_t kAfterClose[] = L"the tab close";

// One turn of the wheel or one touchpad scroll sends dozens of events. A wheel
// event is logged when its outcome differs from the previous event's or the
// wheel rested for half a second, so a scroll gets one line.
bool IsNewWheelOutcome(std::wstring_view outcome) {
  constexpr ULONGLONG kScrollGapMs = 500;
  static ULONGLONG last_ticks = 0;
  static std::wstring last_outcome;
  const ULONGLONG now = GetTickCount64();
  const bool is_new =
      now - last_ticks > kScrollGapMs || outcome != last_outcome;
  last_ticks = now;
  last_outcome = outcome;
  return is_new;
}

// Smooth wheels and touchpads send one turn in many small steps. Returns how
// many whole notches `delta` completes, positive away from the person.
// (`BrowserRootView::OnMouseWheel` in
// chrome/browser/ui/views/frame/browser_root_view.cc)
int TakeWheelNotches(int delta) {
  // Chrome forgets the rest of a notch when the mouse leaves instead.
  constexpr ULONGLONG kMaxPauseMs = 1000;
  static int turned = 0;
  static ULONGLONG last_ticks = 0;
  const ULONGLONG now = GetTickCount64();
  if ((turned > 0) != (delta > 0) || now - last_ticks > kMaxPauseMs) {
    turned = 0;
  }
  last_ticks = now;
  turned += delta;
  const int notches = turned / WHEEL_DELTA;
  turned %= WHEEL_DELTA;
  return notches;
}

bool IsAnyMouseButtonPressed() {
  return IsKeyPressed(VK_LBUTTON) || IsKeyPressed(VK_RBUTTON) ||
         IsKeyPressed(VK_MBUTTON);
}

// https://github.com/Bush2021/chrome_plus/issues/226
UINT GetWindowDpiSafe(HWND hwnd) {
  // `GetDpiForWindow` requires Windows 10, version 1607 or later.
  const HMODULE user32 = GetModuleHandleW(L"user32.dll");
  if (!user32) {
    return kDefaultDpi;
  }
  using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
  const auto fn = reinterpret_cast<GetDpiForWindowFn>(
      GetProcAddress(user32, "GetDpiForWindow"));
  if (!fn) {
    return kDefaultDpi;
  }
  const UINT dpi = fn(hwnd);
  return dpi ? dpi : kDefaultDpi;
}

void CancelHoverTabTimer() {
  if (!hover_tab_root) {
    return;
  }
  KillTimer(hover_tab_root, kHoverTabTimerId);
  hover_tab_root = nullptr;
}

void CALLBACK HoverTabTimerProc(HWND hwnd, UINT, UINT_PTR event_id, DWORD) {
  // SetTimer is periodic, not one-shot; kill it immediately so a dwell only
  // ever fires once, before any of the checks below can early-return.
  KillTimer(hwnd, event_id);
  // KillTimer does not flush a WM_TIMER already generated, so a stale fire
  // for a previously canceled window may still land here; do not clobber the
  // bookkeeping of a timer since armed on another window.
  if (hover_tab_root == hwnd) {
    hover_tab_root = nullptr;
  }

  // A stale fire may also land after a wheel switch already canceled the
  // timer; hover stays suspended until real cursor movement, so activating
  // here would revert the switch.
  if (wheel_switch_point) {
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

  const auto hit = FindTabHitResult(pt, false, true);
  if (!hit || hit->on_close_button) {
    return;
  }

  if (SelectTab(*hit)) {
    DebugLog(L"Hover at {}: switched to the tab", PointText(pt));
  }
}

void HandleHoverTab(const MOUSEHOOKSTRUCT* pmouse) {
  if (!config.IsHoverTab()) {
    return;
  }

  // A same-position move is synthetic (see `last_hover_move_point`), not
  // hover intent; leave any pending dwell untouched.
  if (last_hover_move_point && last_hover_move_point->x == pmouse->pt.x &&
      last_hover_move_point->y == pmouse->pt.y) {
    return;
  }
  last_hover_move_point = pmouse->pt;

  if (wheel_switch_point) {
    // Scale by DPI the same way as the drag threshold in `HandleDrag`.
    constexpr UINT kWheelJitterThreshold = 8;
    const UINT dx = std::abs(pmouse->pt.x - wheel_switch_point->x);
    const UINT dy = std::abs(pmouse->pt.y - wheel_switch_point->y);
    const UINT dpi = GetWindowDpiSafe(pmouse->hwnd);
    const UINT threshold = MulDiv(kWheelJitterThreshold, dpi, kDefaultDpi);
    if (dx <= threshold && dy <= threshold) {
      return;
    }
    wheel_switch_point.reset();
  }

  if (IsAnyMouseButtonPressed() || GetCapture() != nullptr) {
    CancelHoverTabTimer();
    return;
  }

  // Moves over web content target the Chrome_RenderWidgetHostHWND child, so
  // this class gate keeps the hot path off the page area entirely with no
  // UIA involvement; tab-strip moves target the Chrome_WidgetWin_* frame
  // itself.
  if (!IsChromeWindow(pmouse->hwnd)) {
    CancelHoverTabTimer();
    return;
  }

  const HWND root = GetAncestor(pmouse->hwnd, GA_ROOT);
  if (!root) {
    CancelHoverTabTimer();
    return;
  }

  if (root != hover_tab_root) {
    CancelHoverTabTimer();
  }

  // Re-issuing SetTimer with the same hwnd/id restarts the countdown, which
  // is exactly the stationary-dwell semantics: any movement resets the
  // clock. A zero delay is clamped by the system to USER_TIMER_MINIMUM.
  if (SetTimer(root, kHoverTabTimerId, config.GetHoverTabDelay(),
               HoverTabTimerProc)) {
    hover_tab_root = root;
  } else {
    hover_tab_root = nullptr;
  }
}

// Use the mouse wheel to switch tabs
bool HandleMouseWheel(LPARAM lParam, const MOUSEHOOKSTRUCT* pmouse) {
  if (!config.IsWheelTab() && !config.IsWheelTabWhenPressRightButton()) {
    return false;
  }

  const auto* pwheel = reinterpret_cast<const MOUSEHOOKSTRUCTEX*>(lParam);
  const int delta = GET_WHEEL_DELTA_WPARAM(pwheel->mouseData);

  auto switch_tabs = [&](HWND hwnd, std::wstring_view where) {
    const int notches = TakeWheelNotches(delta);
    for (int i = 0; i < std::abs(notches); ++i) {
      ExecuteCommand(
          notches > 0 ? IDC_SELECT_PREVIOUS_TAB : IDC_SELECT_NEXT_TAB, hwnd);
    }
    if (notches != 0) {
      // Suspend hover re-arm until real cursor movement (see
      // `wheel_switch_point`).
      wheel_switch_point = pmouse->pt;
      // Only a switch with the right button held keeps its menu closed (#198).
      wheel_tab_ing_with_rbutton = IsKeyPressed(VK_RBUTTON);
    }
    const std::wstring_view direction = notches > 0 ? L"previous" : L"next";
    if (notches != 0 && IsDebugLogEnabled() &&
        IsNewWheelOutcome(std::wstring(where) + std::wstring(direction))) {
      DebugLog(L"Wheel at {} {}: {} tab", PointText(pmouse->pt), where,
               direction);
    }
    return true;
  };

  // If it is used to switch tabs when the right button is held.
  if (config.IsWheelTabWhenPressRightButton() && IsKeyPressed(VK_RBUTTON)) {
    if (const HWND window = GetTopWnd(GetFocus())) {
      return switch_tabs(window, L"with the right button held");
    }
  }

  // If the mouse wheel is used to switch tabs when the mouse is on the tab bar.
  if (config.IsWheelTab()) {
    if (IsOnTabBar(pmouse->pt)) {
      // The wheel also turns over a window that isn't in front.
      return switch_tabs(GetChromeRootWindowAt(pmouse->pt),
                         L"on the tab strip");
    }
    if (IsDebugLogEnabled() && IsNewWheelOutcome(L"passed")) {
      LogPassedGesture(L"Wheel", pmouse->pt, L"not on the tab strip");
    }
  }

  return false;
}

// Double-click to close tab.
bool HandleDoubleClick(const MOUSEHOOKSTRUCT* pmouse) {
  if (!config.IsDoubleClickClose()) {
    return false;
  }

  const POINT pt = pmouse->pt;
  HWND hwnd = WindowFromPoint(pt);
  const auto hit = FindTabHitResult(pt, config.IsKeepLastTab(), true);
  if (!hit || hit->on_close_button) {
    LogPassedGesture(L"Double-click", pt,
                     hit ? L"on the close button" : L"not on a tab");
    return false;
  }
  if (config.IsKeepLastTab() && hit->tab_to_close != hit->tab) {
    // The command below would close the tab that Chrome selected instead.
    DebugLog(L"Double-click at {}: the tab is closing already", PointText(pt));
    return true;
  }
  NoteClosingTab(hit->tab_to_close);
  if (ClosesLastTab(*hit)) {
    ReplaceLastTab(hwnd);
    DebugLog(L"Double-click at {}: replaced the last tab with a new one",
             PointText(pt));
  } else {
    ExecuteCommand(IDC_CLOSE_TAB, hwnd);
    DebugLog(L"Double-click at {}: closed the tab", PointText(pt));
  }
  return true;
}

// Right-click to close tab (Hold Shift to show the original menu).
bool HandleRightClick(const MOUSEHOOKSTRUCT* pmouse) {
  if (IsKeyPressed(VK_SHIFT) || !config.IsRightClickClose()) {
    return false;
  }

  const POINT pt = pmouse->pt;
  HWND hwnd = WindowFromPoint(pt);
  const auto hit = FindTabHitResult(pt, config.IsKeepLastTab(), false);
  if (!hit) {
    LogPassedGesture(L"Right-click", pt, L"not on a tab");
    return false;
  }
  NoteClosingTab(hit->tab_to_close);
  if (ClosesLastTab(*hit)) {
    ReplaceLastTab(hwnd);
    DebugLog(L"Right-click at {}: replaced the last tab with a new one",
             PointText(pt));
  } else {
    // The injected middle click carries `GetMagicCode()`, so `MouseProc`
    // passes it to Chrome instead of handling it again.
    SendKey({VK_MBUTTON});
    DebugLog(L"Right-click at {}: sent a middle click to close the tab",
             PointText(pt));
  }
  return true;
}

// Preserve the last tab when the middle button is clicked on the tab.
bool HandleMiddleClick(const MOUSEHOOKSTRUCT* pmouse) {
  if (!config.IsKeepLastTab()) {
    return false;
  }

  const POINT pt = pmouse->pt;
  HWND hwnd = WindowFromPoint(pt);
  const auto hit = FindTabHitResult(pt, config.IsKeepLastTab(), false);
  if (!hit) {
    LogPassedGesture(L"Middle click", pt, L"not on a tab");
    return false;
  }
  // Chrome closes a tab only when the button goes down and up on it
  // (`Tab::OnMouseReleased` in chrome/browser/ui/views/tabs/tab.cc).
  RECT rect;
  if (FAILED(hit->tab->get_CurrentBoundingRectangle(&rect)) ||
      !PtInRect(&rect, mbutton_down_point)) {
    LogPassedGesture(L"Middle click", pt, L"the button went down elsewhere");
    return false;
  }

  NoteClosingTab(hit->tab_to_close);
  if (ClosesLastTab(*hit)) {
    ReplaceLastTab(hwnd);
    DebugLog(L"Middle click at {}: replaced the last tab with a new one",
             PointText(pt));
    return true;
  }
  DebugLog(L"Middle click at {}: {} tabs, passed to Chrome", PointText(pt),
           hit->tab_count);
  return false;
}

bool HandleCloseButton(const MOUSEHOOKSTRUCT* pmouse) {
  if (!config.IsKeepLastTab()) {
    return false;
  }

  const POINT pt = pmouse->pt;
  HWND hwnd = WindowFromPoint(pt);
  const auto hit = FindTabHitResult(pt, config.IsKeepLastTab(), true);
  if (!hit || !hit->on_close_button) {
    return false;
  }
  NoteClosingTab(hit->tab_to_close);
  if (!ClosesLastTab(*hit)) {
    DebugLog(L"Close button at {}: {} tabs, passed to Chrome", PointText(pt),
             hit->tab_count);
    return false;
  }
  ReplaceLastTab(hwnd);
  DebugLog(L"Close button at {}: replaced the last tab with a new one",
           PointText(pt));
  return true;
}

// Check if mouse movement is a drag operation.
// Since `MouseProc` hook doesn't handle any drag-related events,
// this detection can return early to avoid interference.
bool HandleDrag(const MOUSEHOOKSTRUCT* pmouse) {
  // https://source.chromium.org/chromium/chromium/src/+/main:ui/views/view.cc;l=127;drc=f67ec84a19893049f899352c79fa990872da2ff7
  constexpr UINT kDragThreshold = 8;
  const UINT dx = std::abs(pmouse->pt.x - lbutton_down_point.x);
  const UINT dy = std::abs(pmouse->pt.y - lbutton_down_point.y);
  if (dx <= kDragThreshold && dy <= kDragThreshold) {
    return false;
  }

  const UINT dpi = GetWindowDpiSafe(WindowFromPoint(pmouse->pt));
  // We scale it manually since `GetSystemMetricsForDpi` does not work for some
  // reason, see https://github.com/AvaloniaUI/Avalonia/issues/12112
  const UINT threshold = MulDiv(kDragThreshold, dpi, kDefaultDpi);
  const bool is_drag = (dx > threshold || dy > threshold);
  if (is_drag && config.GetBookmarkNewTabMode() != 0) {
    LogPassedBookmark(pmouse->pt, L"a drag of " + std::to_wstring(dx) + L"," +
                                      std::to_wstring(dy) + L" px");
  }
  return is_drag;
}

// Open bookmarks in a new tab.
bool HandleBookmark(const MOUSEHOOKSTRUCT* pmouse) {
  const int mode = config.GetBookmarkNewTabMode();
  if (IsKeyPressed(VK_CONTROL) || IsKeyPressed(VK_SHIFT) || mode == 0) {
    return false;
  }

  const POINT pt = pmouse->pt;
  if (!IsOnBookmark(pt)) {
    LogPassedBookmark(pt, L"not a bookmark that opens a page");
    return false;
  }

  if (config.IsNewTabDisable() &&
      IsOnNewTab(GetForegroundWindow(), config.GetDisableTabNames())) {
    DebugLog(L"Bookmark at {}: on the New Tab page, passed to Chrome",
             PointText(pt));
    return false;
  }

  // The middle-click below carries no coordinates, so Windows fires it at the
  // live cursor. The cursor can drift off `pt` between the mouse-up and this
  // injection when the hand keeps moving after release, which in a vertical
  // bookmark menu lands the click on the adjacent item. Re-anchor to the
  // validated point so the click opens the bookmark that was actually under
  // the cursor on release.
  SetCursorPos(pt.x, pt.y);
  if (mode == 1) {
    SendKey({VK_SHIFT, VK_MBUTTON});
  } else if (mode == 2) {
    SendKey({VK_MBUTTON});
  }
  DebugLog(L"Bookmark at {}: sent a {}middle click", PointText(pt),
           mode == 1 ? L"Shift+" : L"");
  return true;
}

// Mouse handler for tab and bookmark operations
bool TabBookmarkMouseHandler(WPARAM wParam, LPARAM lParam) {
  PMOUSEHOOKSTRUCT pmouse = reinterpret_cast<PMOUSEHOOKSTRUCT>(lParam);

  // Set when a tab-closing handler succeeds. While active, subsequent messages
  // in the same click sequence are swallowed to prevent Windows' consecutive
  // DBLCLK messages from closing extra tabs or crashing vertical tabs.
  // Cleared on the next button-down of the same button. The NC variants must
  // clear too: caption gestures (drag, caption buttons) start with
  // `WM_NCLBUTTONDOWN`, and a flag that only `WM_LBUTTONDOWN` clears outlives
  // the close gesture and swallows the next gesture's `WM_LBUTTONUP` -- a dead
  // first click on caption buttons, or a window that keeps dragging after
  // release (#280).
  static bool closing_tab_by_dblclk = false;
  static bool closing_tab_by_middle = false;
  static bool closing_tab_by_right = false;
  // Windows pairs two nearby clicks into one double-click by time and distance
  // alone, even when the first landed on the new-tab button (or other non-tab
  // chrome) and the second on a tab that shifted under the cursor. Only treat
  // DBLCLK as close when the preceding LBUTTONDOWN was on a tab body (#280).
  static bool last_lbutton_down_on_tab = false;

  switch (wParam) {
    case WM_MOUSEMOVE:
      HandleHoverTab(pmouse);
      return false;
    case WM_LBUTTONDOWN:
    case WM_NCLBUTTONDOWN:
      CancelHoverTabTimer();
      closing_tab_by_dblclk = false;
      last_lbutton_down_on_tab = false;
      if (wParam == WM_LBUTTONDOWN) {
        // Simply record the position of `LBUTTONDOWN` for drag detection
        lbutton_down_point = pmouse->pt;
        // Gate on the config so clicks pay the UIA hit test only when
        // double-click close can consume the result.
        if (config.IsDoubleClickClose()) {
          const auto hit = FindTabHitResult(pmouse->pt, false, true);
          last_lbutton_down_on_tab = hit && !hit->on_close_button;
        }
      }
      return false;
    case WM_MBUTTONDOWN:
    case WM_NCMBUTTONDOWN:
      CancelHoverTabTimer();
      mbutton_down_point = pmouse->pt;
      closing_tab_by_middle = false;
      return false;
    case WM_RBUTTONDOWN:
    case WM_NCRBUTTONDOWN:
      CancelHoverTabTimer();
      closing_tab_by_right = false;
      return false;
    case WM_LBUTTONUP:
      if (closing_tab_by_dblclk) {
        return Swallow(L"WM_LBUTTONUP", pmouse->pt, kAfterClose);
      }
      if (HandleDrag(pmouse)) {
        return false;
      } else if (HandleBookmark(pmouse)) {
        return true;
      } else if (HandleCloseButton(pmouse)) {
        closing_tab_by_dblclk = true;
        return true;
      }
      return false;
    case WM_NCLBUTTONUP:
      // The trailing UP of a double-click close arrives as an NC message when
      // the close leaves caption area (empty tab strip) under the cursor;
      // swallow it like the client-area UP. Any later NC UP belongs to a new
      // gesture whose button-down already cleared the flag.
      return closing_tab_by_dblclk &&
             Swallow(L"WM_NCLBUTTONUP", pmouse->pt, kAfterClose);
    case WM_RBUTTONUP:
      if (closing_tab_by_right) {
        return Swallow(L"WM_RBUTTONUP", pmouse->pt, kAfterClose);
      }
      if (wheel_tab_ing_with_rbutton) {
        // Swallow the first RBUTTONUP that follows a wheel-based tab switch to
        // suppress Chrome's context menu; the RBUTTONUP arrives after
        // WM_MOUSEWHEEL.
        wheel_tab_ing_with_rbutton = false;
        return Swallow(L"WM_RBUTTONUP", pmouse->pt,
                       L"the wheel tab switch, so no context menu");
      } else if (HandleRightClick(pmouse)) {
        closing_tab_by_right = true;
        return true;
      }
      return false;
    case WM_MOUSEWHEEL:
      // An explicit wheel switch inside the dwell window must not be
      // overridden by the pending hover activation.
      CancelHoverTabTimer();
      return HandleMouseWheel(lParam, pmouse);
    case WM_LBUTTONDBLCLK:
      if (closing_tab_by_dblclk) {
        // Windows generates consecutive WM_LBUTTONDBLCLK for rapid clicks
        // at the same position (no WM_LBUTTONDOWN in between). Swallow
        // them to ensure one double-click gesture closes exactly one tab.
        return Swallow(L"WM_LBUTTONDBLCLK", pmouse->pt, kAfterClose);
      }
      // Require the first click of the double-click pair to be on a tab.
      // Otherwise "new tab, then a quick click on a tab" becomes a system
      // DBLCLK and would close that tab.
      if (!last_lbutton_down_on_tab) {
        if (config.IsDoubleClickClose()) {
          LogPassedGesture(L"Double-click", pmouse->pt,
                           L"the first click wasn't on a tab");
        }
        return false;
      }
      if (HandleDoubleClick(pmouse)) {
        // Swallow the double-click so Chrome does not process it on the
        // now-destroyed tab (prevents crash on vertical tabs, issue #220).
        // Also keep the flag active to suppress the following WM_LBUTTONUP
        // (orphan UP in the DOWN-UP-DBLCLK-UP sequence) and any further
        // consecutive DBLCLK messages from rapid clicking.
        closing_tab_by_dblclk = true;
        return true;
      }
      return false;
    case WM_MBUTTONUP:
      if (closing_tab_by_middle) {
        return Swallow(L"WM_MBUTTONUP", pmouse->pt, kAfterClose);
      }
      if (HandleMiddleClick(pmouse)) {
        closing_tab_by_middle = true;
        return true;
      }
      return false;
    case WM_MBUTTONDBLCLK:
      mbutton_down_point = pmouse->pt;
      return closing_tab_by_middle &&
             Swallow(L"WM_MBUTTONDBLCLK", pmouse->pt, kAfterClose);
    case WM_RBUTTONDBLCLK:
      return closing_tab_by_right &&
             Swallow(L"WM_RBUTTONDBLCLK", pmouse->pt, kAfterClose);
  }
  return false;
}

bool HandleKeepTab(WPARAM wParam, LPARAM lParam) {
  if (!config.IsKeepLastTab()) {
    return false;
  }

  // AltGr holds down Ctrl and Alt: with W it types a letter on some layouts.
  if ((wParam != 'W' && wParam != VK_F4) || !IsKeyPressed(VK_CONTROL) ||
      IsKeyPressed(VK_SHIFT) || IsKeyPressed(VK_MENU)) {
    return false;
  }

  HWND foreground = GetForegroundWindow();
  HWND root_owner = GetAncestor(foreground, GA_ROOTOWNER);
  HWND hwnd = root_owner ? root_owner : foreground;

  const auto tabs = FindOpenTabs(hwnd);
  const wchar_t* key = wParam == 'W' ? L"Ctrl+W" : L"Ctrl+F4";

  // No tabs means this may be a popup or extension window without
  // visible tab UI. Do not apply keep-last-tab; let Chrome handle the close
  // normally.
  if (!tabs || tabs->count == 0) {
    DebugLog(L"{}: no tab strip in the window, passed to Chrome", key);
    return false;
  }

  // Chrome closes one tab however long the keys are held (`IsCommandRepeatable`
  // in chrome/browser/ui/accelerator_table.cc), but only when Windows marks the
  // repeats. In fullscreen the page comes first, and it can use each of them.
  if (HIWORD(lParam) & KF_REPEAT) {
    return tabs->count == 1 || !IsWindowFullScreen(hwnd);
  }

  NoteClosingTab(tabs->selected);
  if (tabs->count > 1) {
    DebugLog(L"{}: {} tabs, passed to Chrome", key, tabs->count);
    return false;
  }

  ReplaceLastTab(hwnd);
  DebugLog(L"{}: replaced the last tab with a new one", key);
  return true;
}

bool HandleOpenUrlNewTab(WPARAM wParam, LPARAM lParam) {
  const int mode = config.GetOpenUrlNewTabMode();
  // With one of these keys, Enter opens a new window or tab, or adds `.com`.
  if (mode == 0 || wParam != VK_RETURN || IsKeyPressed(VK_MENU) ||
      IsKeyPressed(VK_CONTROL) || IsKeyPressed(VK_SHIFT)) {
    return false;
  }

  if (!IsOmniboxFocused()) {
    DebugLog(L"Enter: not in the address bar, passed to Chrome");
    return false;
  }

  if (HIWORD(lParam) & KF_REPEAT) {
    return true;
  }

  if (config.IsNewTabDisable() &&
      IsOnNewTab(GetForegroundWindow(), config.GetDisableTabNames())) {
    DebugLog(
        L"Enter in the address bar: on the New Tab page, passed to Chrome");
    return false;
  }

  if (mode == 1) {
    SendKey({VK_MENU, VK_RETURN});
  } else if (mode == 2) {
    SendKey({VK_SHIFT, VK_MENU, VK_RETURN});
  }
  DebugLog(L"Enter in the address bar: sent {}",
           mode == 1 ? L"Alt+Enter" : L"Shift+Alt+Enter");
  return true;
}

// Keyboard handler for tab and bookmark operations
bool TabBookmarkKeyboardHandler(WPARAM wParam, LPARAM lParam) {
  // Only handle key down events
  if (lParam & 0x80000000) {
    return false;
  }

  // Keyboard tab switching or typing during the dwell window supersedes
  // hover intent.
  CancelHoverTabTimer();

  return HandleKeepTab(wParam, lParam) || HandleOpenUrlNewTab(wParam, lParam);
}

}  // namespace

void TabBookmark() {
  RegisterMouseHandler(TabBookmarkMouseHandler, HandlerPriority::kNormal);
  RegisterKeyboardHandler(TabBookmarkKeyboardHandler, HandlerPriority::kNormal);
}
