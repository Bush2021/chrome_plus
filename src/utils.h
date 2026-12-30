#ifndef CHROME_PLUS_SRC_UTILS_H_
#define CHROME_PLUS_SRC_UTILS_H_

#include <windows.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Returns the path of this process's executable, empty when it can't be read.
std::wstring GetExePath();
const std::wstring& GetAppDir();

// Compares as Windows compares file names and registry keys.
bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b);
bool ContainsIgnoreCase(std::wstring_view text, std::wstring_view part);

// Returns the number that `text` is, or nothing when `text` has anything but
// digits, is empty or doesn't fit.
std::optional<int> ParseNumber(std::wstring_view text);

std::wstring_view TrimSpaces(std::wstring_view text);
// Splits `str` at each `delim`. With `enclosure`, also trims spaces and one
// pair of it from each part.
std::vector<std::wstring> StringSplit(std::wstring_view str,
                                      const wchar_t delim,
                                      std::wstring_view enclosure = L"");

bool ReplaceStringInPlace(std::wstring& subject,
                          std::wstring_view search,
                          std::wstring_view replace);

// Returns the absolute, normalized form of `path`, or `path` unchanged when
// it can't be resolved.
std::wstring GetAbsolutePath(const std::wstring& path);

// Returns `path` with its environment variables expanded.
std::wstring ExpandEnvironmentPath(const std::wstring& path);

// Returns the file version in `module`'s version resource, such as
// "160.0.8195.4", empty when it has none.
std::wstring GetModuleVersion(HMODULE module);

// Runs `function` on a thread of its own. `std::thread` would add about 26 KB
// to the DLL.
void StartThread(DWORD(WINAPI* function)(void*));

#endif  // CHROME_PLUS_SRC_UTILS_H_
