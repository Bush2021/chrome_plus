#include "portable.h"

#include <windows.h>

#include <string>
#include <vector>

#include "command_line.h"
#include "config.h"
#include "debuglog.h"
#include "utils.h"

namespace {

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

  std::wstring args = GetBrowserArgs(param, config.command_line,
                                     config.data_dir, config.cache_dir);
  std::wstring command_line = QuoteArgument(path);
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
  // A shortcut's "Run" setting, such as "Minimized", comes in `wShowWindow`.
  STARTUPINFOW creator{};
  ::GetStartupInfoW(&creator);
  STARTUPINFOW startup_info{.cb = sizeof(startup_info),
                            .dwFlags = creator.dwFlags & (STARTF_USESHOWWINDOW |
                                                          STARTF_USESTDHANDLES),
                            .wShowWindow = creator.wShowWindow,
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
  if (!LauncherWaitsForBrowser(param)) {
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
