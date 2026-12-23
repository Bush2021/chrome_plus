#include "config.h"

#include <windows.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "utils.h"

namespace {

std::vector<std::pair<std::wstring, std::wstring>> GetIniSection(
    const wchar_t* section) {
  // The most that Windows returns.
  std::vector<wchar_t> buffer(32767);
  ::GetPrivateProfileSectionW(section, buffer.data(),
                              static_cast<DWORD>(buffer.size()),
                              GetIniPath().c_str());
  std::vector<std::pair<std::wstring, std::wstring>> entries;
  for (const wchar_t* line = buffer.data(); *line; line += wcslen(line) + 1) {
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

}  // namespace

Config& Config::Instance() {
  static Config instance;
  return instance;
}

Config::Config() {
  LoadConfig();
}

void Config::LoadConfig() {
  // general
  command_line_ = LoadCommandLine();
  launch_on_startup_ = GetIniString(L"general", L"launch_on_startup", L"");
  launch_on_exit_ = GetIniString(L"general", L"launch_on_exit", L"");
  user_data_dir_ = LoadDirPath(L"data");
  disk_cache_dir_ = LoadDirPath(L"cache");
  boss_key_ = GetIniString(L"general", L"boss_key", L"");
  translate_key_ = GetIniString(L"general", L"translate_key", L"");
  win32k_ = GetIniInt(L"general", L"win32k", 0) != 0;
  ignore_policies_ = GetIniInt(L"general", L"ignore_policies", 0) != 0;
  suppress_false_upgrade_notification_ =
      GetIniInt(L"general", L"suppress_false_upgrade_notification", 0) != 0;
  managed_updates_ = GetIniInt(L"general", L"managed_updates", 0) != 0;
  debug_log_ = GetIniInt(L"general", L"debug_log", 0) != 0;

  // tabs
  keep_last_tab_ = GetIniInt(L"tabs", L"keep_last_tab", 1) != 0;
  double_click_close_ = GetIniInt(L"tabs", L"double_click_close", 1) != 0;
  right_click_close_ = GetIniInt(L"tabs", L"right_click_close", 0) != 0;
  wheel_tab_ = GetIniInt(L"tabs", L"wheel_tab", 1) != 0;
  wheel_tab_when_press_rbutton_ =
      GetIniInt(L"tabs", L"wheel_tab_when_press_rbutton", 1) != 0;
  hover_tab_ = GetIniInt(L"tabs", L"hover_tab", 0) != 0;
  hover_tab_delay_ = LoadHoverTabDelay();
  open_url_new_tab_ = GetIniInt(L"tabs", L"open_url_new_tab", 0);
  bookmark_new_tab_ = GetIniInt(L"tabs", L"open_bookmark_new_tab", 0);
  new_tab_disable_ = GetIniInt(L"tabs", L"new_tab_disable", 1) != 0;
  disable_tab_names_ = StringSplit(
      GetIniString(L"tabs", L"new_tab_disable_name", L""), L',', L"\"");

  // keymapping
  LoadKeyMappings();
}

void Config::LoadKeyMappings() {
  key_mappings_ = GetIniSection(L"keymapping");
  std::erase_if(key_mappings_,
                [](const auto& mapping) { return mapping.second.empty(); });
}

// `GetPrivateProfileString` drops a quotation mark from each end of the value,
// also when they belong to two switches, so take the value as it is written.
std::wstring Config::LoadCommandLine() {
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

std::optional<std::wstring> Config::LoadDirPath(const std::wstring& dir_type) {
  std::wstring path = GetAbsolutePath(GetAppDir() + L"\\..\\" + dir_type);
  std::wstring dir_key = dir_type + L"_dir";
  std::wstring dir_buffer =
      GetIniString(L"general", dir_key.c_str(), path.c_str());

  if (dir_buffer == L"none") {
    return std::nullopt;
  }

  if (dir_buffer.empty()) {
    dir_buffer = path;
  }

  std::wstring expanded_path = ExpandEnvironmentPath(dir_buffer);
  ReplaceStringInPlace(expanded_path, L"%app%", GetAppDir());
  return GetAbsolutePath(expanded_path);
}

int Config::LoadHoverTabDelay() {
  constexpr int kDefaultDelayMs = 400;
  constexpr int kMaxDelayMs = 5000;
  const int delay = GetIniInt(L"tabs", L"hover_tab_delay", kDefaultDelayMs);
  if (delay < 0 || delay > kMaxDelayMs) {
    return kDefaultDelayMs;
  }
  return delay;
}

const Config& config = Config::Instance();
