#ifndef CHROME_PLUS_SRC_KEYCOMBO_H_
#define CHROME_PLUS_SRC_KEYCOMBO_H_

#include <windows.h>

#include <optional>
#include <string_view>

struct KeyCombo {
  UINT vk = 0;
  // `MOD_SHIFT`, `MOD_CONTROL`, `MOD_ALT` and `MOD_WIN`.
  UINT modifiers = 0;

  bool operator==(const KeyCombo&) const = default;
};

// Reads text such as "Ctrl+Shift+A": modifiers and F1 to F24, a letter, digit
// or symbol, or a named key such as "PgUp" or "→". Returns nothing when a part
// is none of these or the key is missing.
std::optional<KeyCombo> ParseKeyCombo(std::wstring_view text);

#endif  // CHROME_PLUS_SRC_KEYCOMBO_H_
