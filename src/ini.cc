#include "ini.h"

#include <windows.h>

#include <cwchar>
#include <string>
#include <string_view>
#include <vector>

#include "utils.h"

const std::wstring& GetIniPath() {
  static std::wstring ini_path = GetAppDir() + L"\\chrome++.ini";
  return ini_path;
}

std::wstring GetIniString(const wchar_t* section,
                          const wchar_t* key,
                          const wchar_t* default_value) {
  std::vector<wchar_t> buffer(100);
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

bool GetIniBool(const wchar_t* section,
                const wchar_t* key,
                bool default_value) {
  return GetIniInt(section, key, default_value) != 0;
}

std::vector<std::wstring> GetIniLines(const wchar_t* section) {
  // The most that Windows returns.
  std::vector<wchar_t> buffer(32767);
  ::GetPrivateProfileSectionW(section, buffer.data(),
                              static_cast<DWORD>(buffer.size()),
                              GetIniPath().c_str());
  std::vector<std::wstring> lines;
  for (const wchar_t* line = buffer.data(); *line;
       line += lines.back().size() + 1) {
    lines.emplace_back(line);
  }
  return lines;
}

std::vector<IniEntry> GetIniSection(const wchar_t* section) {
  std::vector<IniEntry> entries;
  for (const std::wstring& line : GetIniLines(section)) {
    const std::wstring_view entry(line);
    const auto equals = entry.find(L'=');
    if (equals == std::wstring_view::npos) {
      continue;
    }
    const std::wstring_view key = TrimSpaces(entry.substr(0, equals));
    if (!key.empty()) {
      entries.emplace_back(key, TrimSpaces(entry.substr(equals + 1)));
    }
  }
  return entries;
}
