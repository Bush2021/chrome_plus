#include "userdatadir.h"

#include <windows.h>

#include <string>

namespace {

// Returns the ID of the user data directory this process owns as a browser,
// empty when it doesn't own one yet. `ProcessSingleton::Create` in
// chrome/browser/process_singleton_win.cc titles a message window with the
// directory. `base/win/message_window.cc` names the class, which other windows
// of the process share, but their titles aren't directories.
std::wstring FindOwnedUserDataDirId() {
  constexpr wchar_t kWindowClass[] = L"Chrome_MessageWindow";
  for (HWND window =
           ::FindWindowExW(HWND_MESSAGE, nullptr, kWindowClass, nullptr);
       window;
       window = ::FindWindowExW(HWND_MESSAGE, window, kWindowClass, nullptr)) {
    DWORD process_id = 0;
    ::GetWindowThreadProcessId(window, &process_id);
    if (process_id != ::GetCurrentProcessId()) {
      continue;
    }
    wchar_t title[MAX_PATH] = {};
    ::GetWindowTextW(window, title, MAX_PATH);
    std::wstring directory_id = GetDirectoryId(title);
    if (!directory_id.empty()) {
      return directory_id;
    }
  }
  return L"";
}

}  // namespace

std::wstring WaitForOwnedUserDataDirId() {
  constexpr DWORD kPollMs = 50;
  std::wstring directory_id = FindOwnedUserDataDirId();
  while (directory_id.empty()) {
    ::Sleep(kPollMs);
    directory_id = FindOwnedUserDataDirId();
  }
  return directory_id;
}

std::wstring GetDirectoryId(const std::wstring& path) {
  const HANDLE directory = ::CreateFileW(
      path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (directory == INVALID_HANDLE_VALUE) {
    return L"";
  }
  // The file index and the volume serial number identify a file on a computer:
  // https://learn.microsoft.com/en-us/windows/win32/api/fileapi/ns-fileapi-by_handle_file_information
  BY_HANDLE_FILE_INFORMATION info{};
  const BOOL succeeded = ::GetFileInformationByHandle(directory, &info);
  ::CloseHandle(directory);
  if (!succeeded) {
    return L"";
  }
  return std::to_wstring(info.dwVolumeSerialNumber) + L"-" +
         std::to_wstring(info.nFileIndexHigh) + L"-" +
         std::to_wstring(info.nFileIndexLow);
}
