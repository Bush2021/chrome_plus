#ifndef CHROME_PLUS_SRC_INI_H_
#define CHROME_PLUS_SRC_INI_H_

#include <string>
#include <string_view>
#include <utility>
#include <vector>

const std::wstring& GetIniPath();
// Returns the lines of `section` as they are written.
std::vector<std::wstring> GetIniLines(const wchar_t* section,
                                      const std::wstring& path = GetIniPath());

using IniEntry = std::pair<std::wstring, std::wstring>;

// One section of chrome++.ini. Windows opens and reads the whole file for each
// value that it is asked for, so this reads the section once.
class IniSection {
 public:
  explicit IniSection(const wchar_t* name,
                      const std::wstring& path = GetIniPath());

  // The keys and values in order, quotation marks included.
  const std::vector<IniEntry>& entries() const { return entries_; }

  // Returns the value of the first `key`, in any case, as it is written, or
  // null when there is none.
  const std::wstring* Find(std::wstring_view key) const;

  // These read a value as `GetPrivateProfileString` and `GetPrivateProfileInt`
  // do. Each returns the default when the section doesn't have `key`.
  std::wstring GetString(std::wstring_view key) const;
  int GetInt(std::wstring_view key, int default_value) const;
  bool GetBool(std::wstring_view key, bool default_value) const;

 private:
  std::vector<IniEntry> entries_;
};

#endif  // CHROME_PLUS_SRC_INI_H_
