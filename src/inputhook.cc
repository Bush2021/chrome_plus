#include "inputhook.h"

#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

#include "debuglog.h"

namespace {

template <typename Handler>
struct HandlerEntry {
  Handler handler;
  int priority;
};

std::vector<HandlerEntry<KeyboardHandler>> keyboard_handlers;
std::vector<HandlerEntry<MouseHandler>> mouse_handlers;

// Inserts after every handler of equal priority, so those keep their
// registration order.
template <typename Handler>
void InsertByPriority(std::vector<HandlerEntry<Handler>>& handlers,
                      Handler handler,
                      HandlerPriority priority) {
  const int value = static_cast<int>(priority);
  handlers.insert(std::ranges::upper_bound(handlers, value, {},
                                           &HandlerEntry<Handler>::priority),
                  HandlerEntry<Handler>{std::move(handler), value});
}

// Whether a press repeats the one before it because the key is held.
// `KF_REPEAT` can miss that: a mapping to the same key with other modifiers
// lets go of the key that the person still holds, and Windows now and then
// forgets a held key. Another window can get the person's release, so a press
// much later than a held key takes to repeat, even while Chrome is busy, is a
// new one.
bool IsRepeat(WPARAM vk, LPARAM lParam) {
  constexpr ULONGLONG kMaxRepeatDelayMs = 3000;
  static WPARAM last_vk = 0;
  static ULONGLONG last_down_ticks = 0;
  const WORD flags = HIWORD(lParam);
  // `SendMappedKey` sends keys without a scan code.
  if (LOBYTE(flags) == 0) {
    return flags & KF_REPEAT;
  }
  const ULONGLONG now = GetTickCount64();
  const bool held = vk == last_vk && now - last_down_ticks < kMaxRepeatDelayMs;
  if (!(flags & KF_UP)) {
    last_vk = vk;
    last_down_ticks = now;
  } else if (vk == last_vk) {
    last_vk = 0;
  }
  return held || (flags & KF_REPEAT);
}

constexpr int kDefaultDpi = 96;

// `GetDpiForWindow` requires Windows 10, version 1607 (#226).
int GetWindowDpi(HWND hwnd) {
  const auto get_dpi = reinterpret_cast<UINT(WINAPI*)(HWND)>(
      ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
  const UINT dpi = get_dpi ? get_dpi(hwnd) : 0;
  return dpi ? static_cast<int>(dpi) : kDefaultDpi;
}

HHOOK keyboard_hook = nullptr;
HHOOK mouse_hook = nullptr;
HHOOK message_hook = nullptr;

WPARAM keys_for_mouse = 0;

LRESULT CALLBACK KeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
  if (nCode == HC_ACTION) {
    const LPARAM key =
        IsRepeat(wParam, lParam) ? lParam | (KF_REPEAT << 16) : lParam;
    for (const auto& entry : keyboard_handlers) {
      if (entry.handler(wParam, key)) {
        return 1;
      }
    }
  }
  return CallNextHookEx(keyboard_hook, nCode, wParam, lParam);
}

LRESULT CALLBACK MouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
  if (nCode != HC_ACTION) {
    return CallNextHookEx(mouse_hook, nCode, wParam, lParam);
  }

  if (wParam == WM_NCMOUSEMOVE) {
    return CallNextHookEx(mouse_hook, nCode, wParam, lParam);
  }

  for (const auto& entry : mouse_handlers) {
    if (entry.handler(wParam, lParam)) {
      return 1;
    }
  }

  return CallNextHookEx(mouse_hook, nCode, wParam, lParam);
}

// Windows calls this right after `MouseProc` lets a message through, and unlike
// there the message can still be changed.
LRESULT CALLBACK GetMessageProc(int nCode, WPARAM wParam, LPARAM lParam) {
  if (nCode == HC_ACTION && wParam == PM_REMOVE && keys_for_mouse) {
    auto* message = reinterpret_cast<MSG*>(lParam);
    if (message->message >= WM_MOUSEFIRST && message->message <= WM_MOUSELAST) {
      message->wParam |= std::exchange(keys_for_mouse, 0);
    }
  }
  return CallNextHookEx(message_hook, nCode, wParam, lParam);
}

}  // namespace

void RegisterKeyboardHandler(KeyboardHandler handler,
                             HandlerPriority priority) {
  InsertByPriority(keyboard_handlers, std::move(handler), priority);
}

void RegisterMouseHandler(MouseHandler handler, HandlerPriority priority) {
  InsertByPriority(mouse_handlers, std::move(handler), priority);
}

bool IsKeyPressed(int vk) {
  return vk && (::GetKeyState(vk) & 0x8000) != 0;
}

void HoldKeysForMouse(WPARAM keys) {
  keys_for_mouse = keys;
}

bool IsPastDragDistance(POINT from, POINT to, HWND hwnd) {
  // https://source.chromium.org/chromium/chromium/src/+/main:ui/views/view.cc;l=127;drc=f67ec84a19893049f899352c79fa990872da2ff7
  constexpr int kDragThreshold = 8;
  const int distance =
      std::max<int>(std::abs(to.x - from.x), std::abs(to.y - from.y));
  if (distance <= kDragThreshold) {
    return false;
  }
  // `GetSystemMetricsForDpi` doesn't work here for some reason.
  // https://github.com/AvaloniaUI/Avalonia/issues/12112
  return distance > MulDiv(kDragThreshold, GetWindowDpi(hwnd), kDefaultDpi);
}

void InstallInputHooks() {
  // A hook on a thread of this process takes no module. Given one, Windows
  // refuses the hooks with ERROR_MOD_NOT_FOUND once some thirty copies of this
  // DLL have run since the person signed in.
  // https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowshookexw
  keyboard_hook = SetWindowsHookEx(WH_KEYBOARD, KeyboardProc, /*hmod=*/nullptr,
                                   GetCurrentThreadId());
  if (!keyboard_hook) {
    DebugLog(L"Keyboard hook failed: error {}", ::GetLastError());
  }
  mouse_hook = SetWindowsHookEx(WH_MOUSE, MouseProc, /*hmod=*/nullptr,
                                GetCurrentThreadId());
  if (!mouse_hook) {
    DebugLog(L"Mouse hook failed: error {}", ::GetLastError());
  }
  message_hook = SetWindowsHookEx(WH_GETMESSAGE, GetMessageProc,
                                  /*hmod=*/nullptr, GetCurrentThreadId());
  if (!message_hook) {
    DebugLog(L"Message hook failed: error {}", ::GetLastError());
  }
}
