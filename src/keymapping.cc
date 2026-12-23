#include "keymapping.h"

#include <windows.h>

#include <algorithm>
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

struct ModifierKeys {
  UINT modifier;
  WORD left;
  WORD right;
};
constexpr ModifierKeys kModifierKeys[] = {
    {MOD_CONTROL, VK_LCONTROL, VK_RCONTROL},
    {MOD_SHIFT, VK_LSHIFT, VK_RSHIFT},
    {MOD_ALT, VK_LMENU, VK_RMENU},
    {MOD_WIN, VK_LWIN, VK_RWIN},
};

std::vector<WORD> GetLeftKeys(UINT modifiers) {
  std::vector<WORD> keys;
  for (const auto& [modifier, left, right] : kModifierKeys) {
    if (modifiers & modifier) {
      keys.push_back(left);
    }
  }
  return keys;
}

// The keys that hold `modifiers` down now. To let go of the left key doesn't
// release the right one, and to press the left key again for a right one leaves
// it stuck after the person lets go.
std::vector<WORD> GetHeldKeys(UINT modifiers) {
  std::vector<WORD> keys;
  for (const auto& [modifier, left, right] : kModifierKeys) {
    if (!(modifiers & modifier)) {
      continue;
    }
    for (const WORD key : {left, right}) {
      if (::GetAsyncKeyState(key) & 0x8000) {
        keys.push_back(key);
      }
    }
  }
  return keys;
}

void SendModifiers(const std::vector<WORD>& keys, bool key_up) {
  std::vector<INPUT> inputs;
  for (const WORD key : keys) {
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = key;
    input.ki.dwFlags = key_up ? KEYEVENTF_KEYUP : 0;
    if (key == VK_RCONTROL || key == VK_RMENU || key == VK_LWIN ||
        key == VK_RWIN) {
      input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    }
    input.ki.dwExtraInfo = GetMagicCode();
    inputs.emplace_back(input);
  }
  if (!inputs.empty()) {
    SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
  }
}

void SendMappedKey(const KeyMapping& mapping) {
  // - to_release: source has but target doesn't, and the user still holds
  // - to_press: target has but source doesn't (need to press)
  // Snapshot before SendInput. Injected key-up events update the asynchronous
  // state later, so querying it after injection races the raw input thread.
  // https://devblogs.microsoft.com/oldnewthing/20140213-00/?p=1773
  const std::vector<WORD> to_release =
      GetHeldKeys(mapping.source_modifiers & ~mapping.target_modifiers);
  const std::vector<WORD> to_press =
      GetLeftKeys(mapping.target_modifiers & ~mapping.source_modifiers);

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

  // Restore modifiers we released
  SendModifiers(to_release, false);
}

void ExecuteMappedCommand(const KeyMapping& mapping) {
  // For commands, we need to release source modifiers temporarily
  const std::vector<WORD> to_release = GetHeldKeys(mapping.source_modifiers);

  SendModifiers(to_release, true);
  ExecuteCommand(mapping.target_command);
  SendModifiers(to_release, false);
}

// Whether holding the mapped key repeats what it does. Chrome repeats only
// these commands (`kRepeatableCommandIds` in
// chrome/browser/ui/accelerator_table.cc). A key that is sent for a repeat
// looks like a new press to Chrome, so those that open or close tabs and
// windows would do it over and over.
bool RepeatsWhileHeld(const KeyMapping& mapping) {
  if (mapping.target_command != 0) {
    constexpr int kRepeatableCommands[] = {
        IDC_FIND_NEXT,           IDC_FIND_PREVIOUS,       IDC_FOCUS_NEXT_PANE,
        IDC_FOCUS_PREVIOUS_PANE, IDC_MOVE_TAB_NEXT,       IDC_MOVE_TAB_PREVIOUS,
        IDC_SELECT_NEXT_TAB,     IDC_SELECT_PREVIOUS_TAB, IDC_CYCLE_TO_NEXT_TAB,
        IDC_CYCLE_TO_PREV_TAB,
    };
    return std::ranges::contains(kRepeatableCommands, mapping.target_command);
  }
  constexpr UINT kOpenOrCloseKeys[] = {'N', 'T', 'W', VK_F4};
  return !(mapping.target_modifiers & (MOD_CONTROL | MOD_ALT)) ||
         !std::ranges::contains(kOpenOrCloseKeys, mapping.target_vk);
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
      if ((HIWORD(lParam) & KF_REPEAT) && !RepeatsWhileHeld(mapping)) {
        return true;
      }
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

constexpr UINT_PTR kTranslateTimerId = 0x74724254;  // 'trBT'
constexpr UINT kTranslatePollMs = 50;
constexpr ULONGLONG kTranslateWaitMs = 2000;
ULONGLONG translate_deadline_ticks = 0;

// Starts the translation with the right arrow key once the Translate bubble has
// the keyboard. It doesn't open on a page that Chrome can't translate, and the
// page would get the key.
void CALLBACK TranslateTimerProc(HWND browser, UINT, UINT_PTR event_id, DWORD) {
  const HWND active = GetActiveWindow();
  const bool in_bubble =
      active && active != browser && GetWindow(active, GW_OWNER) == browser;
  if (!in_bubble && GetTickCount64() < translate_deadline_ticks) {
    return;
  }
  KillTimer(browser, event_id);
  if (in_bubble) {
    keybd_event(VK_RIGHT, 0, 0, 0);
    keybd_event(VK_RIGHT, 0, KEYEVENTF_KEYUP, 0);
  }
  DebugLog(L"Translate key: {}",
           in_bubble ? L"started the translation" : L"no bubble opened");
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

  if (HIWORD(lParam) & KF_REPEAT) {
    return true;
  }

  DebugLog(L"Translate key {}: opened Translate", config.GetTranslateKey());
  const HWND browser = GetAncestor(GetForegroundWindow(), GA_ROOTOWNER);
  ExecuteCommand(IDC_SHOW_TRANSLATE, browser);
  translate_deadline_ticks = GetTickCount64() + kTranslateWaitMs;
  SetTimer(browser, kTranslateTimerId, kTranslatePollMs, TranslateTimerProc);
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
      DebugLog(L"Key mapping {}={}: can't read '{}', skipped", source, target,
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
        DebugLog(L"Key mapping {}={}: can't read '{}', skipped", source, target,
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
    DebugLog(L"Translate key '{}': can't read it, skipped", translate_key_str);
    return;
  }

  RegisterKeyboardHandler(TranslateKeyHandler, HandlerPriority::kHigh);
}

}  // namespace

void KeyMapping() {
  InitKeyMapping();
  InitTranslateKey();
}