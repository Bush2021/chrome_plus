#ifndef CHROME_PLUS_SRC_INI_H_
#define CHROME_PLUS_SRC_INI_H_

#include <string>
#include <utility>
#include <vector>

const std::wstring& GetIniPath();

// Each returns the default when chrome++.ini doesn't have `key`.
std::wstring GetIniString(const wchar_t* section,
                          const wchar_t* key,
                          const wchar_t* default_value = L"");
int GetIniInt(const wchar_t* section, const wchar_t* key, int default_value);
bool GetIniBool(const wchar_t* section, const wchar_t* key, bool default_value);

// Returns the lines of `section` as they are written.
std::vector<std::wstring> GetIniLines(const wchar_t* section);
using IniEntry = std::pair<std::wstring, std::wstring>;
// Returns the keys and values of `section` in order, quotation marks included.
std::vector<IniEntry> GetIniSection(const wchar_t* section);

#endif  // CHROME_PLUS_SRC_INI_H_
