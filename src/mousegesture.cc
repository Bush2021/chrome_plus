#include "mousegesture.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chromewindow.h"
#include "config.h"
#include "debuglog.h"
#include "gesture.h"
#include "gesturevisual.h"
#include "inputhook.h"
#include "superdrag.h"
#include "uia_tabs.h"

namespace {

constexpr int kDefaultDpi = 96;
// FlowMouse's recognizer defaults: activate after 20 CSS px, turn tolerance
// 0.10 of the segment length, and never require more than 120 CSS px to turn.
constexpr double kLongGestureMultiplier = 0.10;
constexpr double kMaxThreshold = 120.0;

// FlowMouse scrolls by 75% of the viewport per gesture and jumps instantly to
// the edges. A browser-process hook can only ask Chrome to scroll with wheel
// messages; these counts approximate the same distances.
constexpr int kScrollNotches = 10;
constexpr int kToEdgeNotches = 30;
constexpr int kToEdgeMessages = 12;

struct GestureState {
  // A right button press started over web content and is ours until release.
  bool tracking = false;
  // The recognizer passed the activation threshold (the press became a
  // gesture rather than a click).
  bool active = false;
  // Escape, another mouse button or a wheel tab switch took the press over;
  // no gesture action runs on release.
  bool cancelled = false;
  // A release that never became a gesture is replayed as a normal right click.
  bool replay_on_release = false;
  HWND content = nullptr;
  HWND root = nullptr;
  POINT start{};
  GestureRecognizer recognizer;
};

GestureState gesture;
std::vector<GestureBinding> bindings;
// Buttons pressed during an active gesture whose down we swallowed; their ups
// must be swallowed too so Chrome sees neither half.
bool swallow_left_up = false;
bool swallow_middle_up = false;
ULONGLONG swallow_left_since = 0;
ULONGLONG swallow_middle_since = 0;
// A swallowed button release can be lost when the user lets go outside this
// thread or window. Expire stale flags and clear them once the physical button
// is seen up so a later unrelated click never loses its release.
constexpr ULONGLONG kSwallowTimeoutMs = 2000;

bool IsPressed(int vk) {
  return (::GetAsyncKeyState(vk) & 0x8000) != 0;
}

void MaintainSwallowFlags() {
  const ULONGLONG now = ::GetTickCount64();
  if (swallow_left_up &&
      (now - swallow_left_since > kSwallowTimeoutMs || !IsPressed(VK_LBUTTON))) {
    swallow_left_up = false;
  }
  if (swallow_middle_up &&
      (now - swallow_middle_since > kSwallowTimeoutMs ||
       !IsPressed(VK_MBUTTON))) {
    swallow_middle_up = false;
  }
}

int WindowDpi(HWND hwnd) {
  using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
  static const auto get_dpi = reinterpret_cast<GetDpiForWindowFn>(
      ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
  const UINT dpi = get_dpi ? get_dpi(hwnd) : 0;
  return dpi ? static_cast<int>(dpi) : kDefaultDpi;
}

bool ClassNameIs(HWND hwnd, std::wstring_view name) {
  if (!hwnd) {
    return false;
  }
  wchar_t buffer[64] = {};
  const int length =
      ::GetClassNameW(hwnd, buffer, static_cast<int>(std::size(buffer)));
  return length == static_cast<int>(name.size()) &&
         std::wstring_view(buffer, static_cast<size_t>(length)) == name;
}

// Chrome's content area is the child window Chrome_RenderWidgetHostHWND (see
// `LegacyRenderWidgetHostHWND`, and the same gate `uia.cc` and `hovertab.cc`
// use). Gestures only start here, which keeps them off the tab strip, toolbar,
// menus and non-client title bar, where existing Chrome++ click features and
// Chrome's own menus live.
bool IsWebContentWindow(HWND hwnd) {
  return ClassNameIs(hwnd, L"Chrome_RenderWidgetHostHWND");
}

HWND ContentAt(POINT pt) {
  const HWND window = ::WindowFromPoint(pt);
  return IsWebContentWindow(window) ? window : nullptr;
}

WPARAM ModifierKeys() {
  WPARAM keys = 0;
  if (IsPressed(VK_CONTROL)) {
    keys |= MK_CONTROL;
  }
  if (IsPressed(VK_SHIFT)) {
    keys |= MK_SHIFT;
  }
  return keys;
}

void ReleaseCaptureIfOwned() {
  if (gesture.content && ::GetCapture() == gesture.content) {
    ::ReleaseCapture();
  }
}

void ResetGesture() {
  EndGestureTrail();
  gesture.tracking = false;
  gesture.active = false;
  gesture.cancelled = false;
  gesture.replay_on_release = false;
  gesture.content = nullptr;
  gesture.root = nullptr;
  gesture.start = {};
  gesture.recognizer.Reset();
}

// Posts a mouse message to `hwnd` with client coordinates, as Windows would
// deliver it. Posted messages do not pass through the mouse hook.
void PostMouse(HWND hwnd, UINT message, WPARAM keys, POINT screen_pt) {
  if (!::IsWindow(hwnd)) {
    return;
  }
  ::ScreenToClient(hwnd, &screen_pt);
  ::PostMessageW(hwnd, message, keys,
                 MAKELPARAM(screen_pt.x, screen_pt.y));
}

// WM_MOUSEWHEEL keeps screen coordinates in lParam (LegacyRenderWidgetHostHWND
// forwards them unchanged to the parent's mouse handler).
void PostWheel(HWND hwnd, POINT screen_pt, int delta) {
  if (!::IsWindow(hwnd)) {
    return;
  }
  ::PostMessageW(
      hwnd, WM_MOUSEWHEEL,
      MAKEWPARAM(0, static_cast<WORD>(static_cast<SHORT>(delta))),
      MAKELPARAM(screen_pt.x, screen_pt.y));
}

// Keeps the last-tab behavior of `keep_last_tab` (see `HandleKeepTab` in
// tabbookmark.cc) and records the closing tab so a second gesture right away
// does not count a tab Chrome is still sliding out.
void CloseTab(HWND root) {
  if (!GetConfig().keep_last_tab) {
    ExecuteCommand(IDC_CLOSE_TAB, root);
    return;
  }
  const std::optional<OpenTabs> tabs = FindOpenTabs(root);
  if (!tabs || tabs->count == 0) {
    // A popup or extension window without Chrome's tab UI: let Chrome handle
    // the command as usual.
    ExecuteCommand(IDC_CLOSE_TAB, root);
    return;
  }
  if (tabs->count > 1) {
    NoteClosingTab({tabs->selected, /*selected=*/true});
    ExecuteCommand(IDC_CLOSE_TAB, root);
    return;
  }
  // The last tab: replace it with a fresh New Tab page instead of closing the
  // window, as Ctrl+W does with keep_last_tab. The new tab deselects the old
  // one, which counts it as replaced rather than closing (`NoteReplacedTab`).
  NoteClosingTab({tabs->selected, /*selected=*/false});
  ExecuteCommand(IDC_NEW_TAB, root);
  ExecuteCommand(IDC_WINDOW_CLOSE_OTHER_TABS, root);
}

void CloseAllTabs(HWND root) {
  // FlowMouse's closeAllTabs leaves the window open and keeps pinned tabs by
  // default. Chrome's "Close other tabs" owns the tab strip state (selection,
  // groups, pinned tabs); opening a fresh tab and closing the others keeps the
  // window and leaves one tab behind.
  ExecuteCommand(IDC_NEW_TAB, root);
  ExecuteCommand(IDC_WINDOW_CLOSE_OTHER_TABS, root);
}

void ScrollPage(HWND content, POINT at, GestureAction action) {
  int notches = 0;
  int messages = 1;
  switch (action) {
    case GestureAction::kScrollUp:
      notches = kScrollNotches;
      break;
    case GestureAction::kScrollDown:
      notches = -kScrollNotches;
      break;
    case GestureAction::kScrollToTop:
      notches = kToEdgeNotches;
      messages = kToEdgeMessages;
      break;
    case GestureAction::kScrollToBottom:
      notches = -kToEdgeNotches;
      messages = kToEdgeMessages;
      break;
    default:
      return;
  }
  const int delta = notches * WHEEL_DELTA;
  for (int i = 0; i < messages; ++i) {
    PostWheel(content, at, delta);
  }
}

void ExecuteGesture(const GestureBinding& binding,
                    HWND root,
                    HWND content,
                    POINT at) {
  switch (binding.action) {
    case GestureAction::kNone:
      return;
    case GestureAction::kCloseTab:
      CloseTab(root);
      return;
    case GestureAction::kCloseAllTabs:
      CloseAllTabs(root);
      return;
    case GestureAction::kScrollUp:
    case GestureAction::kScrollDown:
    case GestureAction::kScrollToTop:
    case GestureAction::kScrollToBottom:
      ScrollPage(content, at, binding.action);
      return;
    default:
      if (binding.command_id != 0) {
        ExecuteCommand(binding.command_id, root);
      }
      return;
  }
}

bool GestureMouseHandler(WPARAM wParam, LPARAM lParam) {
  const auto* mouse = reinterpret_cast<const MOUSEHOOKSTRUCT*>(lParam);
  const POINT pt = mouse->pt;

  // Keep swallowed-up bookkeeping fresh on non-release messages only, so the
  // release message itself still matches its flag.
  if (wParam != WM_LBUTTONUP && wParam != WM_MBUTTONUP) {
    MaintainSwallowFlags();
  }

  switch (wParam) {
    case WM_RBUTTONDOWN:
    case WM_RBUTTONDBLCLK: {
      // A stale booking can survive a release seen outside this thread; start
      // over at every new right press.
      if (gesture.tracking) {
        ReleaseCaptureIfOwned();
        ResetGesture();
      }
      // Right clicks delivered inside an OLE drag modal loop belong to the
      // native drag, not to right-button gestures.
      if (IsSuperDragInProgress()) {
        return false;
      }
      // Left+right and middle+right chords are not mouse gestures; leave them
      // as they are.
      if (IsPressed(VK_LBUTTON) || IsPressed(VK_MBUTTON)) {
        return false;
      }
      HWND content = IsWebContentWindow(mouse->hwnd) ? mouse->hwnd
                                                     : ContentAt(pt);
      if (!content) {
        return false;
      }
      const HWND root = ::GetAncestor(content, GA_ROOT);
      if (!root || !IsChromeWindow(root)) {
        return false;
      }
      // Activating another window is not a gesture; let the click do what a
      // normal right click does there. Capture already owned by something
      // else (a menu, a drag) is none of our business either.
      if (::GetForegroundWindow() != root || ::GetCapture() != nullptr) {
        return false;
      }
      const HWND previous = ::SetCapture(content);
      if (::GetCapture() != content) {
        if (previous) {
          ::SetCapture(previous);
        }
        return false;
      }

      const int dpi = WindowDpi(content);
      const double scale = static_cast<double>(dpi) / kDefaultDpi;
      gesture.tracking = true;
      gesture.active = false;
      gesture.cancelled = false;
      gesture.replay_on_release = true;
      gesture.content = content;
      gesture.root = root;
      gesture.start = pt;
      gesture.recognizer =
          GestureRecognizer(GetConfig().gesture_distance * scale,
                            kLongGestureMultiplier, kMaxThreshold * scale);
      gesture.recognizer.Start(pt.x, pt.y);
      StartGestureTrail(root, content, dpi, pt);
      DebugLog("Mouse gesture at {}: right button on page", PointText(pt));
      // Swallow the press: Chrome sees neither half of a gesture, so its own
      // pressed state and page context menu never get out of step. A plain
      // click is replayed below when no movement became a gesture.
      return true;
    }

    case WM_MOUSEMOVE: {
      if (!gesture.tracking) {
        return false;
      }
      // Capture was taken by another window (window switched, another
      // capture): forget the press instead of acting on a stale trail later.
      // Do not check GetAsyncKeyState(VK_RBUTTON) here: a thread hook can run
      // after the button was physically released, so a fast drag would drop
      // the gesture before its queued WM_RBUTTONUP arrived, letting that up
      // reach Chrome and open the context menu intermittently.
      if (::GetCapture() != gesture.content ||
          !::IsWindow(gesture.content)) {
        ReleaseCaptureIfOwned();
        ResetGesture();
        return false;
      }
      if (gesture.cancelled) {
        return false;
      }
      const GestureMove move = gesture.recognizer.Move(pt.x, pt.y);
      AddGestureTrailPoint(pt);
      if (move.activated) {
        gesture.active = true;
        gesture.replay_on_release = false;
        ShowGestureTrail();
        DebugLog("Mouse gesture at {}: started, {}", PointText(pt),
                 GesturePatternText(move.pattern));
      } else if (move.direction_changed) {
        DebugLog("Mouse gesture at {}: turned {} -> {}", PointText(pt),
                 GesturePatternText(gesture.recognizer.Pattern()),
                 GesturePatternText(std::string(1, move.direction)));
      }
      return false;
    }

    case WM_RBUTTONUP: {
      if (!gesture.tracking) {
        return false;
      }
      const bool run_action = gesture.active && !gesture.cancelled;
      const bool replay_click = gesture.replay_on_release;
      const std::string pattern = gesture.recognizer.Pattern();
      const HWND content = gesture.content;
      const HWND root = gesture.root;
      const POINT start = gesture.start;
      ReleaseCaptureIfOwned();
      ResetGesture();

      if (run_action) {
        if (const GestureBinding* binding =
                FindGestureBinding(bindings, pattern)) {
          DebugLog("Mouse gesture {} at {}: {}", GesturePatternText(pattern),
                   PointText(pt), GestureActionName(*binding));
          ExecuteGesture(*binding, root, content, start);
        } else {
          DebugLog("Mouse gesture {} at {}: no action",
                   GesturePatternText(pattern), PointText(pt));
        }
      } else if (replay_click && GetChromeRootWindowAt(pt) == root) {
        // A click, not a gesture: hand Chrome the same right click it would
        // have received itself, so the page and Chrome's context menu work as
        // usual. Posted messages bypass the hooks.
        const WPARAM modifiers = ModifierKeys();
        PostMouse(content, WM_RBUTTONDOWN, MK_RBUTTON | modifiers, pt);
        PostMouse(content, WM_RBUTTONUP, modifiers, pt);
        DebugLog("Mouse gesture at {}: plain right click", PointText(pt));
      }
      // The physical down was swallowed, so its up must be swallowed too.
      return true;
    }

    case WM_LBUTTONDOWN:
    case WM_MBUTTONDOWN: {
      const bool is_left = wParam == WM_LBUTTONDOWN;
      if (!gesture.tracking) {
        // A physical button down that we do not swallow proves any previous
        // press's release already happened somewhere else.
        if (is_left) {
          swallow_left_up = false;
        } else {
          swallow_middle_up = false;
        }
        return false;
      }
      if (gesture.active && !gesture.cancelled) {
        // Like FlowMouse, another button stops an active gesture and is kept
        // from Chrome, so it cannot turn into a click on the page.
        gesture.cancelled = true;
        gesture.replay_on_release = false;
        if (is_left) {
          swallow_left_up = true;
          swallow_left_since = ::GetTickCount64();
        } else {
          swallow_middle_up = true;
          swallow_middle_since = ::GetTickCount64();
        }
        EndGestureTrail();
        DebugLog("Mouse gesture at {}: cancelled by another button",
                 PointText(pt));
        return true;
      }
      // Before activation this is a chord rather than a gesture. Let Chrome
      // have the button, and suppress only the right release so a page menu
      // does not open after it.
      if (!gesture.cancelled) {
        gesture.cancelled = true;
        gesture.replay_on_release = false;
      }
      EndGestureTrail();
      return false;
    }

    case WM_LBUTTONUP:
      if (swallow_left_up) {
        swallow_left_up = false;
        return true;
      }
      return false;

    case WM_MBUTTONUP:
      if (swallow_middle_up) {
        swallow_middle_up = false;
        return true;
      }
      return false;

    default:
      // Only the right button starts gestures. Wheel and other buttons stay
      // with Chrome and the tab-strip wheel feature.
      return false;
  }
}

bool GestureKeyboardHandler(WPARAM wParam, LPARAM lParam) {
  if (!gesture.tracking) {
    return false;
  }
  if (lParam & 0x80000000) {
    return false;
  }
  if (wParam == VK_ESCAPE) {
    const bool active = gesture.active && !gesture.cancelled;
    if (!gesture.cancelled) {
      gesture.cancelled = true;
      // An active gesture owns the press and its release stays suppressed. A
      // press that has not become a gesture yet goes back to being a click.
      gesture.replay_on_release = !active;
      DebugLog("Mouse gesture: cancelled with Esc");
    }
    EndGestureTrail();
    return active;
  }
  // Leaving Chrome (Alt+Tab and the like) drops the capture; forget the press
  // so a release in another window cannot run an action later.
  if (::GetForegroundWindow() != gesture.root) {
    ReleaseCaptureIfOwned();
    ResetGesture();
  }
  return false;
}

}  // namespace

void MouseGesture() {
  if (!GetConfig().mouse_gesture) {
    return;
  }
  bindings = BuildGestureBindings(GetConfig().mousegesture);
  DebugLog("Mouse gestures: {} bindings", bindings.size());
  RegisterMouseHandler(GestureMouseHandler);
  RegisterKeyboardHandler(GestureKeyboardHandler);
}
