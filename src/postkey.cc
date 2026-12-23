#include "postkey.h"

#include <windows.h>

#include <algorithm>

namespace {

constexpr UINT kPressMessage = WM_APP;

// Chrome asks `GetKeyState` which modifiers go with a key, not the message.
class ScopedModifiers {
 public:
  explicit ScopedModifiers(UINT modifiers) {
    ::GetKeyboardState(saved_);
    BYTE keys[256];
    std::ranges::copy(saved_, keys);
    for (const int vk :
         {VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL,
          VK_MENU, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN}) {
      keys[vk] &= 0x7F;
    }
    if (modifiers & MOD_SHIFT) {
      keys[VK_SHIFT] = keys[VK_LSHIFT] = 0x80;
    }
    if (modifiers & MOD_CONTROL) {
      keys[VK_CONTROL] = keys[VK_LCONTROL] = 0x80;
    }
    if (modifiers & MOD_ALT) {
      keys[VK_MENU] = keys[VK_LMENU] = 0x80;
    }
    ::SetKeyboardState(keys);
  }
  ScopedModifiers(const ScopedModifiers&) = delete;
  ScopedModifiers& operator=(const ScopedModifiers&) = delete;
  ~ScopedModifiers() { ::SetKeyboardState(saved_); }

 private:
  BYTE saved_[256] = {};
};

void PressKey(UINT vk, UINT modifiers) {
  const HWND focus = ::GetFocus();
  if (!focus) {
    return;
  }
  const ScopedModifiers scoped_modifiers(modifiers);
  const bool alt = (modifiers & MOD_ALT) && !(modifiers & MOD_CONTROL);
  const UINT scan_code = ::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
  const WORD flags = LOBYTE(scan_code) | (HIBYTE(scan_code) ? KF_EXTENDED : 0) |
                     (alt ? KF_ALTDOWN : 0);
  const MSG down = {
      .hwnd = focus,
      .message = static_cast<UINT>(alt ? WM_SYSKEYDOWN : WM_KEYDOWN),
      .wParam = vk,
      .lParam = MAKELPARAM(1, flags)};
  ::TranslateMessage(&down);
  ::SendMessageW(focus, down.message, down.wParam, down.lParam);
  if (::IsWindow(focus)) {
    ::SendMessageW(focus, alt ? WM_SYSKEYUP : WM_KEYUP, vk,
                   MAKELPARAM(1, flags | KF_REPEAT | KF_UP));
  }
}

LRESULT CALLBACK WindowProc(HWND hwnd,
                            UINT message,
                            WPARAM wParam,
                            LPARAM lParam) {
  if (message == kPressMessage) {
    PressKey(static_cast<UINT>(wParam), static_cast<UINT>(lParam));
    return 0;
  }
  return ::DefWindowProcW(hwnd, message, wParam, lParam);
}

}  // namespace

void PostKey(UINT vk, UINT modifiers) {
  static const HWND window = [] {
    constexpr const wchar_t* kClassName = L"ChromePlusPostKey";
    const WNDCLASSW window_class = {.lpfnWndProc = WindowProc,
                                    .lpszClassName = kClassName};
    ::RegisterClassW(&window_class);
    return ::CreateWindowExW(0, kClassName, nullptr, 0, 0, 0, 0, 0,
                             HWND_MESSAGE, nullptr, nullptr, nullptr);
  }();
  // The hooks run while Chrome takes the key from the queue. Chrome handles
  // this one after that.
  ::PostMessageW(window, kPressMessage, vk, modifiers);
}
