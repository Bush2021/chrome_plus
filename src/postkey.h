#ifndef CHROME_PLUS_SRC_POSTKEY_H_
#define CHROME_PLUS_SRC_POSTKEY_H_

#include <windows.h>

// Presses `vk` in the window of this thread that has the keyboard, with just
// `modifiers` (`MOD_SHIFT`, `MOD_CONTROL`, `MOD_ALT`) held, before any key the
// person has yet to press. No other program and no hook sees it.
void PostKey(UINT vk, UINT modifiers);

#endif  // CHROME_PLUS_SRC_POSTKEY_H_
