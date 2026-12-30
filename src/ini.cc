#include "ini.h"

#include <windows.h>

#include <winternl.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "utils.h"

#pragma comment(lib, "ntdll.lib")

// What `GetPrivateProfileInt` reads a number with.
// https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlunicodestringtointeger
extern "C" NTSTATUS NTAPI RtlUnicodeStringToInteger(PCUNICODE_STRING string,
                                                    ULONG base,
                                                    PULONG value);

const std::wstring& GetIniPath() {
  static std::wstring ini_path = GetAppDir() + L"\\chrome++.ini";
  return ini_path;
}

std::vector<std::wstring> GetIniLines(const wchar_t* section,
                                      const std::wstring& path) {
  std::vector<wchar_t> buffer(16384);
  // A section that doesn't fit comes back cut, two characters short of the
  // buffer.
  while (::GetPrivateProfileSectionW(section, buffer.data(),
                                     static_cast<DWORD>(buffer.size()),
                                     path.c_str()) == buffer.size() - 2) {
    buffer.resize(buffer.size() * 2);
  }
  std::vector<std::wstring> lines;
  for (const wchar_t* line = buffer.data(); *line;
       line += lines.back().size() + 1) {
    lines.emplace_back(line);
  }
  return lines;
}

IniSection::IniSection(const wchar_t* name, const std::wstring& path) {
  for (const std::wstring& line : GetIniLines(name, path)) {
    const std::wstring_view entry(line);
    const auto equals = entry.find(L'=');
    if (equals == std::wstring_view::npos) {
      continue;
    }
    const std::wstring_view key = TrimSpaces(entry.substr(0, equals));
    if (!key.empty()) {
      entries_.push_back(
          {.key = std::wstring(key),
           .value = std::wstring(TrimSpaces(entry.substr(equals + 1)))});
    }
  }
}

const std::wstring* IniSection::Find(std::wstring_view key) const {
  const auto entry =
      std::ranges::find_if(entries_, [key](const IniEntry& candidate) {
        return EqualsIgnoreCase(candidate.key, key);
      });
  return entry == entries_.end() ? nullptr : &entry->value;
}

std::wstring IniSection::GetString(std::wstring_view key) const {
  const std::wstring* const value = Find(key);
  if (!value) {
    return {};
  }
  const bool quoted = value->size() > 1 && value->front() == value->back() &&
                      (value->front() == L'"' || value->front() == L'\'');
  return quoted ? value->substr(1, value->size() - 2) : *value;
}

int IniSection::GetInt(std::wstring_view key, int default_value) const {
  const std::wstring text = GetString(key);
  if (text.empty()) {
    return default_value;
  }
  UNICODE_STRING string;
  ::RtlInitUnicodeString(&string, text.c_str());
  ULONG value = 0;
  ::RtlUnicodeStringToInteger(&string, 0, &value);
  return static_cast<int>(value);
}

bool IniSection::GetBool(std::wstring_view key, bool default_value) const {
  return GetInt(key, default_value) != 0;
}
