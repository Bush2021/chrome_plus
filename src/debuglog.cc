#include "debuglog.h"

#include <windows.h>

#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>

#include "command_line.h"
#include "config.h"
#include "utils.h"

const std::wstring& GetDebugLogPath() {
  static std::wstring log_path = GetAppDir() + L"\\Chrome++_Debug.log";
  return log_path;
}

bool IsDebugLogEnabled() {
#if defined(_DEBUG)
  return true;
#else
  return config.debug_log;
#endif
}

void WriteDebugLog(std::wstring_view fmt,
                   std::initializer_list<DebugLogArg> args) {
  // The launcher is the chrome.exe that relaunches itself with `--portable`.
  static const std::wstring process = [] {
    const LPWSTR command_line = ::GetCommandLineW();
    std::wstring type = GetSwitchValue(command_line, L"--type").value_or(L"");
    if (type.empty()) {
      type = GetSwitchValue(command_line, L"--portable") ? L"browser"
                                                         : L"launcher";
    }
    return std::to_wstring(::GetCurrentProcessId()) + L" " + type;
  }();
  // `swprintf_s` would link the CRT's printf, about 30 KB.
  SYSTEMTIME now;
  ::GetLocalTime(&now);
  wchar_t time[16] = {};
  ::GetTimeFormatEx(LOCALE_NAME_INVARIANT, 0, &now, L"HH':'mm':'ss", time,
                    static_cast<int>(std::size(time)));
  const std::wstring ms = std::to_wstring(now.wMilliseconds);
  std::wstring line = std::wstring(time) + L"." +
                      std::wstring(3 - ms.size(), L'0') + ms + L" [" + process +
                      L"] ";

  auto arg = args.begin();
  for (size_t i = 0; i < fmt.size(); ++i) {
    const wchar_t c = fmt[i];
    if ((c == L'{' || c == L'}') && i + 1 < fmt.size() && fmt[i + 1] == c) {
      line += c;
      ++i;
    } else if (c == L'{') {
      i = fmt.find(L'}', i);
      if (i == std::wstring_view::npos) {
        break;
      }
      if (arg != args.end()) {
        line += (arg++)->text();
      }
    } else {
      line += c;
    }
  }
  line += L"\r\n";

  const int size = ::WideCharToMultiByte(CP_UTF8, 0, line.data(),
                                         static_cast<int>(line.size()), nullptr,
                                         0, nullptr, nullptr);
  if (size <= 0) {
    return;
  }
  std::string utf8(size, '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()),
                        utf8.data(), size, nullptr, nullptr);

  // Each line is one append, so lines from Chrome's processes don't interleave.
  const HANDLE file =
      ::CreateFileW(GetDebugLogPath().c_str(), FILE_APPEND_DATA,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return;
  }
  DWORD written = 0;
  ::WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written,
              nullptr);
  ::CloseHandle(file);
}

std::wstring_view DebugLogArg::FormatInteger(unsigned long long magnitude,
                                             bool negative) {
  wchar_t* const end = std::end(digits_);
  wchar_t* begin = end;
  do {
    *--begin = static_cast<wchar_t>(L'0' + magnitude % 10);
    magnitude /= 10;
  } while (magnitude);
  if (negative) {
    *--begin = L'-';
  }
  return {begin, end};
}

std::wstring PointText(POINT pt) {
  return std::to_wstring(pt.x) + L"," + std::to_wstring(pt.y);
}

std::wstring RectText(const RECT& rect) {
  return L"(" + std::to_wstring(rect.left) + L"," + std::to_wstring(rect.top) +
         L"," + std::to_wstring(rect.right) + L"," +
         std::to_wstring(rect.bottom) + L")";
}
