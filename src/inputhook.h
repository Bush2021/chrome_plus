#ifndef CHROME_PLUS_SRC_INPUTHOOK_H_
#define CHROME_PLUS_SRC_INPUTHOOK_H_

#include <windows.h>

// Returns whether Chrome doesn't get the message.
using InputHandler = bool (*)(WPARAM wParam, LPARAM lParam);

// A message goes to the handlers in the order they were registered, up to the
// first that keeps it from Chrome.
void RegisterKeyboardHandler(InputHandler handler);
void RegisterMouseHandler(InputHandler handler);

bool IsKeyPressed(int vk);

// Whether the cursor has gone further from `from` to `to` than Chrome allows
// within a click.
bool IsPastDragDistance(POINT from, POINT to, HWND hwnd);

// Has Chrome see `keys` (`MK_CONTROL`, `MK_SHIFT`) held for the mouse message
// that a handler is looking at and passes on. Works only with
// `open_bookmark_new_tab` on.
void HoldKeysForMouse(WPARAM keys);

void InstallInputHooks();

#endif  // CHROME_PLUS_SRC_INPUTHOOK_H_
