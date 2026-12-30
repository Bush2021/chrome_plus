#include "keycombo.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "utils.h"

namespace {

struct NamedKey {
  std::wstring_view name;
  // A virtual-key code or, for a modifier, its `MOD_` flag.
  UINT code;
};

constexpr NamedKey kModifierKeys[] = {
    {L"shift", MOD_SHIFT},     {L"ctrl", MOD_CONTROL},
    {L"control", MOD_CONTROL},  // alias
    {L"alt", MOD_ALT},         {L"win", MOD_WIN},
};

constexpr NamedKey kSpecialKeys[] = {
    // Arrow keys
    {L"left", VK_LEFT},
    {L"right", VK_RIGHT},
    {L"up", VK_UP},
    {L"down", VK_DOWN},
    {L"←", VK_LEFT},
    {L"→", VK_RIGHT},
    {L"↑", VK_UP},
    {L"↓", VK_DOWN},
    // Control keys
    {L"esc", VK_ESCAPE},
    {L"escape", VK_ESCAPE},  // alias
    {L"tab", VK_TAB},
    {L"backspace", VK_BACK},
    {L"enter", VK_RETURN},
    {L"return", VK_RETURN},  // alias
    {L"space", VK_SPACE},
    // System keys
    {L"prtsc", VK_SNAPSHOT},
    {L"printscreen", VK_SNAPSHOT},  // alias
    {L"scroll", VK_SCROLL},
    {L"pause", VK_PAUSE},
    // Navigation keys
    {L"insert", VK_INSERT},
    {L"delete", VK_DELETE},
    {L"del", VK_DELETE},  // alias
    {L"home", VK_HOME},
    {L"end", VK_END},
    {L"pageup", VK_PRIOR},
    {L"pgup", VK_PRIOR},  // alias
    {L"pagedown", VK_NEXT},
    {L"pgdn", VK_NEXT},  // alias
};

std::optional<UINT> FindNamedKey(std::wstring_view text,
                                 std::span<const NamedKey> keys) {
  for (const NamedKey& key : keys) {
    if (EqualsIgnoreCase(text, key.name))
      return key.code;
  }
  return std::nullopt;
}

// Parse function key (F1-F24)
std::optional<UINT> ParseFunctionKey(std::wstring_view key) {
  if (key.size() < 2 || (key[0] != L'F' && key[0] != L'f'))
    return std::nullopt;

  auto num_part = key.substr(1);
  if (num_part.empty() || !std::ranges::all_of(num_part, ::iswdigit))
    return std::nullopt;

  int fx = 0;
  for (wchar_t c : num_part) {
    fx = fx * 10 + (c - L'0');
  }

  if (fx >= 1 && fx <= 24)
    return VK_F1 + fx - 1;
  return std::nullopt;
}

// Parse single character key (letters, digits, symbols)
std::optional<UINT> ParseCharacterKey(std::wstring_view key) {
  if (key.size() != 1)
    return std::nullopt;

  // The code of a key is its character only from A to Z and from 0 to 9.
  const wchar_t ch = key[0];
  const bool is_letter = std::iswalnum(ch);
  if (ch < 0x80 && is_letter)
    return static_cast<UINT>(std::towupper(ch));

  // The keyboard layout tells which key types any other one. A letter that
  // takes AltGr has no key of its own: Polish "Ctrl+ą" would be Ctrl+A.
  constexpr BYTE kCtrlOrAlt = 2 | 4;
  const SHORT scan = ::VkKeyScanW(ch);
  if (scan != -1 && !(is_letter && (HIBYTE(scan) & kCtrlOrAlt)))
    return LOBYTE(scan);

  return std::nullopt;
}

}  // namespace

std::optional<KeyCombo> ParseKeyCombo(std::wstring_view text) {
  KeyCombo combo;
  for (const std::wstring& part : StringSplit(text, L'+')) {
    const std::wstring_view key = TrimSpaces(part);
    if (key.empty())
      continue;
    if (const auto modifier = FindNamedKey(key, kModifierKeys)) {
      combo.modifiers |= *modifier;
      continue;
    }
    std::optional<UINT> vk = FindNamedKey(key, kSpecialKeys);
    if (!vk)
      vk = ParseFunctionKey(key);
    if (!vk)
      vk = ParseCharacterKey(key);
    // Without the part that is misspelled, the rest would be another hotkey.
    if (!vk)
      return std::nullopt;
    combo.vk = *vk;
  }
  if (combo.vk == 0)
    return std::nullopt;
  return combo;
}
