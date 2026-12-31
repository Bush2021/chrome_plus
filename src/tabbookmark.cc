#include "tabbookmark.h"

#include <windows.h>

#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "chromewindow.h"
#include "config.h"
#include "debuglog.h"
#include "hovertab.h"
#include "inputhook.h"
#include "postkey.h"
#include "tabstrip.h"
#include "uia_bookmark.h"
#include "uia_log.h"
#include "uia_omnibox.h"
#include "uia_tabs.h"

namespace {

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
  // it, nor left or middle double-clicks that go on from it: quick clicks would
  // close more tabs, or crash a Chrome with vertical tabs (#220).
  std::wstring_view done;
};

Press left_press;
Press middle_press;
Press right_press;
// Windows pairs two clicks into a double-click by time and distance alone, even
// when the first was on the new-tab button and the second on a tab that moved
// under the cursor (#280).
bool double_click_began_on_tab = false;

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

// The new tab deselects the one it replaces, which for others means that they
// stayed.
void NoteReplacedTab(const TabId& tab) {
  NoteClosingTab({tab, /*selected=*/false});
}

// Closing the only tab this way leaves the window open.
void ReplaceLastTab(HWND hwnd) {
  ExecuteCommand(IDC_NEW_TAB, hwnd);
  ExecuteCommand(IDC_WINDOW_CLOSE_OTHER_TABS, hwnd);
}

// What `press`, released at `pt` over `released`, closes. Only `keep_last_tab`
// has to know.
TabClose CloseAt(const Press& press, POINT pt, const TabId& released) {
  return GetConfig().keep_last_tab
             ? WhatCloses(GetChromeRootWindowAt(pt), press.tab, released)
             : TabClose{};
}

// Notes what `close` closes. Returns whether that was the last tab, which this
// replaces.
bool ReplaceIfLast(const TabClose& close, std::wstring_view gesture, POINT pt) {
  if (!close.tab) {
    return false;
  }
  if (close.open_tabs != 1) {
    NoteClosingTab(*close.tab);
    return false;
  }
  NoteReplacedTab(close.tab->id);
  ReplaceLastTab(WindowFromPoint(pt));
  DebugLog("{} at {}: replaced the last tab with a new one", gesture, pt);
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
    DebugLog("{} at {}: {}, passed to Chrome. Under the cursor: {}", gesture,
             pt, reason, under);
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
    DebugLog("Bookmark at {}: {}, passed to Chrome. Under the cursor: {}", pt,
             reason, under);
  }
}

