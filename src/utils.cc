#include "utils.h"

#include <windows.h>

#include <shellapi.h>
#include <shlwapi.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "config.h"
#include "portable.h"

// Global variable definitions
HMODULE hInstance = nullptr;

std::wstring GetExePath() {
  // With long paths enabled the path can pass MAX_PATH, up to the 32767
  // characters of the `\\?\` form.
  constexpr DWORD kMaxLength = 32768;
  for (DWORD size = 512; size <= kMaxLength; size *= 2) {
    std::wstring path(size, L'\0');
    const DWORD length = ::GetModuleFileNameW(nullptr, path.data(), size);
    if (length == 0) {
      return L"";
    }
    if (length < size) {
      path.resize(length);
      return path;
    }
  }
  return L"";
}

// Global constants - use functions to avoid static initialization order issues
const std::wstring& GetAppDir() {
  static std::wstring app_dir =
      std::filesystem::path(GetExePath()).parent_path().wstring();
  return app_dir;
}

const std::wstring& GetIniPath() {
  static std::wstring ini_path = GetAppDir() + L"\\chrome++.ini";
  return ini_path;
}

const std::wstring& GetDebugLogPath() {
  static std::wstring log_path = GetAppDir() + L"\\Chrome++_Debug.log";
  return log_path;
}

