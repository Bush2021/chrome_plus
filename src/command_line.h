#ifndef CHROME_PLUS_SRC_COMMAND_LINE_H_
#define CHROME_PLUS_SRC_COMMAND_LINE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Returns the arguments in `command_line` after the program, as
// `CommandLineToArgvW` splits them. That one takes shell32.dll, whose load is
// most of what the launcher costs.
std::vector<std::wstring> ParseArguments(std::wstring_view command_line);

// Quotes `arg` when it needs that for `CommandLineToArgvW`, which Chrome reads
// its command line with, to return it unchanged.
std::wstring QuoteArgument(const std::wstring& arg);

// Returns the arguments the launcher relaunches chrome.exe with: those of its
// own `command_line`, the switches in `configured_args`, `--portable`, and
// `user_data_dir` and `disk_cache_dir` unless `command_line` sets them.
std::wstring GetBrowserArgs(const wchar_t* command_line,
                            std::wstring_view configured_args,
                            const std::optional<std::wstring>& user_data_dir,
                            const std::optional<std::wstring>& disk_cache_dir);

// Returns the value of the first switch called `name` in `command_line`,
// empty for a switch without one and `std::nullopt` when `command_line`
// doesn't have it. A URL or path can contain any text, so only the arguments
// Chrome reads as switches count.
std::optional<std::wstring> GetSwitchValue(const wchar_t* command_line,
                                           std::wstring_view name);

// Returns whether the launcher started with `command_line` stays until the
// browser it starts exits.
bool LauncherWaitsForBrowser(const wchar_t* command_line);

#endif  // CHROME_PLUS_SRC_COMMAND_LINE_H_