// A message swallowed because it finishes a gesture Chrome++ already acted on.
// One that belonged to the next gesture would show up as a click Chrome
// ignored, so each is logged.
bool Swallow(std::wstring_view message, POINT pt, std::wstring_view after) {
  DebugLog("{} at {}: swallowed after {}", message, pt, after);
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

// Use the mouse wheel to switch tabs
bool HandleMouseWheel(LPARAM lParam, const MOUSEHOOKSTRUCT* pmouse) {
  if (!GetConfig().wheel_tab && !GetConfig().wheel_tab_when_press_rbutton) {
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
      SuspendHover(pmouse->pt);
      // Only a switch with the right button held keeps its menu closed (#198).
      if (IsKeyPressed(VK_RBUTTON)) {
        right_press.done = kAfterWheel;
      }
    }
    const std::wstring_view direction = notches > 0 ? L"previous" : L"next";
    if (notches != 0 && IsDebugLogEnabled() &&
        IsNewWheelOutcome(std::wstring(where) + std::wstring(direction))) {
      DebugLog("Wheel at {} {}: {} tab", pmouse->pt, where, direction);
    }
    return true;
  };

  // If it is used to switch tabs when the right button is held.
  if (GetConfig().wheel_tab_when_press_rbutton && IsKeyPressed(VK_RBUTTON)) {
    if (const HWND window = GetTopWnd(GetFocus())) {
      return switch_tabs(window, L"with the right button held");
    }
  }

  // If the mouse wheel is used to switch tabs when the mouse is on the tab bar.
  if (GetConfig().wheel_tab) {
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
  if (!GetConfig().double_click_close) {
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
  const TabClose close = CloseAt(press, pt, press.tab);
  if (GetConfig().keep_last_tab && (!close.tab || close.tab->id != press.tab)) {
    // The command below would close the tab that Chrome selected instead.
    DebugLog("Double-click at {}: the tab is closing already", pt);
    return true;
  }
  if (!ReplaceIfLast(close, L"Double-click", pt)) {
    ExecuteCommand(IDC_CLOSE_TAB, WindowFromPoint(pt));
    DebugLog("Double-click at {}: closed the tab", pt);
  }
  return true;
}

// Gives Chrome a mouse message at `pt`. Windows calls no mouse hook for it, and
// neither the cursor nor another window can get in its way.
void PostMouse(HWND hwnd, UINT message, WPARAM keys, POINT pt) {
  ::ScreenToClient(hwnd, &pt);
  ::PostMessageW(hwnd, message, keys, MAKELPARAM(pt.x, pt.y));
}

// Right-click to close tab (Hold Shift to show the original menu).
bool HandleRightClick(const Press& press, HWND hwnd, POINT pt) {
  if (IsKeyPressed(VK_SHIFT) || !GetConfig().right_click_close) {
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
  if (!ReplaceIfLast(CloseAt(press, pt, hit->id), L"Right-click", pt)) {
    PostMouse(hwnd, WM_MBUTTONDOWN, MK_MBUTTON, pt);
    PostMouse(hwnd, WM_MBUTTONUP, 0, pt);
    DebugLog("Right-click at {}: sent a middle click to close the tab", pt);
  }
  return true;
}

// Preserve the last tab when the middle button is clicked on the tab.
bool HandleMiddleClick(const Press& press, POINT pt) {
  if (!GetConfig().keep_last_tab) {
    return false;
  }

  const auto hit = FindTabAt(pt);
  if (!hit) {
    LogPassedGesture(L"Middle click", pt, L"not on a tab");
    return false;
  }

  const TabClose close = CloseAt(press, pt, hit->id);
  if (!close.tab && hit->id != press.tab) {
    LogPassedGesture(L"Middle click", pt, L"the button went down elsewhere");
    return false;
  }
  if (ReplaceIfLast(close, L"Middle click", pt)) {
    return true;
  }
  DebugLog("Middle click at {}: {} tabs, passed to Chrome", pt,
           close.open_tabs);
  return false;
}

bool HandleCloseButton(const Press& press, POINT pt) {
  if (!GetConfig().keep_last_tab || !press.on_close_button) {
    return false;
  }

  const auto hit = FindTabAt(pt);
  if (!hit || !hit->on_close_button || hit->id != press.tab) {
    return false;
  }
  const TabClose close = CloseAt(press, pt, hit->id);
  if (ReplaceIfLast(close, L"Close button", pt)) {
    return true;
  }
  DebugLog("Close button at {}: {} tabs, passed to Chrome", pt,
           close.open_tabs);
  return false;
}

// Whether the release ends a drag, which is none of the click gestures.
bool HandleDrag(const Press& press, POINT pt) {
  if (!IsPastDragDistance(press.point, pt, WindowFromPoint(pt))) {
    return false;
  }
  if (GetConfig().open_bookmark_new_tab != NewTabMode::kOff) {
    LogPassedBookmark(pt, L"a drag from " + PointText(press.point));
  }
  return true;
}

// Open bookmarks in a new tab.
bool HandleBookmark(POINT pt) {
  const NewTabMode mode = GetConfig().open_bookmark_new_tab;
  if (mode == NewTabMode::kOff || IsKeyPressed(VK_CONTROL) ||
      IsKeyPressed(VK_SHIFT)) {
    return false;
  }

  if (!IsOnBookmark(pt)) {
    LogPassedBookmark(pt, L"not a bookmark that opens a page");
    return false;
  }

  if (GetConfig().new_tab_disable &&
      IsOnNewTab(GetForegroundWindow(), GetConfig().new_tab_disable_name)) {
    DebugLog("Bookmark at {}: on the New Tab page, passed to Chrome", pt);
    return false;
  }

  // Chrome opens it in a background tab with Ctrl held, and in front with Shift
  // held too (`DispositionFromClick` in
  // ui/base/window_open_disposition_utils.cc).
  const bool in_front = mode == NewTabMode::kForeground;
  HoldKeysForMouse(in_front ? MK_CONTROL | MK_SHIFT : MK_CONTROL);
  DebugLog("Bookmark at {}: made it a {}click", pt,
           in_front ? L"Ctrl+Shift+" : L"Ctrl+");
  return true;
}

// Mouse handler for tab and bookmark operations
bool TabBookmarkMouseHandler(WPARAM wParam, LPARAM lParam) {
  PMOUSEHOOKSTRUCT pmouse = reinterpret_cast<PMOUSEHOOKSTRUCT>(lParam);

  const POINT pt = pmouse->pt;
  const bool needs_tab =
      GetConfig().double_click_close || GetConfig().keep_last_tab;

  switch (wParam) {
    case WM_MOUSEMOVE:
      OnHoverMove(*pmouse);
      return false;
    case WM_MOUSEWHEEL:
      // An explicit wheel switch inside the dwell window must not be
      // overridden by the pending hover activation.
      CancelHover();
      return HandleMouseWheel(lParam, pmouse);

    case WM_LBUTTONDOWN:
      CancelHover();
      NoteSelectedTabs(GetAncestor(pmouse->hwnd, GA_ROOTOWNER));
      left_press = PressAt(pt, needs_tab);
      double_click_began_on_tab =
          !left_press.tab.empty() && !left_press.on_close_button;
      return false;
    case WM_NCLBUTTONDOWN:
      CancelHover();
      NoteSelectedTabs(GetAncestor(pmouse->hwnd, GA_ROOTOWNER));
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
      if (HandleDrag(left_press, pt)) {
        return false;
      }
      if (HandleBookmark(pt)) {
        return false;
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
      CancelHover();
      middle_press = PressAt(pt, needs_tab);
      return false;
    case WM_NCMBUTTONDOWN:
      CancelHover();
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

    case WM_RBUTTONDOWN:
    case WM_RBUTTONDBLCLK:
      CancelHover();
      right_press = PressAt(pt, GetConfig().right_click_close);
      return false;
    case WM_NCRBUTTONDOWN:
      CancelHover();
      right_press = {.point = pt};
      return false;
    case WM_RBUTTONUP:
      if (!right_press.done.empty()) {
        return Swallow(L"WM_RBUTTONUP", pt, right_press.done);
      }
      if (!HandleRightClick(right_press, pmouse->hwnd, pt)) {
        return false;
      }
      right_press.done = kAfterClose;
      return true;
  }
  return false;
}

// The window in front, or the one that its dialog belongs to.
HWND GetForegroundBrowser() {
  const HWND foreground = GetForegroundWindow();
  const HWND root_owner = GetAncestor(foreground, GA_ROOTOWNER);
  return root_owner ? root_owner : foreground;
}

bool HandleKeepTab(WPARAM wParam, LPARAM lParam) {
  if (!GetConfig().keep_last_tab) {
    return false;
  }

  // AltGr holds down Ctrl and Alt: with W it types a letter on some layouts.
  if ((wParam != 'W' && wParam != VK_F4) || !IsKeyPressed(VK_CONTROL) ||
      IsKeyPressed(VK_SHIFT) || IsKeyPressed(VK_MENU)) {
    return false;
  }

  const HWND hwnd = GetForegroundBrowser();
  const auto tabs = FindOpenTabs(hwnd);
  const wchar_t* key = wParam == 'W' ? L"Ctrl+W" : L"Ctrl+F4";

  // No tabs means this may be a popup or extension window without
  // visible tab UI. Do not apply keep-last-tab; let Chrome handle the close
  // normally.
  if (!tabs || tabs->count == 0) {
    DebugLog("{}: no tab strip in the window, passed to Chrome", key);
    return false;
  }

  // Chrome closes one tab however long the keys are held (`IsCommandRepeatable`
  // in chrome/browser/ui/accelerator_table.cc), but only when Windows marks the
  // repeats. In fullscreen the page comes first, and it can use each of them.
  if (HIWORD(lParam) & KF_REPEAT) {
    return tabs->count == 1 || !IsWindowFullScreen(hwnd);
  }

  if (tabs->count > 1) {
    NoteClosingTab({tabs->selected, /*selected=*/true});
    DebugLog("{}: {} tabs, passed to Chrome", key, tabs->count);
    return false;
  }

  NoteReplacedTab(tabs->selected);
  ReplaceLastTab(hwnd);
  DebugLog("{}: replaced the last tab with a new one", key);
  return true;
}

bool HandleOpenUrlNewTab(WPARAM wParam, LPARAM lParam) {
  const NewTabMode mode = GetConfig().open_url_new_tab;
  // With one of these keys, Enter opens a new window or tab, or adds `.com`.
  if (mode == NewTabMode::kOff || wParam != VK_RETURN ||
      IsKeyPressed(VK_MENU) || IsKeyPressed(VK_CONTROL) ||
      IsKeyPressed(VK_SHIFT)) {
    return false;
  }

  if (!IsOmniboxFocused()) {
    DebugLog("Enter: not in the address bar, passed to Chrome");
    return false;
  }

  if (HIWORD(lParam) & KF_REPEAT) {
    return true;
  }

  if (GetConfig().new_tab_disable &&
      IsOnNewTab(GetForegroundWindow(), GetConfig().new_tab_disable_name)) {
    DebugLog("Enter in the address bar: on the New Tab page, passed to Chrome");
    return false;
  }

  const bool in_front = mode == NewTabMode::kForeground;
  PostKey(VK_RETURN, in_front ? MOD_ALT : MOD_SHIFT | MOD_ALT);
  DebugLog("Enter in the address bar: sent {}",
           in_front ? L"Alt+Enter" : L"Shift+Alt+Enter");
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
  CancelHover();
  NoteSelectedTabs(GetForegroundBrowser());

  return HandleKeepTab(wParam, lParam) || HandleOpenUrlNewTab(wParam, lParam);
}

}  // namespace

void TabBookmark() {
  RegisterMouseHandler(TabBookmarkMouseHandler);
  RegisterKeyboardHandler(TabBookmarkKeyboardHandler);
}
