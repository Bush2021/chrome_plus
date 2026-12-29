#include "command_line.h"

#include <windows.h>

#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

bool IsWhitespace(wchar_t ch) {
  switch (ch) {
    case L' ':
    case L'\t':
    case L'\n':
    case L'\r':
      return true;
    default:
      return false;
  }
}

// This function ensures the found switch is a whole "word" by checking for
// whitespace or string boundaries before and after it. This prevents incorrect
// partial matches (e.g., finding "--foo" within "--foobar").
std::wstring_view::size_type FindStandaloneSwitch(
    std::wstring_view command_line,
    std::wstring_view flag) {
  auto pos = command_line.find(flag);
  while (pos != std::wstring_view::npos) {
    const bool at_start = pos == 0 || IsWhitespace(command_line[pos - 1]);
    const auto after = pos + flag.size();
    const bool at_end =
        after >= command_line.size() || IsWhitespace(command_line[after]);
    if (at_start && at_end) {
      return pos;
    }
    pos = command_line.find(flag, pos + flag.size());
  }
  return std::wstring_view::npos;
}

void TrimTrailingWhitespace(std::wstring& text) {
  while (!text.empty() && IsWhitespace(text.back())) {
    text.pop_back();
  }
}

// Split command line to extract `--single-argument` suffix if present.
std::pair<std::wstring, std::wstring> SplitSingleArgumentSwitch(
    const std::wstring& command_line) {
  constexpr std::wstring_view kSingleArgument = L"--single-argument";
  const auto single_argument_pos =
      FindStandaloneSwitch(command_line, kSingleArgument);

  if (single_argument_pos == std::wstring_view::npos) {
    return {command_line, L""};
  }

  std::wstring prefix = command_line.substr(0, single_argument_pos);
  std::wstring suffix = command_line.substr(single_argument_pos);
  TrimTrailingWhitespace(prefix);

  return {std::move(prefix), std::move(suffix)};
}

std::wstring JoinWithSpaces(const std::vector<std::wstring>& parts) {
  return parts | std::views::join_with(L' ') | std::ranges::to<std::wstring>();
}

// Splits `args` at each switch, so that a value can hold spaces with or without
// quotation marks around it or the whole switch. The marks aren't part of the
// argument, as on a command line.
std::vector<std::wstring> ParseConfiguredArgs(std::wstring_view args) {
  std::vector<std::wstring> result;
  const auto is_switch = [args](size_t pos) {
    return args.substr(pos).starts_with(L"--") ||
           args.substr(pos).starts_with(L"\"--");
  };
  auto start = args.find(L"--");
  if (start != std::wstring_view::npos && start > 0 &&
      args[start - 1] == L'"') {
    --start;
  }
  while (start != std::wstring_view::npos) {
    bool quoted = false;
    size_t backslashes = 0;
    auto end = start;
    while (end < args.size() &&
           (quoted || args[end] != L' ' || !is_switch(end + 1))) {
      // An odd number of backslashes makes the mark part of the text.
      if (args[end] == L'"' && backslashes % 2 == 0) {
        quoted = !quoted;
      }
      backslashes = args[end] == L'\\' ? backslashes + 1 : 0;
      ++end;
    }
    std::wstring arg(args.substr(start, end - start));
    TrimTrailingWhitespace(arg);
    if (arg.contains(L'"')) {
      arg = JoinWithSpaces(ParseArguments(L"chrome.exe " + arg));
    }
    result.push_back(std::move(arg));
    start = end == args.size() ? std::wstring_view::npos : end + 1;
  }
  return result;
}

// Separate arguments before and after the `--` sentinel.
std::pair<std::vector<std::wstring>, std::vector<std::wstring>>
SeparateSentinelArgs(std::vector<std::wstring> args) {
  size_t sentinel_index = args.size();
  for (size_t i = 0; i < args.size(); ++i) {
    if (args[i] == L"--") {
      sentinel_index = i;
      break;
    }
  }

  if (sentinel_index == args.size()) {
    return {std::move(args), {}};
  }

  std::vector<std::wstring> trailing_args(args.begin() + sentinel_index,
                                          args.end());
  args.erase(args.begin() + sentinel_index, args.end());

  return {std::move(args), std::move(trailing_args)};
}

