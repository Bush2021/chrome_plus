#include "keymapping.h"

#include <windows.h>

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "config.h"
#include "inputhook.h"
#include "utils.h"

namespace {

struct KeyMapping {
  UINT source_vk;
  UINT source_modifiers;
  UINT target_vk;
  UINT target_modifiers;
  int target_command;
  // The ini entry, for the debug log.
  const Config::KeyMappingPair* entry;
};

struct TranslateKey {
  UINT vk = 0;
  UINT modifiers = 0;
};

std::vector<KeyMapping> key_mappings;
TranslateKey translate_key;

// Target key-downs that `SendMappedKey` injected and the hook has not seen
// yet, per virtual key. Matching them against the mappings again would chain
// mappings, and loop forever when two mappings target each other's source key
// (`f1=f2` with `f2=f1`). The thread keyboard hook cannot read the injected
// key's `dwExtraInfo`: `GetMessageExtraInfo()` there still reports an earlier
// message. A pending entry is therefore only spent on a key with scan code 0,
// which `SendInput` reports for keys injected without one, so a physical
// press of the same key queued ahead of the injected one is still mapped.
std::array<int, 256> pending_injected_downs = {};

bool CheckModifiers(UINT modifiers) {
  const bool shift_ok = !(modifiers & MOD_SHIFT) || IsKeyPressed(VK_SHIFT);
  const bool ctrl_ok = !(modifiers & MOD_CONTROL) || IsKeyPressed(VK_CONTROL);
  const bool alt_ok = !(modifiers & MOD_ALT) || IsKeyPressed(VK_MENU);
  const bool win_ok =
      !(modifiers & MOD_WIN) || IsKeyPressed(VK_LWIN) || IsKeyPressed(VK_RWIN);

  const bool no_extra_shift =
      (modifiers & MOD_SHIFT) || !IsKeyPressed(VK_SHIFT);
  const bool no_extra_ctrl =
      (modifiers & MOD_CONTROL) || !IsKeyPressed(VK_CONTROL);
  const bool no_extra_alt = (modifiers & MOD_ALT) || !IsKeyPressed(VK_MENU);
  const bool no_extra_win = (modifiers & MOD_WIN) ||
                            (!IsKeyPressed(VK_LWIN) && !IsKeyPressed(VK_RWIN));

  return shift_ok && ctrl_ok && alt_ok && win_ok && no_extra_shift &&
         no_extra_ctrl && no_extra_alt && no_extra_win;
}

void AddModifierInput(std::vector<INPUT>& inputs, WORD vk, bool key_up) {
  INPUT input = {};
  input.type = INPUT_KEYBOARD;
  input.ki.wVk = vk;
  input.ki.dwFlags = key_up ? KEYEVENTF_KEYUP : 0;
  input.ki.dwExtraInfo = GetMagicCode();
  inputs.emplace_back(input);
}

void SendModifiers(UINT modifiers, bool key_up) {
  std::vector<INPUT> inputs;

  if (modifiers & MOD_CONTROL) {
    AddModifierInput(inputs, VK_CONTROL, key_up);
  }
  if (modifiers & MOD_SHIFT) {
    AddModifierInput(inputs, VK_SHIFT, key_up);
  }
  if (modifiers & MOD_ALT) {
    AddModifierInput(inputs, VK_MENU, key_up);
  }
  if (modifiers & MOD_WIN) {
    AddModifierInput(inputs, VK_LWIN, key_up);
  }

  if (!inputs.empty()) {
    SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
  }
}

UINT GetAsyncHeldModifiers(UINT modifiers) {
  UINT held_modifiers = 0;
  if ((modifiers & MOD_CONTROL) && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) {
    held_modifiers |= MOD_CONTROL;
  }
  if ((modifiers & MOD_SHIFT) && (GetAsyncKeyState(VK_SHIFT) & 0x8000)) {
    held_modifiers |= MOD_SHIFT;
  }
  if ((modifiers & MOD_ALT) && (GetAsyncKeyState(VK_MENU) & 0x8000)) {
    held_modifiers |= MOD_ALT;
  }
  if ((modifiers & MOD_WIN) && ((GetAsyncKeyState(VK_LWIN) & 0x8000) ||
                                (GetAsyncKeyState(VK_RWIN) & 0x8000))) {
    held_modifiers |= MOD_WIN;
  }
  return held_modifiers;
}

void SendMappedKey(const KeyMapping& mapping) {
  // - to_release: source has but target doesn't (user is holding, need to
  // release)
  // - to_press: target has but source doesn't (need to press)
  const UINT to_release = mapping.source_modifiers & ~mapping.target_modifiers;
  const UINT to_press = mapping.target_modifiers & ~mapping.source_modifiers;
  // Snapshot before SendInput. Injected key-up events update the asynchronous
  // state later, so querying it after injection races the raw input thread.
  // https://devblogs.microsoft.com/oldnewthing/20140213-00/?p=1773
  const UINT to_restore = GetAsyncHeldModifiers(to_release);

  SendModifiers(to_release, true);
  SendModifiers(to_press, false);

  std::vector<INPUT> inputs;
  {
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = static_cast<WORD>(mapping.target_vk);
    input.ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    input.ki.dwExtraInfo = GetMagicCode();
    inputs.emplace_back(input);
  }
  {
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = static_cast<WORD>(mapping.target_vk);
    input.ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
    input.ki.dwExtraInfo = GetMagicCode();
    inputs.emplace_back(input);
  }
  if (SendInput(static_cast<UINT>(inputs.size()), inputs.data(),
                sizeof(INPUT)) > 0) {
    ++pending_injected_downs[mapping.target_vk & 0xFF];
  }

  // Release modifiers we pressed
  SendModifiers(to_press, true);

  // Restore modifiers we released (if user still holding them)
  SendModifiers(to_restore, false);
}

void ExecuteMappedCommand(const KeyMapping& mapping) {
  // For commands, we need to release source modifiers temporarily
  const UINT to_release = mapping.source_modifiers;
  const UINT to_restore = GetAsyncHeldModifiers(to_release);

  SendModifiers(to_release, true);
  ExecuteCommand(mapping.target_command);
  SendModifiers(to_restore, false);
}

bool KeyMappingHandler(WPARAM wParam, LPARAM lParam) {
  if (lParam & 0x80000000) {
    return false;
  }
  const UINT scan_code = (lParam >> 16) & 0xFF;
  if (int& pending = pending_injected_downs[wParam & 0xFF];
      pending > 0 && scan_code == 0) {
    --pending;
    return false;
  }

  for (const auto& mapping : key_mappings) {
    if (wParam == mapping.source_vk &&
        CheckModifiers(mapping.source_modifiers)) {
      DebugLog(L"Key mapping {}={}", mapping.entry->first,
               mapping.entry->second);
      if (mapping.target_command != 0) {
        ExecuteMappedCommand(mapping);
      } else {
        SendMappedKey(mapping);
      }
      return true;
    }
  }
  return false;
}

bool TranslateKeyHandler(WPARAM wParam, LPARAM lParam) {
  if (lParam & 0x80000000) {
    return false;
  }

  if (translate_key.vk == 0) {
    return false;
  }

  if (wParam != translate_key.vk || !CheckModifiers(translate_key.modifiers)) {
    return false;
  }

  DebugLog(L"Translate key {}: opened Translate", config.GetTranslateKey());
  ExecuteCommand(IDC_SHOW_TRANSLATE);
  keybd_event(VK_RIGHT, 0, 0, 0);
  keybd_event(VK_RIGHT, 0, KEYEVENTF_KEYUP, 0);
  return true;
}

int ParseCommand(std::wstring_view str) {
  int result = 0;
  for (const wchar_t c : str) {
    if (c < L'0' || c > L'9') {
      return 0;
    }
    result = result * 10 + (c - L'0');
  }
  return result;
}

void InitKeyMapping() {
  const auto& mappings = config.GetKeyMappings();

  for (const auto& entry : mappings) {
    const auto& [source, target] = entry;
    KeyMapping mapping = {};
    mapping.entry = &entry;

    // Pass false for no_repeat since we don't need MOD_NOREPEAT in key mappings
    UINT source_parsed = ParseHotkeys(source, /*no_repeat=*/false);
    mapping.source_modifiers = LOWORD(source_parsed);
    mapping.source_vk = HIWORD(source_parsed);

    if (mapping.source_vk == 0) {
      DebugLog(L"Key mapping {}={}: no key in '{}', skipped", source, target,
               source);
      continue;
    }

    if (target.starts_with(L"command:")) {
      std::wstring_view command_str = target;
      command_str.remove_prefix(8);
      mapping.target_command = ParseCommand(command_str);
      if (mapping.target_command == 0) {
        DebugLog(L"Key mapping {}={}: not a command ID, skipped", source,
                 target);
        continue;
      }
    } else {
      UINT target_parsed = ParseHotkeys(target, /*no_repeat=*/false);
      mapping.target_modifiers = LOWORD(target_parsed);
      mapping.target_vk = HIWORD(target_parsed);

      if (mapping.target_vk == 0) {
        DebugLog(L"Key mapping {}={}: no key in '{}', skipped", source, target,
                 target);
        continue;
      }
    }

    key_mappings.emplace_back(mapping);
  }

  if (!key_mappings.empty()) {
    RegisterKeyboardHandler(KeyMappingHandler, HandlerPriority::kHigh);
  }
}

void InitTranslateKey() {
  const auto& translate_key_str = config.GetTranslateKey();
  if (translate_key_str.empty()) {
    return;
  }

  UINT parsed = ParseHotkeys(translate_key_str, /*no_repeat=*/false);
  translate_key.modifiers = LOWORD(parsed);
  translate_key.vk = HIWORD(parsed);

  if (translate_key.vk == 0) {
    DebugLog(L"Translate key '{}': no key in it, skipped", translate_key_str);
    return;
  }

  RegisterKeyboardHandler(TranslateKeyHandler, HandlerPriority::kHigh);
}

}  // namespace

void KeyMapping() {
  InitKeyMapping();
  InitTranslateKey();
}