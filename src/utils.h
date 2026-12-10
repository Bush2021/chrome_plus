#ifndef CHROME_PLUS_SRC_UTILS_H_
#define CHROME_PLUS_SRC_UTILS_H_

#include <windows.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Global variable declaration
extern HMODULE hInstance;

// Constants
consteval uint32_t GetMagicCode() {
  return 0x1603ABD9;
}

// Chrome command IDs
// https://source.chromium.org/chromium/chromium/src/+/main:chrome/app/chrome_command_ids.h?q=chrome_command_ids.h&ss=chromium%2Fchromium%2Fsrc
inline constexpr int IDC_NEW_TAB = 34014;
inline constexpr int IDC_CLOSE_TAB = 34015;
inline constexpr int IDC_SELECT_NEXT_TAB = 34016;
inline constexpr int IDC_SELECT_PREVIOUS_TAB = 34017;
inline constexpr int IDC_SHOW_TRANSLATE = 35009;
inline constexpr int IDC_WINDOW_CLOSE_OTHER_TABS = 35023;

// Global constants - use functions to avoid static initialization order issues
// Returns the path of this process's executable, empty when it can't be read.
std::wstring GetExePath();
const std::wstring& GetAppDir();
const std::wstring& GetIniPath();

// String manipulation function declarations
// Specify the delimiter and wrapper to split the string.
std::vector<std::wstring> StringSplit(std::wstring_view str,
                                      const wchar_t delim,
                                      std::wstring_view enclosure = L"");
std::vector<std::string> StringSplit(std::string_view str,
                                     const char delim,
                                     std::string_view enclosure = "");

// HTML compression functions
void compression_html(std::string& html);

bool ReplaceStringInPlace(std::string& subject,
                          std::string_view search,
                          std::string_view replace);

bool ReplaceStringInPlace(std::wstring& subject,
                          std::wstring_view search,
                          std::wstring_view replace);

std::wstring QuoteSpaceIfNeeded(const std::wstring& str);

std::wstring JoinArgsString(const std::vector<std::wstring>& lines,
                            std::wstring_view delimiter);

// Memory and module search functions
std::span<uint8_t> SearchMemory(std::span<uint8_t> src,
                                std::span<const uint8_t> sub);

// Returns the 64-bit FNV-1a hash of `bytes`. Not collision resistant.
uint64_t Fnv1aHash(std::span<const std::byte> bytes);

// Parse the INI file
std::wstring GetIniString(const wchar_t* section,
                          const wchar_t* key,
                          const wchar_t* default_value);
int GetIniInt(const wchar_t* section, const wchar_t* key, int default_value);

// Returns the absolute, normalized form of `path`, or `path` unchanged when
// it can't be resolved.
std::wstring GetAbsolutePath(const std::wstring& path);

// Returns an ID shared by every path to a directory, empty when it can't be
// opened.
std::wstring GetDirectoryId(const std::wstring& path);

// Blocks until this process owns its user data directory as the browser, and
// returns the directory's ID. A `--portable` process that hands its command
// line to the running browser never does, so call it on a thread of its own.
std::wstring WaitForOwnedUserDataDirId();

// Expand environment variables in the path
std::wstring ExpandEnvironmentPath(const std::wstring& path);

// Returns the file version in `module`'s version resource, such as
// "160.0.8195.4", empty when it has none.
std::wstring GetModuleVersion(HMODULE module);

// Chrome++_Debug.log beside chrome.exe. Written when `debug_log` is on, and
// always in debug builds.
const std::wstring& GetDebugLogPath();
bool IsDebugLogEnabled();

// An argument of `DebugLog` as text. It views strings and keeps numbers in
// a buffer of its own, so a call site builds no string unless it passes one.
class DebugLogArg {
 public:
  DebugLogArg(std::wstring_view text) : text_(text) {}
  DebugLogArg(const wchar_t* text) : text_(text) {}
  template <std::integral T>
  DebugLogArg(T value) {
    if constexpr (std::is_signed_v<T>) {
      const auto magnitude = static_cast<unsigned long long>(value);
      text_ = FormatInteger(value < 0 ? 0 - magnitude : magnitude, value < 0);
    } else {
      text_ = FormatInteger(value, false);
    }
  }
  DebugLogArg(const DebugLogArg&) = delete;
  DebugLogArg& operator=(const DebugLogArg&) = delete;
  std::wstring_view text() const { return text_; }

 private:
  std::wstring_view FormatInteger(unsigned long long magnitude, bool negative);

  wchar_t digits_[21];
  std::wstring_view text_;
};

void WriteDebugLog(std::wstring_view fmt,
                   std::initializer_list<DebugLogArg> args);

// `DebugLog` fields for screen coordinates: "x,y" and
// "(left,top,right,bottom)".
std::wstring PointText(POINT pt);
std::wstring RectText(const RECT& rect);

// `std::wformat_string` checks the fields at compile time, but the line is
// built by `WriteDebugLog`: `std::format` would add about 200 KB to the DLL.
// So a field takes no format spec.
template <typename... Args>
void DebugLog(std::wformat_string<Args...> fmt, Args&&... args) {
  if (IsDebugLogEnabled()) {
    WriteDebugLog(fmt.get(), {DebugLogArg(args)...});
  }
}

// Window and message processing functions
HWND GetTopWnd(HWND hwnd);
void ExecuteCommand(int id, HWND hwnd = 0);
void LaunchCommands(const std::wstring& get_commands, DWORD wait_ms = 0);
[[nodiscard]] bool IsChromeWindow(HWND hwnd);
// Returns nullptr when the window under `pt` is not part of Chrome.
[[nodiscard]] HWND GetChromeRootWindowAt(POINT pt);

// Presses `keys` in order, then releases them in the same order. Mouse
// buttons are sent as mouse input. Every event carries `GetMagicCode()`.
void SendKey(std::initializer_list<UINT> keys);

// Parse hotkey string like "Ctrl+Shift+A" into MAKELPARAM(modifiers, vk)
// Supports modifiers: shift, ctrl/control, alt, win
// Supports keys: F1-F24, A-Z, 0-9, arrow keys, special keys (esc, tab, etc.)
// Returns: LOWORD = modifiers, HIWORD = virtual key code
// no_repeat: if true, adds MOD_NOREPEAT flag (default for `RegisterHotKey`)
UINT ParseHotkeys(std::wstring_view keys, bool no_repeat = true);

#endif  // CHROME_PLUS_SRC_UTILS_H_
