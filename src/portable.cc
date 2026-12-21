#include "portable.h"

#include <windows.h>

#include <shellapi.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "config.h"
#include "utils.h"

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

std::vector<std::wstring> ParseConfiguredArgs(std::wstring_view args) {
  std::vector<std::wstring> result;
  while (true) {
    auto arg_start = args.find(L"--");
    if (arg_start == std::wstring_view::npos) {
      break;
    }
    args.remove_prefix(arg_start);
    auto arg_end = args.find(L" --", 1);
    if (arg_end == std::wstring_view::npos) {
      result.emplace_back(args);
      break;
    } else {
      result.emplace_back(args.substr(0, arg_end));
      args.remove_prefix(arg_end + 1);
    }
  }
  return result;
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

// Parse command line string into argument vector, skipping the executable name.
std::vector<std::wstring> ParseCommandLineArgs(const std::wstring& command_line,
                                               size_t reserve_extra = 15) {
  std::vector<std::wstring> args;
  if (command_line.empty()) {
    args.reserve(reserve_extra);
    return args;
  }

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(command_line.c_str(), &argc);
  if (!argv) {
    args.reserve(reserve_extra);
    return args;
  }

  const size_t original_arg_count =
      argc > 0 ? static_cast<size_t>(argc - 1) : 0;
  args.reserve(original_arg_count + reserve_extra);
  for (int i = 1; i < argc; ++i) {
    args.emplace_back(argv[i]);
  }
  LocalFree(argv);

  return args;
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
    combined_features.append(L",");
  }
  // `WinSboxNoFakeGdiInit` is force-disabled so the injected `version.dll` can
  // load inside sandboxed Chrome sub-processes: with the feature enabled, a
  // win32k-lockdown process fails to load gdi32/user32 rather than getting a
  // fake init, which breaks the injected DLL's dependencies (Chromium
  // `sandbox/policy/features.cc`).
  combined_features.append(L"WinSboxNoFakeGdiInit");
  result.final_args.emplace_back(disable_features_prefix + combined_features);

  return result;
}

// Inject additional arguments based on config settings.
void InjectConfigPaths(std::vector<std::wstring>& args,
                       bool has_user_data_dir,
                       bool has_disk_cache_dir) {
  if (!has_user_data_dir) {
    if (const auto& userdata = config.GetUserDataDir(); userdata.has_value()) {
      args.emplace_back(L"--user-data-dir=" + *userdata);
    }
  }
  if (!has_disk_cache_dir) {
    if (const auto& diskcache = config.GetDiskCacheDir();
        diskcache.has_value()) {
      args.emplace_back(L"--disk-cache-dir=" + *diskcache);
    }
  }
}

// Reassemble final command line from arguments and suffix.
std::wstring ReassembleCommandLine(const std::vector<std::wstring>& args,
                                   const std::wstring& suffix) {
  std::wstring result = JoinArgsString(args, L" ");
  if (!suffix.empty()) {
    if (!result.empty()) {
      result.push_back(L' ');
    }
    result.append(suffix);
  }
  return result;
}

std::wstring GetCommand(LPWSTR param) {
  if (!param) {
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
  auto [command_line, suffix] = SplitSingleArgumentSwitch(param);
  auto args = ParseCommandLineArgs(command_line);
  auto [main_args, trailing_args] = SeparateSentinelArgs(std::move(args));

  auto parsed_config_args = ParseConfiguredArgs(config.GetCommandLine());
  main_args.insert(main_args.end(), parsed_config_args.begin(),
                   parsed_config_args.end());

  main_args.emplace_back(L"--portable");

  auto processed = ProcessAndMergeArgs(main_args);
  InjectConfigPaths(processed.final_args, processed.has_user_data_dir,
                    processed.has_disk_cache_dir);
  processed.final_args.insert(processed.final_args.end(), trailing_args.begin(),
                              trailing_args.end());
  return ReassembleCommandLine(processed.final_args, suffix);
}

// Puts `process` in a job that ends it when this process ends, however this
// process ends: the job closes with its last handle, which only this process
// holds because the handle isn't inheritable. Whatever `process` starts stays
// out of the job, by default or when it asks to break away (Chrome's
// `force_breakaway_from_job_` in base/process/launch.h, which needs
// `JOB_OBJECT_LIMIT_BREAKAWAY_OK`). So startup commands, other programs Chrome
// opens and a browser it relaunches outlive this process.
// https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_basic_limit_information
bool EndWithThisProcess(HANDLE process) {
  const HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{
      .BasicLimitInformation = {.LimitFlags =
                                    JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
                                    JOB_OBJECT_LIMIT_BREAKAWAY_OK |
                                    JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK}};
  return job &&
         ::SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                   &limits, sizeof(limits)) &&
         ::AssignProcessToJobObject(job, process);
}

}  // namespace