// Merge and process arguments, combining `--disable-features` flags.
struct ProcessedArgs {
  std::vector<std::wstring> final_args;
  bool has_user_data_dir = false;
  bool has_disk_cache_dir = false;
};

ProcessedArgs ProcessAndMergeArgs(const std::vector<std::wstring>& args) {
  ProcessedArgs result;
  result.final_args.reserve(args.size() + 4);

  std::wstring combined_features;
  const std::wstring disable_features_prefix = L"--disable-features=";

  for (const auto& arg : args) {
    if (arg.starts_with(disable_features_prefix)) {
      if (!combined_features.empty()) {
        combined_features.append(L",");
      }
      combined_features.append(arg.substr(disable_features_prefix.length()));
    } else {
      if (arg.starts_with(L"--user-data-dir=")) {
        result.has_user_data_dir = true;
      }
      if (arg.starts_with(L"--disk-cache-dir=")) {
        result.has_disk_cache_dir = true;
      }
      result.final_args.push_back(arg);
    }
  }

  // Rebuild the argument list with the final, single `--disable-features`
  // flag, since Chrome expects only one such flag.
  if (!combined_features.empty()) {
    result.final_args.emplace_back(disable_features_prefix + combined_features);
  }

  return result;
}

// Inject additional arguments based on config settings.
void InjectConfigPaths(std::vector<std::wstring>& args,
                       bool has_user_data_dir,
                       bool has_disk_cache_dir,
                       const std::optional<std::wstring>& user_data_dir,
                       const std::optional<std::wstring>& disk_cache_dir) {
  if (!has_user_data_dir && user_data_dir) {
    args.emplace_back(L"--user-data-dir=" + *user_data_dir);
  }
  if (!has_disk_cache_dir && disk_cache_dir) {
    args.emplace_back(L"--disk-cache-dir=" + *disk_cache_dir);
  }
}

// Reassemble final command line from arguments and suffix.
std::wstring ReassembleCommandLine(const std::vector<std::wstring>& args,
                                   const std::wstring& suffix) {
  std::vector<std::wstring> quoted;
  quoted.reserve(args.size() + 1);
  for (const std::wstring& arg : args) {
    quoted.push_back(QuoteArgument(arg));
  }
  if (!suffix.empty()) {
    quoted.push_back(suffix);
  }
  return JoinWithSpaces(quoted);
}

}  // namespace

std::vector<std::wstring> ParseArguments(std::wstring_view command_line) {
  std::vector<std::wstring> args;
  const auto is_space = [command_line](size_t pos) {
    return command_line[pos] == L' ' || command_line[pos] == L'\t';
  };
  const size_t size = command_line.size();
  size_t i = 0;
  // The program ends at the next quotation mark or space, whatever is before
  // it.
  if (size > 0 && command_line[0] == L'"') {
    i = command_line.find(L'"', 1);
    i = i == std::wstring_view::npos ? size : i + 1;
  } else {
    while (i < size && !is_space(i)) {
      ++i;
    }
  }

  while (true) {
    while (i < size && is_space(i)) {
      ++i;
    }
    if (i == size) {
      return args;
    }
    std::wstring arg;
    size_t backslashes = 0;
    // Of the marks around the text and in a row. The third of a row is text.
    int marks = 0;
    while (i < size && (marks > 0 || !is_space(i))) {
      const wchar_t c = command_line[i++];
      if (c != L'"') {
        backslashes = c == L'\\' ? backslashes + 1 : 0;
        arg += c;
        continue;
      }
      arg.resize(arg.size() - (backslashes + 1) / 2);
      if (backslashes % 2 != 0) {
        arg += c;
      } else {
        ++marks;
      }
      backslashes = 0;
      while (i < size && command_line[i] == L'"') {
        ++i;
        if (++marks == 3) {
          arg += c;
          marks = 0;
        }
      }
      if (marks == 2) {
        marks = 0;
      }
    }
    args.push_back(std::move(arg));
  }
}