bool IsDebugLogEnabled() {
#if defined(_DEBUG)
  return true;
#else
  return config.IsDebugLog();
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

// String manipulation functions
// Specify the delimiter and wrapper to split the string.
std::vector<std::wstring> StringSplit(std::wstring_view str,
                                      const wchar_t delim,
                                      std::wstring_view enclosure) {
  std::vector<std::wstring> result;
  auto parts = std::views::split(str, delim);
  for (const auto& part : parts) {
    std::wstring_view part_sv(part);
    if (!enclosure.empty()) {
      if (!part_sv.empty() && part_sv.front() == enclosure.front()) {
        part_sv.remove_prefix(1);
      }
      if (!part_sv.empty() && part_sv.back() == enclosure.back()) {
        part_sv.remove_suffix(1);
      }
    }
    result.emplace_back(part_sv);
  }
  return result;
}

std::vector<std::string> StringSplit(std::string_view str,
                                     const char delim,
                                     std::string_view enclosure) {
  std::vector<std::string> result;
  auto parts = std::views::split(str, delim);
  for (const auto& part : parts) {
    std::string_view part_sv(part);
    if (!enclosure.empty()) {
      if (!part_sv.empty() && part_sv.front() == enclosure.front()) {
        part_sv.remove_prefix(1);
      }
      if (!part_sv.empty() && part_sv.back() == enclosure.back()) {
        part_sv.remove_suffix(1);
      }
    }
    result.emplace_back(part_sv);
  }
  return result;
}

// Compression html.
std::string& ltrim(std::string& s) {
  auto it = std::ranges::find_if_not(
      s, [](unsigned char c) { return std::isspace(c); });
  s.erase(s.begin(), it);
  return s;
}

std::string& rtrim(std::string& s) {
  auto reversed_view = s | std::views::reverse;
  auto it = std::ranges::find_if_not(
      reversed_view, [](unsigned char c) { return std::isspace(c); });
  s.erase(it.base(), s.end());
  return s;
}

std::string& trim(std::string& s) {
  return ltrim(rtrim(s));
}

void compression_html(std::string& html) {
  auto lines = StringSplit(html, '\n');
  html.clear();
  for (auto& line : lines) {
    html += '\n';
    html += trim(line);
  }
}

bool ReplaceStringInPlace(std::string& subject,
                          std::string_view search,
                          std::string_view replace) {
  bool find = false;
  size_t pos = 0;
  while ((pos = subject.find(search, pos)) != std::string::npos) {
    subject.replace(pos, search.length(), replace);
    pos += replace.length();
    find = true;
  }
  return find;
}

bool ReplaceStringInPlace(std::wstring& subject,
                          std::wstring_view search,
                          std::wstring_view replace) {
  bool find = false;
  size_t pos = 0;
  while ((pos = subject.find(search, pos)) != std::wstring::npos) {
    subject.replace(pos, search.length(), replace);
    pos += replace.length();
    find = true;
  }
  return find;
}

std::wstring QuoteSpaceIfNeeded(const std::wstring& str) {
  if (!str.contains(L' ')) {
    return str;
  }

  std::wstring escaped(L"\"");
  for (auto c : str) {
    if (c == L'"') {
      escaped += L'"';
    }
    escaped += c;
  }
  escaped += L'"';
  return escaped;
}

std::wstring JoinArgsString(const std::vector<std::wstring>& lines,
                            std::wstring_view delimiter) {
  if (lines.empty()) {
    return L"";
  }
  return lines | std::views::transform(QuoteSpaceIfNeeded) |
         std::views::join_with(delimiter) | std::ranges::to<std::wstring>();
}

// Search memory.
std::span<uint8_t> SearchMemory(std::span<uint8_t> src,
                                std::span<const uint8_t> sub) {
  if (src.empty() || sub.empty() || src.size() < sub.size()) {
    return {};
  }
  auto it = std::search(src.begin(), src.end(),
                        std::boyer_moore_searcher(sub.begin(), sub.end()));
  if (it != src.end()) {
    return src.subspan(std::distance(src.begin(), it));
  }
  return {};
}

uint64_t Fnv1aHash(std::span<const std::byte> bytes) {
  uint64_t hash = 14695981039346656037ULL;
  for (std::byte b : bytes) {
    hash ^= static_cast<uint64_t>(b);
    hash *= 1099511628211ULL;
  }
  return hash;
}

std::wstring GetIniString(const wchar_t* section,
                          const wchar_t* key,
                          const wchar_t* default_value) {
  std::vector<TCHAR> buffer(100);
  DWORD bytesread = 0;
  do {
    bytesread = ::GetPrivateProfileStringW(
        section, key, default_value, buffer.data(),
        static_cast<DWORD>(buffer.size()), GetIniPath().c_str());
    if (bytesread >= buffer.size() - 1) {
      buffer.resize(buffer.size() * 2);
    } else {
      break;
    }
  } while (true);

  return std::wstring(buffer.data());
}

int GetIniInt(const wchar_t* section, const wchar_t* key, int default_value) {
  return static_cast<int>(::GetPrivateProfileIntW(section, key, default_value,
                                                  GetIniPath().c_str()));
}

std::wstring GetAbsolutePath(const std::wstring& path) {
  const DWORD size = ::GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
  if (size == 0) {
    return path;
  }
  std::wstring buffer(size, L'\0');
  const DWORD length =
      ::GetFullPathNameW(path.c_str(), size, buffer.data(), nullptr);
  if (length == 0 || length >= size) {
    return path;
  }
  buffer.resize(length);
  return buffer;
}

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

std::wstring ExpandEnvironmentPath(const std::wstring& path) {
  std::vector<wchar_t> buffer(MAX_PATH);
  size_t ExpandedLength = ::ExpandEnvironmentStrings(
      path.c_str(), &buffer[0], static_cast<DWORD>(buffer.size()));
  if (ExpandedLength > buffer.size()) {
    buffer.resize(ExpandedLength);
    ExpandedLength = ::ExpandEnvironmentStrings(
        path.c_str(), &buffer[0], static_cast<DWORD>(buffer.size()));
  }
  return std::wstring(&buffer[0], 0, ExpandedLength);
}

// `GetFileVersionInfoW` would go through this DLL's own forwarding exports,
// so read the resource directly. `VS_FIXEDFILEINFO` is DWORD-aligned inside
// it and starts with a fixed signature.
// https://learn.microsoft.com/en-us/windows/win32/menurc/vs-versioninfo
std::wstring GetModuleVersion(HMODULE module) {
  if (!module) {
    return L"";
  }
  const HRSRC resource =
      ::FindResourceW(module, MAKEINTRESOURCEW(VS_VERSION_INFO), RT_VERSION);
  if (!resource) {
    return L"";
  }
  const DWORD size = ::SizeofResource(module, resource);
  const HGLOBAL loaded = ::LoadResource(module, resource);
  const auto* data =
      loaded ? static_cast<const BYTE*>(::LockResource(loaded)) : nullptr;
  if (!data) {
    return L"";
  }
  for (DWORD offset = 0; offset + sizeof(VS_FIXEDFILEINFO) <= size;
       offset += sizeof(DWORD)) {
    VS_FIXEDFILEINFO info;
    memcpy(&info, data + offset, sizeof(info));
    if (info.dwSignature != VS_FFI_SIGNATURE) {
      continue;
    }
    if (info.dwFileVersionMS == 0 && info.dwFileVersionLS == 0) {
      return L"";
    }
    return std::to_wstring(HIWORD(info.dwFileVersionMS)) + L"." +
           std::to_wstring(LOWORD(info.dwFileVersionMS)) + L"." +
           std::to_wstring(HIWORD(info.dwFileVersionLS)) + L"." +
           std::to_wstring(LOWORD(info.dwFileVersionLS));
  }
  return L"";
}

HWND GetTopWnd(HWND hwnd) {
  while (::GetParent(hwnd) && ::IsWindowVisible(::GetParent(hwnd))) {
    hwnd = ::GetParent(hwnd);
  }
  return hwnd;
}

void ExecuteCommand(int id, HWND hwnd) {
  if (hwnd == 0) {
    hwnd = GetForegroundWindow();
  }
  // A null hwnd would turn the PostMessage below into a thread message.
  if (!hwnd) {
    return;
  }
  // Browser commands are window-scoped. Callers often pass the HWND under the
  // cursor (child widget / render host); route to the top-level frame.
  if (const HWND root = ::GetAncestor(hwnd, GA_ROOT)) {
    hwnd = root;
  }
  // Post, do not Send: frequently called from the UI-thread mouse hook
  // (double-click close). A synchronous SendMessageTimeout can re-enter
  // Chrome while the hook is still on the stack and break the next
  // window gesture after close.
  ::PostMessageW(hwnd, WM_SYSCOMMAND, id, 0);
}

void LaunchCommands(const std::wstring& get_commands, DWORD wait_ms) {
  auto commands = StringSplit(
      get_commands,
      L';');  // Quotes should not be used as they can cause errors with paths
              // that contain spaces. Since semicolons rarely appear in names
              // and commands, they are used as delimiters.
  if (commands.empty()) {
    return;
  }
  const std::wstring comspec = ExpandEnvironmentPath(L"%ComSpec%");
  std::vector<HANDLE> processes;
  for (const auto& command : commands) {
    if (command.empty()) {
      continue;
    }
    std::wstring expanded_path = ExpandEnvironmentPath(command);
    ReplaceStringInPlace(expanded_path, L"%app%", GetAppDir());

    // `cmd` waits for the program it runs, so waiting for `cmd` while Chrome
    // runs blocks Chrome and hid IDM's floating bar. See:
    // https://github.com/Bush2021/chrome_plus/issues/130#issuecomment-2925782726
    // `CREATE_NO_WINDOW` hides the console that `cmd` and console programs
    // share, and GUI programs keep their windows. A command that needs a
    // console opens one with `start "" <command>`. See:
    // https://learn.microsoft.com/en-us/windows/win32/procthread/process-creation-flags
    // `/s` stays out: it strips the quotes around a lone path with spaces,
    // which GetPrivateProfileString has already taken from the INI value. See:
    // https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/cmd
    std::wstring command_line = LR"(cmd /d /c ")" + expanded_path + LR"(")";
    STARTUPINFOW startup_info{.cb = sizeof(STARTUPINFOW)};
    PROCESS_INFORMATION process_info{};
    if (::CreateProcessW(comspec.c_str(), command_line.data(), nullptr, nullptr,
                         FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                         &startup_info, &process_info)) {
      ::CloseHandle(process_info.hThread);
      processes.emplace_back(process_info.hProcess);
      DebugLog(L"Process {}: {}", process_info.dwProcessId, command_line);
    } else {
      DebugLog(L"Can't run {}: error {}", command_line, ::GetLastError());
    }
  }
  if (!processes.empty()) {
    ::WaitForMultipleObjects(static_cast<DWORD>(processes.size()),
                             processes.data(), TRUE, wait_ms);
  }
  for (const HANDLE process : processes) {
    // A command `cmd` can't find exits with 9009, and one still running past
    // the wait with `STILL_ACTIVE` (259).
    DWORD exit_code = 0;
    if (wait_ms > 0 && ::GetExitCodeProcess(process, &exit_code)) {
      DebugLog(L"Process {} exit code: {}", ::GetProcessId(process), exit_code);
    }
    ::CloseHandle(process);
  }
}

[[nodiscard]] bool IsChromeWindow(HWND hwnd) {
  std::array<wchar_t, 256> class_name_buffer{};
  const int length =
      ::GetClassNameW(hwnd, class_name_buffer.data(),
                      static_cast<int>(class_name_buffer.size()));
  if (length == 0) {
    return false;
  }
  const std::wstring_view class_name_view{class_name_buffer.data(),
                                          static_cast<std::size_t>(length)};
  constexpr std::wstring_view target_prefix = L"Chrome_WidgetWin_";
  return class_name_view.starts_with(target_prefix);
}

HWND GetChromeRootWindowAt(POINT pt) {
  const HWND hwnd = ::WindowFromPoint(pt);
  const HWND root = hwnd ? ::GetAncestor(hwnd, GA_ROOT) : nullptr;
  return root && IsChromeWindow(root) ? root : nullptr;
}

namespace {

INPUT MakeKeyInput(UINT key, bool key_up) {
  INPUT input = {};
  // `SendInput` takes physical buttons, so a logical left or right click has
  // to be swapped back when the user swapped the mouse buttons.
  const bool swapped = ::GetSystemMetrics(SM_SWAPBUTTON) != 0;
  switch (key) {
    case VK_LBUTTON:
    case VK_RBUTTON:
      input.type = INPUT_MOUSE;
      if ((key == VK_LBUTTON) != swapped) {
        input.mi.dwFlags = key_up ? MOUSEEVENTF_LEFTUP : MOUSEEVENTF_LEFTDOWN;
      } else {
        input.mi.dwFlags = key_up ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_RIGHTDOWN;
      }
      input.mi.dwExtraInfo = GetMagicCode();
      break;
    case VK_MBUTTON:
      input.type = INPUT_MOUSE;
      input.mi.dwFlags = key_up ? MOUSEEVENTF_MIDDLEUP : MOUSEEVENTF_MIDDLEDOWN;
      input.mi.dwExtraInfo = GetMagicCode();
      break;
    default:
      input.type = INPUT_KEYBOARD;
      input.ki.wVk = static_cast<WORD>(key);
      input.ki.dwFlags = key_up ? KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP
                                : KEYEVENTF_EXTENDEDKEY;
      input.ki.dwExtraInfo = GetMagicCode();
      break;
  }
  return input;
}

}  // namespace

void SendKey(std::initializer_list<UINT> keys) {
  std::vector<INPUT> inputs;
  inputs.reserve(keys.size() * 2);
  for (const UINT key : keys) {
    inputs.push_back(MakeKeyInput(key, /*key_up=*/false));
  }
  for (const UINT key : keys) {
    inputs.push_back(MakeKeyInput(key, /*key_up=*/true));
  }
  ::SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

namespace {

// Modifier keys mapping
constexpr std::pair<std::wstring_view, UINT> kModifierKeys[] = {
    {L"shift", MOD_SHIFT},     {L"ctrl", MOD_CONTROL},
    {L"control", MOD_CONTROL},  // alias
    {L"alt", MOD_ALT},         {L"win", MOD_WIN},
};

// Special virtual keys mapping
constexpr std::pair<std::wstring_view, UINT> kSpecialKeys[] = {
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

constexpr bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::towlower(a[i]) != std::towlower(b[i]))  // case-insensitive
      return false;
  }
  return true;
}

template <size_t N>
constexpr std::optional<UINT> FindInKeyMap(
    std::wstring_view key,
    const std::pair<std::wstring_view, UINT> (&map)[N]) {
  for (const auto& [name, code] : map) {
    if (EqualsIgnoreCase(key, name))
      return code;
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

// Parse single character key (A-Z, 0-9, symbols)
std::optional<UINT> ParseCharacterKey(std::wstring_view key) {
  if (key.size() != 1)
    return std::nullopt;

  wchar_t ch = key[0];
  if (std::iswalnum(ch))
    return static_cast<UINT>(std::towupper(ch));

  // For other characters, use `VkKeyScan`
  SHORT scan = ::VkKeyScanW(ch);
  if (scan != -1)
    return LOBYTE(scan);

  return std::nullopt;
}

}  // namespace

UINT ParseHotkeys(std::wstring_view keys, bool no_repeat) {
  UINT modifiers = 0;
  UINT virtual_key = 0;

  for (const auto& part : std::views::split(keys, L'+')) {
    std::wstring_view key(part.begin(), part.end());
    if (key.empty())
      continue;
    if (auto mod = FindInKeyMap(key, kModifierKeys)) {
      modifiers |= *mod;
      continue;
    }
    if (auto vk = FindInKeyMap(key, kSpecialKeys)) {
      virtual_key = *vk;
      continue;
    }
    if (auto vk = ParseFunctionKey(key)) {
      virtual_key = *vk;
      continue;
    }
    if (auto vk = ParseCharacterKey(key))
      virtual_key = *vk;
  }

  if (no_repeat)
    modifiers |= MOD_NOREPEAT;

  return MAKELPARAM(modifiers, virtual_key);
}
