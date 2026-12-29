#include "hotkey.h"

#include <windows.h>

#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "chromewindow.h"
#include "com_initializer.h"
#include "config.h"
#include "debuglog.h"
#include "keycombo.h"
#include "userdatadir.h"
#include "utils.h"

namespace {

using Microsoft::WRL::ComPtr;

// Static variables for internal use
bool is_hide = false;
std::vector<HWND> hwnd_list;
// The audio sessions that were muted before the boss key hid the windows.
std::vector<std::wstring> muted_sessions;

BOOL CALLBACK SearchChromeWindow(HWND hwnd, LPARAM lparam) {
  if (IsWindowVisible(hwnd) && IsChromeWindow(hwnd)) {
    DWORD pid;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId()) {
      ShowWindow(hwnd, SW_HIDE);
      hwnd_list.emplace_back(hwnd);
    }
  }
  return true;
}

// This browser and the processes it started, one of which plays its sound.
// Another Chrome that runs is not the one to hide.
std::vector<DWORD> GetBrowserPids() {
  std::vector<DWORD> pids;
  const DWORD browser_pid = GetCurrentProcessId();
  const std::wstring exe_name =
      std::filesystem::path(GetExePath()).filename().wstring();

  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE) {
    return pids;
  }

  PROCESSENTRY32W pe32;
  pe32.dwSize = sizeof(PROCESSENTRY32W);

  if (Process32FirstW(snapshot, &pe32)) {
    do {
      if ((pe32.th32ProcessID == browser_pid ||
           pe32.th32ParentProcessID == browser_pid) &&
          EqualsIgnoreCase(pe32.szExeFile, exe_name)) {
        pids.emplace_back(pe32.th32ProcessID);
      }
    } while (Process32NextW(snapshot, &pe32));
  }

  CloseHandle(snapshot);
  return pids;
}

std::optional<std::wstring> GetSessionKey(IAudioSessionControl2* session2) {
  if (!session2) {
    return std::nullopt;
  }
  LPWSTR session_id = nullptr;
  if (SUCCEEDED(session2->GetSessionInstanceIdentifier(&session_id)) &&
      session_id) {
    std::wstring key(session_id);
    CoTaskMemFree(session_id);
    return key;
  }
  return std::nullopt;
}

void ProcessAudioSession(IAudioSessionControl* session,
                         const std::vector<DWORD>& pids,
                         bool set_mute,
                         bool save_mute_state) {
  ComPtr<IAudioSessionControl2> session2;
  if (FAILED(session->QueryInterface(IID_PPV_ARGS(&session2)))) {
    return;
  }

  DWORD session_pid = 0;
  if (FAILED(session2->GetProcessId(&session_pid))) {
    return;
  }

  if (!std::ranges::contains(pids, session_pid)) {
    return;
  }

  ComPtr<ISimpleAudioVolume> volume;
  if (FAILED(session2->QueryInterface(IID_PPV_ARGS(&volume)))) {
    return;
  }

  auto session_key = GetSessionKey(session2.Get());

  if (save_mute_state && session_key) {
    BOOL is_muted = FALSE;
    if (SUCCEEDED(volume->GetMute(&is_muted)) && is_muted) {
      muted_sessions.push_back(*session_key);
    }
  }

  if (set_mute) {
    volume->SetMute(TRUE, nullptr);
  } else if (!session_key ||
             !std::ranges::contains(muted_sessions, *session_key)) {
    volume->SetMute(FALSE, nullptr);
  }
}

void MuteProcess(const std::vector<DWORD>& pids,
                 bool set_mute,
                 bool save_mute_state = false) {
  ComInitializer com;
  if (!com.IsInitialized()) {
    return;
  }

  ComPtr<IMMDeviceEnumerator> enumerator;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                              IID_PPV_ARGS(&enumerator)))) {
    return;
  }

  ComPtr<IMMDevice> device;
  if (FAILED(
          enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device))) {
    return;
  }

  ComPtr<IAudioSessionManager2> manager;
  if (FAILED(
          device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                           reinterpret_cast<void**>(manager.GetAddressOf())))) {
    return;
  }

  ComPtr<IAudioSessionEnumerator> session_enumerator;
  if (FAILED(manager->GetSessionEnumerator(&session_enumerator))) {
    return;
  }

  int session_count = 0;
  if (FAILED(session_enumerator->GetCount(&session_count))) {
    return;
  }

  for (int i = 0; i < session_count; ++i) {
    ComPtr<IAudioSessionControl> session;
    if (SUCCEEDED(session_enumerator->GetSession(i, &session)) && session) {
      ProcessAudioSession(session.Get(), pids, set_mute, save_mute_state);
    }
  }
}

void HideAndShow() {
  auto chrome_pids = GetBrowserPids();
  if (!is_hide) {
    muted_sessions.clear();
    EnumWindows(SearchChromeWindow, 0);
    MuteProcess(chrome_pids, true, true);
    DebugLog("Boss key: hid {} windows", hwnd_list.size());
  } else {
    DebugLog("Boss key: showing {} windows", hwnd_list.size());
    for (auto r_iter = hwnd_list.rbegin(); r_iter != hwnd_list.rend();
         ++r_iter) {
      // Such as a picture-in-picture video.
      const bool stays_on_top =
          (GetWindowLongPtrW(*r_iter, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
      ShowWindow(*r_iter, SW_SHOW);
      SetWindowPos(*r_iter, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
      SetForegroundWindow(*r_iter);
      if (!stays_on_top) {
        SetWindowPos(*r_iter, HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE);
      }
      SetActiveWindow(*r_iter);
    }
    hwnd_list.clear();
    MuteProcess(chrome_pids, false);
    muted_sessions.clear();
  }
  is_hide = !is_hide;
}

// RegisterHotKey fails with ERROR_HOTKEY_ALREADY_REGISTERED (1409) while
// another program holds the combination. After Chrome relaunches itself, that
// program is the old browser, for as long as its exit commands run, so this
// tries for longer than they may take.
bool RegisterBossKey(const KeyCombo& combo) {
  constexpr DWORD kRetryMs = 100;
  constexpr int kMaxRetries = 100;
  for (int retries = 0;; ++retries) {
    if (RegisterHotKey(nullptr, 0, combo.modifiers | MOD_NOREPEAT, combo.vk)) {
      return true;
    }
    if (GetLastError() != ERROR_HOTKEY_ALREADY_REGISTERED ||
        retries == kMaxRetries) {
      return false;
    }
    Sleep(kRetryMs);
  }
}

DWORD WINAPI ListenForBossKey(void*) {
  const std::wstring& keys = GetConfig().boss_key;
  const std::optional<KeyCombo> combo = ParseKeyCombo(keys);
  if (!combo) {
    DebugLog("Boss key '{}': can't read it, skipped", keys);
    return 0;
  }

  // A process that hands its command line to the running browser would
  // fail here against that browser's registration.
  WaitForOwnedUserDataDirId();
  if (!RegisterBossKey(*combo)) {
    DebugLog("Boss key '{}': can't register it, error {}", keys,
             GetLastError());
    return 0;
  }

  MSG msg;
  while (GetMessage(&msg, nullptr, 0, 0)) {
    if (msg.message == WM_HOTKEY) {
      HideAndShow();
    }
    TranslateMessage(&msg);
    DispatchMessage(&msg);
  }
  return 0;
}

}  // anonymous namespace

void GetHotkey() {
  if (!GetConfig().boss_key.empty()) {
    StartThread(ListenForBossKey);
  }
}
