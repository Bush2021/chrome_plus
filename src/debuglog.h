#ifndef CHROME_PLUS_SRC_DEBUGLOG_H_
#define CHROME_PLUS_SRC_DEBUGLOG_H_

#include <windows.h>

#include <concepts>
#include <format>
#include <initializer_list>
#include <string>
#include <string_view>
#include <type_traits>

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

#endif  // CHROME_PLUS_SRC_DEBUGLOG_H_
