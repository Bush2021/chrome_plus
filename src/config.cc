#include "config.h"

#include <windows.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ini.h"
#include "utils.h"

// `GetString` drops a quotation mark from each end of the value, also when they
// belong to two switches, so take the value as it is written.
std::wstring Config::ReadCommandLine() const {
  const std::wstring* const entry = general_.Find(L"command_line");
  if (!entry) {
    return {};
  }
  std::wstring value = *entry;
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

std::optional<std::wstring> Config::ReadDir(std::wstring_view key,
                                            const wchar_t* default_name) const {
  const std::wstring dir = general_.GetString(key);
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

int Config::ReadHoverTabDelay() const {
  constexpr int kDefaultDelayMs = 400;
  constexpr int kMaxDelayMs = 5000;
  const int delay = tabs_.GetInt(L"hover_tab_delay", kDefaultDelayMs);
  return delay < 0 || delay > kMaxDelayMs ? kDefaultDelayMs : delay;
}

NewTabMode Config::ReadNewTabMode(std::wstring_view key) const {
  switch (tabs_.GetInt(key, 0)) {
    case 0:
      return NewTabMode::kOff;
    case 1:
      return NewTabMode::kForeground;
    default:
      return NewTabMode::kBackground;
  }
}

std::vector<std::wstring> Config::ReadNewTabNames() const {
  return StringSplit(tabs_.GetString(L"new_tab_disable_name"), L',', L"\"");
}

int Config::ReadGestureDistance() const {
  constexpr int kDefaultDistance = 20;
  constexpr int kMinDistance = 5;
  constexpr int kMaxDistance = 200;
  const int distance = general_.GetInt(L"gesture_distance", kDefaultDistance);
  return distance < kMinDistance || distance > kMaxDistance ? kDefaultDistance
                                                             : distance;
}

std::vector<IniEntry> Config::ReadKeyMappings() {
  std::vector<IniEntry> mappings = IniSection(L"keymapping").entries();
  std::erase_if(mappings,
                [](const IniEntry& mapping) { return mapping.value.empty(); });
  return mappings;
}

std::vector<IniEntry> Config::ReadMouseGestureMappings() const {
  std::vector<IniEntry> mappings = mousegesture_.entries();
  std::erase_if(mappings,
                [](const IniEntry& mapping) { return mapping.value.empty(); });
  return mappings;
}

std::vector<IniEntry> Config::ReadSuperDragMappings() const {
  std::vector<IniEntry> mappings = superdrag_.entries();
  std::erase_if(mappings,
                [](const IniEntry& mapping) { return mapping.value.empty(); });
  return mappings;
}

const Config& GetConfig() {
  static const Config& config = *new Config;
  return config;
}
