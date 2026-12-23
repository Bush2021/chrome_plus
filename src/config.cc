#include "config.h"

#include <windows.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "ini.h"
#include "utils.h"

// `GetPrivateProfileString` drops a quotation mark from each end of the value,
// also when they belong to two switches, so take the value as it is written.
std::wstring Config::ReadCommandLine() {
  const auto entries = GetIniSection(L"general");
  const auto entry = std::ranges::find_if(entries, [](const auto& candidate) {
    return ::_wcsicmp(candidate.first.c_str(), L"command_line") == 0;
  });
  if (entry == entries.end()) {
    return {};
  }
  std::wstring value = entry->second;
  // One pair around everything can hold several switches, whose values can have
  // quotation marks of their own.
  if (value.size() > 1 && value.front() == L'"' && value.back() == L'"') {
    const size_t second = value.find(L'"', 1);
    if (second == value.size() - 1 || value[second - 1] == L'=') {
      value = value.substr(1, value.size() - 2);
    }
  }
  return value;
}

std::optional<std::wstring> Config::ReadDir(const wchar_t* key,
                                            const wchar_t* default_name) {
  const std::wstring dir = GetIniString(L"general", key);
  if (dir == L"none") {
    return std::nullopt;
  }
  if (dir.empty()) {
    return GetAbsolutePath(GetAppDir() + L"\\..\\" + default_name);
  }
  std::wstring expanded = ExpandEnvironmentPath(dir);
  ReplaceStringInPlace(expanded, L"%app%", GetAppDir());
  return GetAbsolutePath(expanded);
}

int Config::ReadHoverTabDelay() {
  constexpr int kDefaultDelayMs = 400;
  constexpr int kMaxDelayMs = 5000;
  const int delay = GetIniInt(L"tabs", L"hover_tab_delay", kDefaultDelayMs);
  return delay < 0 || delay > kMaxDelayMs ? kDefaultDelayMs : delay;
}

std::vector<std::wstring> Config::ReadNewTabNames() {
  return StringSplit(GetIniString(L"tabs", L"new_tab_disable_name"), L',',
                     L"\"");
}

std::vector<IniEntry> Config::ReadKeyMappings() {
  std::vector<IniEntry> mappings = GetIniSection(L"keymapping");
  std::erase_if(mappings,
                [](const IniEntry& mapping) { return mapping.second.empty(); });
  return mappings;
}

const Config config;