void Portable(LPWSTR param) {
  const std::wstring path = GetExePath();

  std::wstring args = GetCommand(param);
  std::wstring command_line = QuoteSpaceIfNeeded(path);
  if (!args.empty()) {
    command_line.push_back(L' ');
    command_line.append(args);
  }
  std::vector<wchar_t> command_line_buffer(command_line.begin(),
                                           command_line.end());
  command_line_buffer.emplace_back(L'\0');
  DebugLog(L"Launcher command line: {}", param);
  DebugLog(L"Relaunching as {}", command_line);

  // Windows has no exec, so the browser has to stand in for this process
  // toward whoever started chrome.exe. Automation tools talk to Chrome over
  // handles it inherits: the standard handles, the C runtime descriptors 3 and
  // 4 in `lpReserved2` that `--remote-debugging-pipe` reads (Puppeteer,
  // Playwright; content/browser/devtools/devtools_pipe_handler.cc), and raw
  // handle values in `--remote-debugging-io-pipes` (ChromeDriver;
  // chrome/test/chromedriver/net/pipe_builder.cc). An inherited handle keeps
  // its value, so passing every inheritable handle on keeps all three valid.
  // https://github.com/Bush2021/chrome_plus/issues/307
  STARTUPINFOW creator{};
  ::GetStartupInfoW(&creator);
  STARTUPINFOW startup_info{.cb = sizeof(startup_info),
                            .dwFlags = STARTF_USESHOWWINDOW |
                                       (creator.dwFlags & STARTF_USESTDHANDLES),
                            .wShowWindow = SW_SHOWNORMAL,
                            .cbReserved2 = creator.cbReserved2,
                            .lpReserved2 = creator.lpReserved2,
                            .hStdInput = creator.hStdInput,
                            .hStdOutput = creator.hStdOutput,
                            .hStdError = creator.hStdError};
  PROCESS_INFORMATION process_info{};
  const std::wstring& current_directory = GetAppDir();
  // Keep this pre-entry relaunch on `CreateProcessW` instead of
  // `ShellExecuteExW`. This code runs before Chromium's entry point, and the
  // crash in #252 was captured while `ShellExecuteExW` had loaded
  // shell32/Windows.Storage into that partially initialized injected chrome.exe
  // process. Chromium's normal Windows launch path also uses `CreateProcessW`
  // directly, after setting the browser process CWD to the executable
  // directory. See:
  // https://chromium.googlesource.com/chromium/src/+/HEAD/base/process/launch_win.cc#388
  // https://chromium.googlesource.com/chromium/src/+/HEAD/chrome/app/chrome_exe_main_win.cc#61
  // https://github.com/Bush2021/chrome_plus/issues/252
  if (!::CreateProcessW(path.c_str(), command_line_buffer.data(), nullptr,
                        nullptr, TRUE, 0, nullptr, current_directory.c_str(),
                        &startup_info, &process_info)) {
    DebugLog(L"Can't relaunch: error {}", GetLastError());
    return;
  }
  ::CloseHandle(process_info.hThread);
  // The tools also watch the process they started: its exit stands for the
  // browser's, and ending it ends the browser. But while this process lives on
  // as the browser's parent, IDM's download panel doesn't show. So it stays
  // only for a browser started for a program: with a DevTools switch, as these
  // tools do, or headless, as for `--screenshot` and `--print-to-pdf`, whose
  // callers wait for the file.
  // https://github.com/Bush2021/chrome_plus/issues/130
  if (!GetSwitchValue(param, L"--remote-debugging-pipe") &&
      !GetSwitchValue(param, L"--remote-debugging-port") &&
      !GetSwitchValue(param, L"--headless")) {
    ExitProcess(0);
  }
  // Tie the browser to this process, wait for it and exit with its code. Wait
  // in the executable's directory so this process doesn't hold on to the
  // creator's working directory, which the browser lets go of too
  // (`SetCwdForBrowserProcess` in chrome/app/chrome_exe_main_win.cc).
  if (!EndWithThisProcess(process_info.hProcess)) {
    DebugLog(L"Can't tie the browser to the launcher: error {}",
             GetLastError());
  }
  ::SetCurrentDirectoryW(current_directory.c_str());
  ::WaitForSingleObject(process_info.hProcess, INFINITE);
  DWORD exit_code = 0;
  ::GetExitCodeProcess(process_info.hProcess, &exit_code);
  ExitProcess(exit_code);
}

std::optional<std::wstring> GetSwitchValue(LPWSTR param,
                                           std::wstring_view name) {
  auto [command_line, suffix] = SplitSingleArgumentSwitch(param);
  auto [main_args, trailing_args] =
      SeparateSentinelArgs(ParseCommandLineArgs(command_line));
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
