#include "tabbookmark.h"

#include <windows.h>

#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "config.h"
#include "inputhook.h"
#include "tabstrip.h"
#include "uia.h"
#include "utils.h"

namespace {

constexpr UINT kDefaultDpi = 96;

// Why Chrome doesn't get the rest of a press.
constexpr std::wstring_view kAfterClose = L"the tab close";
constexpr std::wstring_view kAfterWheel =
    L"the wheel tab switch, so no context menu";

// A press of a mouse button, from the button going down until it next goes
// down. That starts a new press over the title bar too: messages swallowed past
// it would leave a dead click on a caption button, or a window that keeps
// dragging after release (#280).
struct Press {
  POINT point = {-1, -1};
  // The tab under the cursor then. Empty when there was none.
  TabId tab;
  bool on_close_button = false;
  // Set once Chrome++ has acted on the press. Chrome gets no more messages of
  // it, nor double-clicks that go on from it: quick clicks would close more
  // tabs, or crash a Chrome with vertical tabs (#220).
  std::wstring_view done;
};

Press left_press;
Press middle_press;
Press right_press;
// Windows pairs two clicks into a double-click by time and distance alone, even
// when the first was on the new-tab button and the second on a tab that moved
// under the cursor (#280).
bool double_click_began_on_tab = false;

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

// Looks for the tab only when `needs_tab`, so that other clicks don't pay for
// the search.
Press PressAt(POINT pt, bool needs_tab) {
  Press press{.point = pt};
  if (needs_tab) {
    if (auto hit = FindTabAt(pt)) {
      press.tab = std::move(hit->id);
      press.on_close_button = hit->on_close_button;
    }
  }
  return press;
}

// Closing the only tab this way leaves the window open.
void ReplaceLastTab(HWND hwnd) {
  ExecuteCommand(IDC_NEW_TAB, hwnd);
  ExecuteCommand(IDC_WINDOW_CLOSE_OTHER_TABS, hwnd);
}

// What a click to close `tab` closes. Only `keep_last_tab` has to know.
TabClose CloseAt(POINT pt, const TabId& tab) {
  return config.IsKeepLastTab() ? WhatCloses(GetChromeRootWindowAt(pt), tab)
                                : TabClose{};
}

// Notes what `close` closes. Returns whether that was the last tab, which this
// replaces.
bool ReplaceIfLast(const TabClose& close, std::wstring_view gesture, POINT pt) {
  if (!close.tab) {
    return false;
  }
  NoteClosingTab(*close.tab);
  if (close.open_tabs != 1) {
    return false;
  }
  ReplaceLastTab(WindowFromPoint(pt));
  DebugLog(L"{} at {}: replaced the last tab with a new one", gesture,
           PointText(pt));
  return true;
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

  const auto hit = FindTabAt(pt);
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
      if (IsKeyPressed(VK_RBUTTON)) {
        right_press.done = kAfterWheel;
      }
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
bool HandleDoubleClick(const Press& press) {
  if (!config.IsDoubleClickClose()) {
    return false;
  }

  const POINT pt = press.point;
  if (!double_click_began_on_tab || press.tab.empty() ||
      press.on_close_button) {
    LogPassedGesture(L"Double-click", pt,
                     !double_click_began_on_tab
                         ? L"the first click wasn't on a tab"
                     : press.tab.empty() ? L"not on a tab"
                                         : L"on the close button");
    return false;
  }
  const TabClose close = CloseAt(pt, press.tab);
  if (config.IsKeepLastTab() && close.tab != press.tab) {
    // The command below would close the tab that Chrome selected instead.
    DebugLog(L"Double-click at {}: the tab is closing already", PointText(pt));
    return true;
  }
  if (!ReplaceIfLast(close, L"Double-click", pt)) {
    ExecuteCommand(IDC_CLOSE_TAB, WindowFromPoint(pt));
    DebugLog(L"Double-click at {}: closed the tab", PointText(pt));
  }
  return true;
}

// Right-click to close tab (Hold Shift to show the original menu).
bool HandleRightClick(const Press& press, POINT pt) {
  if (IsKeyPressed(VK_SHIFT) || !config.IsRightClickClose()) {
    return false;
  }

  const auto hit = FindTabAt(pt);
  if (!hit) {
    LogPassedGesture(L"Right-click", pt, L"not on a tab");
    return false;
  }
  if (hit->id != press.tab) {
    LogPassedGesture(L"Right-click", pt, L"the button went down elsewhere");
    return false;
  }
  if (!ReplaceIfLast(CloseAt(pt, hit->id), L"Right-click", pt)) {
    // The injected middle click carries `GetMagicCode()`, so `MouseProc`
    // passes it to Chrome instead of handling it again.
    SendKey({VK_MBUTTON});
    DebugLog(L"Right-click at {}: sent a middle click to close the tab",
             PointText(pt));
  }
  return true;
}

// Preserve the last tab when the middle button is clicked on the tab.
bool HandleMiddleClick(const Press& press, POINT pt) {
  if (!config.IsKeepLastTab()) {
    return false;
  }

  const auto hit = FindTabAt(pt);
  if (!hit) {
    LogPassedGesture(L"Middle click", pt, L"not on a tab");
    return false;
  }
  // Chrome closes a tab only when the button goes down and up on it
  // (`Tab::OnMouseReleased` in chrome/browser/ui/views/tabs/tab.cc).
  if (hit->id != press.tab) {
    LogPassedGesture(L"Middle click", pt, L"the button went down elsewhere");
    return false;
  }

  const TabClose close = CloseAt(pt, hit->id);
  if (ReplaceIfLast(close, L"Middle click", pt)) {
    return true;
  }
  DebugLog(L"Middle click at {}: {} tabs, passed to Chrome", PointText(pt),
           close.open_tabs);
  return false;
}

bool HandleCloseButton(const Press& press, POINT pt) {
  if (!config.IsKeepLastTab() || !press.on_close_button) {
    return false;
  }

  const auto hit = FindTabAt(pt);
  if (!hit || !hit->on_close_button || hit->id != press.tab) {
    return false;
  }
  const TabClose close = CloseAt(pt, hit->id);
  if (ReplaceIfLast(close, L"Close button", pt)) {
    return true;
  }
  DebugLog(L"Close button at {}: {} tabs, passed to Chrome", PointText(pt),
           close.open_tabs);
  return false;
}

// Check if mouse movement is a drag operation.
// Since `MouseProc` hook doesn't handle any drag-related events,
// this detection can return early to avoid interference.
bool HandleDrag(const Press& press, const MOUSEHOOKSTRUCT* pmouse) {
  // https://source.chromium.org/chromium/chromium/src/+/main:ui/views/view.cc;l=127;drc=f67ec84a19893049f899352c79fa990872da2ff7
  constexpr UINT kDragThreshold = 8;
  const UINT dx = std::abs(pmouse->pt.x - press.point.x);
  const UINT dy = std::abs(pmouse->pt.y - press.point.y);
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

  const POINT pt = pmouse->pt;
  const bool needs_tab = config.IsDoubleClickClose() || config.IsKeepLastTab();

  switch (wParam) {
    case WM_MOUSEMOVE:
      HandleHoverTab(pmouse);
      return false;
    case WM_MOUSEWHEEL:
      // An explicit wheel switch inside the dwell window must not be
      // overridden by the pending hover activation.
      CancelHoverTabTimer();
      return HandleMouseWheel(lParam, pmouse);

    case WM_LBUTTONDOWN:
      CancelHoverTabTimer();
      left_press = PressAt(pt, needs_tab);
      double_click_began_on_tab =
          !left_press.tab.empty() && !left_press.on_close_button;
      return false;
    case WM_NCLBUTTONDOWN:
      CancelHoverTabTimer();
      left_press = {.point = pt};
      double_click_began_on_tab = false;
      return false;
    case WM_LBUTTONDBLCLK:
      // Windows sends one after another for quick clicks at one point.
      if (!left_press.done.empty()) {
        return Swallow(L"WM_LBUTTONDBLCLK", pt, left_press.done);
      }
      left_press = PressAt(pt, needs_tab);
      if (!HandleDoubleClick(left_press)) {
        return false;
      }
      left_press.done = kAfterClose;
      return true;
    case WM_LBUTTONUP:
      if (!left_press.done.empty()) {
        return Swallow(L"WM_LBUTTONUP", pt, left_press.done);
      }
      if (HandleDrag(left_press, pmouse)) {
        return false;
      }
      if (HandleBookmark(pmouse)) {
        return true;
      }
      if (!HandleCloseButton(left_press, pt)) {
        return false;
      }
      left_press.done = kAfterClose;
      return true;
    case WM_NCLBUTTONUP:
      // A double-click that closes a tab can leave the title bar under the
      // cursor.
      return !left_press.done.empty() &&
             Swallow(L"WM_NCLBUTTONUP", pt, left_press.done);

    case WM_MBUTTONDBLCLK:
      if (!middle_press.done.empty()) {
        return Swallow(L"WM_MBUTTONDBLCLK", pt, middle_press.done);
      }
      [[fallthrough]];
    case WM_MBUTTONDOWN:
      CancelHoverTabTimer();
      middle_press = PressAt(pt, needs_tab);
      return false;
    case WM_NCMBUTTONDOWN:
      CancelHoverTabTimer();
      middle_press = {.point = pt};
      return false;
    case WM_MBUTTONUP:
      if (!middle_press.done.empty()) {
        return Swallow(L"WM_MBUTTONUP", pt, middle_press.done);
      }
      if (!HandleMiddleClick(middle_press, pt)) {
        return false;
      }
      middle_press.done = kAfterClose;
      return true;

    case WM_RBUTTONDBLCLK:
      if (!right_press.done.empty()) {
        return Swallow(L"WM_RBUTTONDBLCLK", pt, right_press.done);
      }
      [[fallthrough]];
    case WM_RBUTTONDOWN:
      CancelHoverTabTimer();
      right_press = PressAt(pt, config.IsRightClickClose());
      return false;
    case WM_NCRBUTTONDOWN:
      CancelHoverTabTimer();
      right_press = {.point = pt};
      return false;
    case WM_RBUTTONUP:
      if (right_press.done == kAfterWheel) {
        // A quick second click opens the menu.
        right_press = {};
        return Swallow(L"WM_RBUTTONUP", pt, kAfterWheel);
      }
      if (!right_press.done.empty()) {
        return Swallow(L"WM_RBUTTONUP", pt, right_press.done);
      }
      if (!HandleRightClick(right_press, pt)) {
        return false;
      }
      right_press.done = kAfterClose;
      return true;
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
