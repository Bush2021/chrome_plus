#ifndef CHROME_PLUS_SRC_DEBUGLOG_H_
#define CHROME_PLUS_SRC_DEBUGLOG_H_

#include <windows.h>

#include <stdint.h>

#include <concepts>
#include <format>
#include <initializer_list>
#include <string>
#include <string_view>

// Chrome++_Debug.log beside chrome.exe. Written when `debug_log` is on, and
// always in debug builds.
const std::wstring& GetDebugLogPath();
bool IsDebugLogEnabled();

// An argument of `DebugLog`. It only refers to the value, which `WriteDebugLog`
// turns into text, so a call costs next to nothing while the log is off.
class DebugLogArg {
 public:
  DebugLogArg(std::wstring_view text)
      : kind_(Kind::kText), data_(text.data()), number_(text.size()) {}
  DebugLogArg(const wchar_t* text) : DebugLogArg(std::wstring_view(text)) {}
  template <std::integral T>
  DebugLogArg(T number)
      : kind_(Kind::kNumber), number_(static_cast<int64_t>(number)) {}
  DebugLogArg(const POINT& point) : kind_(Kind::kPoint), data_(&point) {}

  void AppendTo(std::wstring& line) const;

 private:
  enum class Kind { kText, kNumber, kPoint };

  Kind kind_;
  const void* data_ = nullptr;
  int64_t number_ = 0;
};

void WriteDebugLog(std::string_view fmt,
                   std::initializer_list<DebugLogArg> args);

// "x,y" and "(left,top,right,bottom)", as in the debug log.
std::wstring PointText(const POINT& point);
std::wstring RectText(const RECT& rect);

// `std::format_string` checks at compile time that `fmt` has a field for each
// argument, but the line is built by `WriteDebugLog`: `std::format` would add
// about 200 KB to the DLL. So a field takes no format spec. `fmt` is ASCII.
template <typename>
struct DebugLogField {
  using Type = int;
};
template <typename... Args>
void DebugLog(std::format_string<typename DebugLogField<Args>::Type...> fmt,
              const Args&... args) {
  WriteDebugLog(fmt.get(), {DebugLogArg(args)...});
}

#endif  // CHROME_PLUS_SRC_DEBUGLOG_H_
