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
  return GetConfig().debug_log;
#endif
}

void WriteDebugLog(std::string_view fmt,
                   std::initializer_list<DebugLogArg> args) {
  if (!IsDebugLogEnabled()) {
    return;
  }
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
    const char c = fmt[i];
    if ((c == '{' || c == '}') && i + 1 < fmt.size() && fmt[i + 1] == c) {
      line += c;
      ++i;
    } else if (c == '{') {
      i = fmt.find('}', i);
      if (i == std::string_view::npos) {
        break;
      }
      if (arg != args.end()) {
        (arg++)->AppendTo(line);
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

void DebugLogArg::AppendTo(std::wstring& line) const {
  switch (kind_) {
    case Kind::kText:
      line.append(static_cast<const wchar_t*>(data_),
                  static_cast<size_t>(number_));
      break;
    case Kind::kNumber:
      line += std::to_wstring(number_);
      break;
    case Kind::kPoint:
      line += PointText(*static_cast<const POINT*>(data_));
      break;
  }
}

std::wstring PointText(const POINT& point) {
  std::wstring text = std::to_wstring(point.x);
  text += L',';
  text += std::to_wstring(point.y);
  return text;
}

std::wstring RectText(const RECT& rect) {
  std::wstring text = L"(";
  text += PointText({rect.left, rect.top});
  text += L',';
  text += PointText({rect.right, rect.bottom});
  text += L')';
  return text;
}