// https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-commandlinetoargvw
std::wstring QuoteArgument(const std::wstring& arg) {
  if (arg.find_first_of(L" \t\"") == std::wstring::npos) {
    return arg;
  }

  std::wstring quoted(L"\"");
  size_t backslashes = 0;
  for (const wchar_t c : arg) {
    if (c == L'"') {
      quoted.append(backslashes + 1, L'\\');
    }
    backslashes = c == L'\\' ? backslashes + 1 : 0;
    quoted += c;
  }
  quoted.append(backslashes, L'\\');
  quoted += L'"';
  return quoted;
}

std::wstring GetBrowserArgs(const wchar_t* command_line,
                            std::wstring_view configured_args,
                            const std::optional<std::wstring>& user_data_dir,
                            const std::optional<std::wstring>& disk_cache_dir) {
  if (!command_line) {
    return L"";
  }

  // The `--single-argument` switch is a special case used by the Windows Shell
  // for file associations. Standard parsers like `CommandLineToArgvW` can
  // incorrectly split the argument that follows it (typically a file path with
  // spaces). To handle this, and consistent with Chromium's implementation
  // (https://github.com/chromium/chromium/blob/51ef426ae939dfa43c870ca1808a1c74dc46ce37/base/command_line.cc#L73),
  // we split the command line here. The part before the switch will be parsed
  // and modified, while the switch and its entire argument will be appended
  // verbatim at the end. Fix
  // https://github.com/Bush2021/chrome_plus/issues/181.
  auto [prefix, suffix] = SplitSingleArgumentSwitch(command_line);
  auto args = ParseArguments(prefix);
  auto [main_args, trailing_args] = SeparateSentinelArgs(std::move(args));

  auto parsed_config_args = ParseConfiguredArgs(configured_args);
  main_args.insert(main_args.end(), parsed_config_args.begin(),
                   parsed_config_args.end());

  main_args.emplace_back(L"--portable");

  auto processed = ProcessAndMergeArgs(main_args);
  InjectConfigPaths(processed.final_args, processed.has_user_data_dir,
                    processed.has_disk_cache_dir, user_data_dir,
                    disk_cache_dir);
  processed.final_args.insert(processed.final_args.end(), trailing_args.begin(),
                              trailing_args.end());
  return ReassembleCommandLine(processed.final_args, suffix);
}

std::optional<std::wstring> GetSwitchValue(const wchar_t* command_line,
                                           std::wstring_view name) {
  auto [prefix, suffix] = SplitSingleArgumentSwitch(command_line);
  auto [main_args, trailing_args] =
      SeparateSentinelArgs(ParseArguments(prefix));
  for (const std::wstring_view arg : main_args) {
    if (arg == name) {
      return L"";
    }
    if (arg.starts_with(name) && arg[name.size()] == L'=') {
      return std::wstring(arg.substr(name.size() + 1));
    }
  }
  return std::nullopt;
}

// Tools that start Chrome watch the process they started: its exit stands for
// the browser's, and ending it ends the browser. But while the launcher lives
// on as the browser's parent, IDM's download panel doesn't show. So it stays
// only for a browser started for a program: with a DevTools switch, as
// Puppeteer, Playwright and ChromeDriver do, or headless, as for
// `--screenshot` and `--print-to-pdf`, whose callers wait for the file.
// https://github.com/Bush2021/chrome_plus/issues/130
// https://github.com/Bush2021/chrome_plus/issues/307
bool LauncherWaitsForBrowser(const wchar_t* command_line) {
  return GetSwitchValue(command_line, L"--remote-debugging-pipe") ||
         GetSwitchValue(command_line, L"--remote-debugging-port") ||
         GetSwitchValue(command_line, L"--headless");
}
