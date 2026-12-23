#ifndef CHROME_PLUS_SRC_UTILS_H_
#define CHROME_PLUS_SRC_UTILS_H_

#include <windows.h>

#include <string>
#include <string_view>
#include <vector>

// Returns the path of this process's executable, empty when it can't be read.
std::wstring GetExePath();
const std::wstring& GetAppDir();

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

#endif  // CHROME_PLUS_SRC_UTILS_H_
