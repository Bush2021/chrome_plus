#ifndef CHROME_PLUS_SRC_KEYCOMBO_H_
#define CHROME_PLUS_SRC_KEYCOMBO_H_

#include <windows.h>

#include <string_view>

// Parse hotkey string like "Ctrl+Shift+A" into MAKELPARAM(modifiers, vk)
// Supports modifiers: shift, ctrl/control, alt, win
// Supports keys: F1-F24, A-Z, 0-9, arrow keys, special keys (esc, tab, etc.)
// Returns: LOWORD = modifiers, HIWORD = virtual key code, or 0 when a part of
// `keys` is neither
// no_repeat: if true, adds MOD_NOREPEAT flag (default for `RegisterHotKey`)
UINT ParseHotkeys(std::wstring_view keys, bool no_repeat = true);

#endif  // CHROME_PLUS_SRC_KEYCOMBO_H_
