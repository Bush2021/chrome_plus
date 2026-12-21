#include "diagnostics.h"

#include <windows.h>

#include <psapi.h>
#include <winternl.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "command_line.h"
#include "utils.h"
#include "version.h"

namespace {

constexpr ULONGLONG kMaxLogBytes = 1024 * 1024;

std::wstring GetWindowsVersion() {
  constexpr wchar_t kKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
  wchar_t build[16] = {};
  DWORD size = sizeof(build);
  ::RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"CurrentBuild", RRF_RT_REG_SZ,
                 nullptr, build, &size);
  DWORD ubr = 0;
  size = sizeof(ubr);
  ::RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"UBR", RRF_RT_REG_DWORD, nullptr,
                 &ubr, &size);
  wchar_t display[16] = {};
  size = sizeof(display);
  ::RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"DisplayVersion", RRF_RT_REG_SZ,
                 nullptr, display, &size);
  return std::wstring(build) + L"." + std::to_wstring(ubr) + L" " + display;
}

// `GetDpiForSystem` needs Windows 10 1607.
UINT GetSystemDpi() {
  using GetDpiForSystemFn = UINT(WINAPI*)();
  const auto get_dpi = reinterpret_cast<GetDpiForSystemFn>(
      ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetDpiForSystem"));
  return get_dpi ? get_dpi() : USER_DEFAULT_SCREEN_DPI;
}

// A launcher that only hands a URL to the running browser gets here too, so
// the oversized log is kept as the previous one rather than deleted under the
// running browser.
void RotateOversizedLog() {
  WIN32_FILE_ATTRIBUTE_DATA attributes;
  if (::GetFileAttributesExW(GetDebugLogPath().c_str(), GetFileExInfoStandard,
                             &attributes) &&
      (static_cast<ULONGLONG>(attributes.nFileSizeHigh) << 32 |
       attributes.nFileSizeLow) > kMaxLogBytes) {
    ::MoveFileExW(GetDebugLogPath().c_str(),
                  (GetAppDir() + L"\\Chrome++_Debug.old.log").c_str(),
                  MOVEFILE_REPLACE_EXISTING);
  }
}

void LogIni() {
  if (::GetFileAttributesW(GetIniPath().c_str()) == INVALID_FILE_ATTRIBUTES) {
    DebugLog(L"{} not found, using defaults", GetIniPath());
    return;
  }
  DebugLog(L"{}:", GetIniPath());
  for (const wchar_t* section : {L"general", L"tabs", L"keymapping"}) {
    std::vector<wchar_t> buffer(32768);
    ::GetPrivateProfileSectionW(section, buffer.data(),
                                static_cast<DWORD>(buffer.size()),
                                GetIniPath().c_str());
    for (const wchar_t* entry = buffer.data(); *entry;
         entry += wcslen(entry) + 1) {
      if (*entry != L';') {
        DebugLog(L"  [{}] {}", section, entry);
      }
    }
  }
}

bool StartsWithIgnoreCase(std::wstring_view text, std::wstring_view prefix) {
  return text.size() >= prefix.size() &&
         ::CompareStringOrdinal(text.data(), static_cast<int>(prefix.size()),
                                prefix.data(), static_cast<int>(prefix.size()),
                                TRUE) == CSTR_EQUAL;
}

// Modules from outside Windows and Chrome's directory are what usually breaks
// Chrome++: input hooks, mouse gesture tools, font renderers, antivirus.
bool IsThirdParty(std::wstring_view path) {
  static const std::wstring windows_dir = [] {
    wchar_t dir[MAX_PATH] = {};
    ::GetWindowsDirectoryW(dir, MAX_PATH);
    return std::wstring(dir) + L"\\";
  }();
  static const std::wstring app_dir = GetAppDir() + L"\\";
  return !StartsWithIgnoreCase(path, windows_dir) &&
         !StartsWithIgnoreCase(path, app_dir);
}

void LogLoadedModules() {
  std::vector<HMODULE> modules(1024);
  DWORD needed = 0;
  if (!::EnumProcessModules(
          ::GetCurrentProcess(), modules.data(),
          static_cast<DWORD>(modules.size() * sizeof(HMODULE)), &needed)) {
    return;
  }
  modules.resize(std::min<size_t>(modules.size(), needed / sizeof(HMODULE)));
  for (const HMODULE module : modules) {
    wchar_t path[MAX_PATH] = {};
    if (::GetModuleFileNameW(module, path, MAX_PATH) && IsThirdParty(path)) {
      DebugLog(L"Third-party module: {}", path);
    }
  }
}

// https://learn.microsoft.com/en-us/windows/win32/devnotes/ldrdllnotification
struct LdrDllLoadedNotificationData {
  ULONG flags;
  const UNICODE_STRING* full_dll_name;
  const UNICODE_STRING* base_dll_name;
  PVOID dll_base;
  ULONG size_of_image;
};
constexpr ULONG kLdrDllNotificationReasonLoaded = 1;
using LdrDllNotificationFunction = VOID(CALLBACK*)(ULONG, const void*, PVOID);
using LdrRegisterDllNotificationFunction =
    NTSTATUS(NTAPI*)(ULONG, LdrDllNotificationFunction, PVOID, PVOID*);

VOID CALLBACK OnDllNotification(ULONG reason, const void* data, PVOID) {
  if (reason != kLdrDllNotificationReasonLoaded) {
    return;
  }
  const UNICODE_STRING* name =
      static_cast<const LdrDllLoadedNotificationData*>(data)->full_dll_name;
  const std::wstring_view path(name->Buffer, name->Length / sizeof(wchar_t));
  if (IsThirdParty(path)) {
    DebugLog(L"Third-party module loaded: {}", path);
  }
}

// https://learn.microsoft.com/en-us/windows/win32/devnotes/ldrregisterdllnotification
void WatchModuleLoads() {
  const auto register_notification =
      reinterpret_cast<LdrRegisterDllNotificationFunction>(::GetProcAddress(
          ::GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
  PVOID cookie = nullptr;
  if (!register_notification ||
      register_notification(0, OnDllNotification, nullptr, &cookie) != 0) {
    DebugLog(L"Can't watch module loads");
  }
}

}  // namespace

void LogProcessStart() {
  if (!IsDebugLogEnabled()) {
    return;
  }
  RotateOversizedLog();
  if (!GetSwitchValue(::GetCommandLineW(), L"--portable")) {
    return;
  }
  SYSTEMTIME now;
  ::GetLocalTime(&now);
  wchar_t date[16] = {};
  ::GetDateFormatEx(LOCALE_NAME_INVARIANT, 0, &now, L"yyyy'-'MM'-'dd", date,
                    static_cast<int>(std::size(date)), nullptr);
  DebugLog(L"---- Chrome++ {}, Chrome {}, {} ----",
           L"" RELEASE_VER_STR BUILD_ARCH,
           GetModuleVersion(::GetModuleHandleW(nullptr)), date);
  DebugLog(L"Command line: {}", ::GetCommandLineW());
}

void LogBrowserDetails() {
  if (!IsDebugLogEnabled()) {
    return;
  }
  DebugLog(L"Windows {}, display scale {}%", GetWindowsVersion(),
           ::MulDiv(GetSystemDpi(), 100, USER_DEFAULT_SCREEN_DPI));
  LogIni();
  LogLoadedModules();
  WatchModuleLoads();
}
