#ifndef CHROME_PLUS_SRC_CONFIG_H_
#define CHROME_PLUS_SRC_CONFIG_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ini.h"

// Where a page that would replace the one in the current tab opens instead.
enum class NewTabMode {
  kOff,
  kForeground,
  kBackground,
};

// What chrome++.ini sets, by the names it uses there.
class Config {
 private:
  // The settings below are read from these, so they come first.
  const IniSection general_{L"general"};
  const IniSection tabs_{L"tabs"};
  const IniSection mousegesture_{L"mousegesture"};
  const IniSection superdrag_{L"superdrag"};

 public:
  std::wstring command_line = ReadCommandLine();
  std::wstring launch_on_startup = general_.GetString(L"launch_on_startup");
  std::wstring launch_on_exit = general_.GetString(L"launch_on_exit");
  // Empty for `none`, which leaves the choice to Chrome.
  std::optional<std::wstring> data_dir = ReadDir(L"data_dir", L"data");
  std::optional<std::wstring> cache_dir = ReadDir(L"cache_dir", L"cache");
  std::wstring boss_key = general_.GetString(L"boss_key");
  std::wstring translate_key = general_.GetString(L"translate_key");
  bool win32k = general_.GetBool(L"win32k", false);
  bool ignore_policies = general_.GetBool(L"ignore_policies", false);
  bool suppress_false_upgrade_notification =
      general_.GetBool(L"suppress_false_upgrade_notification", false);
  bool managed_updates = general_.GetBool(L"managed_updates", false);
  bool debug_log = general_.GetBool(L"debug_log", false);
  bool mouse_gesture = general_.GetBool(L"mouse_gesture", true);
  bool super_drag = general_.GetBool(L"super_drag", true);
  int gesture_distance = ReadGestureDistance();

  bool keep_last_tab = tabs_.GetBool(L"keep_last_tab", true);
  bool double_click_close = tabs_.GetBool(L"double_click_close", true);
  bool right_click_close = tabs_.GetBool(L"right_click_close", false);
  bool wheel_tab = tabs_.GetBool(L"wheel_tab", true);
  bool hover_tab = tabs_.GetBool(L"hover_tab", false);
  int hover_tab_delay = ReadHoverTabDelay();
  NewTabMode open_url_new_tab = ReadNewTabMode(L"open_url_new_tab");
  NewTabMode open_bookmark_new_tab = ReadNewTabMode(L"open_bookmark_new_tab");
  bool new_tab_disable = tabs_.GetBool(L"new_tab_disable", true);
  std::vector<std::wstring> new_tab_disable_name = ReadNewTabNames();

  std::vector<IniEntry> keymapping = ReadKeyMappings();
  std::vector<IniEntry> mousegesture = ReadMouseGestureMappings();
  std::vector<IniEntry> superdrag = ReadSuperDragMappings();

 private:
  std::wstring ReadCommandLine() const;
  std::optional<std::wstring> ReadDir(std::wstring_view key,
                                      const wchar_t* default_name) const;
  int ReadHoverTabDelay() const;
  int ReadGestureDistance() const;
  NewTabMode ReadNewTabMode(std::wstring_view key) const;
  std::vector<std::wstring> ReadNewTabNames() const;
  static std::vector<IniEntry> ReadKeyMappings();
  std::vector<IniEntry> ReadMouseGestureMappings() const;
  std::vector<IniEntry> ReadSuperDragMappings() const;
};

// Reads chrome++.ini on the first call. Chrome's crash handler and other
// processes that Chrome++ leaves alone never get to one.
const Config& GetConfig();

#endif  // CHROME_PLUS_SRC_CONFIG_H_
