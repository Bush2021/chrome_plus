#include <windows.h>

#include <psapi.h>

#include <atomic>
#include <optional>
#include <string>
#include <vector>

#include "aboutpage.h"
#include "appid.h"
#include "command_line.h"
#include "config.h"
#include "debuglog.h"
#include "diagnostics.h"
#include "green.h"
#include "hooks.h"
#include "hotkey.h"
#include "inputhook.h"
#include "keymapping.h"
#include "mousegesture.h"
#include "policies.h"
#include "portable.h"
#include "superdrag.h"
#include "tabbookmark.h"
#include "update.h"
#include "upgradenotification.h"
#include "userdatadir.h"
#include "utils.h"
#include "version.h"

using Startup = int (*)();
constexpr DWORD kExitCommandsWaitMs = 3000;
static std::atomic<bool> should_run_exit_cmd = false;
Startup ExeMain = nullptr;
auto RawExitProcess = ExitProcess;

void LaunchCommands(const std::wstring& get_commands, DWORD wait_ms = 0) {
  auto commands = StringSplit(
      get_commands,
      L';');  // Quotes should not be used as they can cause errors with paths
              // that contain spaces. Since semicolons rarely appear in names
              // and commands, they are used as delimiters.
  if (commands.empty()) {
    return;
  }
  const std::wstring comspec = ExpandEnvironmentPath(L"%ComSpec%");
  std::vector<HANDLE> processes;
  for (const auto& command : commands) {
    if (command.empty()) {
      continue;
    }
    std::wstring expanded_path = ExpandEnvironmentPath(command);
    ReplaceStringInPlace(expanded_path, L"%app%", GetAppDir());

    // `cmd` waits for the program it runs, so waiting for `cmd` while Chrome
    // runs blocks Chrome and hid IDM's floating bar. See:
    // https://github.com/Bush2021/chrome_plus/issues/130#issuecomment-2925782726
    // `CREATE_NO_WINDOW` hides the console that `cmd` and console programs
    // share, and GUI programs keep their windows. A command that needs a
    // console opens one with `start "" <command>`. See:
    // https://learn.microsoft.com/en-us/windows/win32/procthread/process-creation-flags
    // `/s` stays out: it strips the quotes around a lone path with spaces,
    // which GetPrivateProfileString has already taken from the INI value. See:
    // https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/cmd
    std::wstring command_line = LR"(cmd /d /c ")" + expanded_path + LR"(")";
    STARTUPINFOW startup_info{.cb = sizeof(STARTUPINFOW)};
    PROCESS_INFORMATION process_info{};
    if (::CreateProcessW(comspec.c_str(), command_line.data(), nullptr, nullptr,
                         FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                         &startup_info, &process_info)) {
      ::CloseHandle(process_info.hThread);
      processes.emplace_back(process_info.hProcess);
      DebugLog("Process {}: {}", process_info.dwProcessId, command_line);
    } else {
      DebugLog("Can't run {}: error {}", command_line, ::GetLastError());
    }
  }
  if (!processes.empty()) {
    ::WaitForMultipleObjects(static_cast<DWORD>(processes.size()),
                             processes.data(), TRUE, wait_ms);
  }
  for (const HANDLE process : processes) {
    // A command `cmd` can't find exits with 9009, and one still running past
    // the wait with `STILL_ACTIVE` (259).
    DWORD exit_code = 0;
    if (wait_ms > 0 && ::GetExitCodeProcess(process, &exit_code)) {
      DebugLog("Process {} exit code: {}", ::GetProcessId(process), exit_code);
    }
    ::CloseHandle(process);
  }
}

void ChromePlus() {
  // Shortcut.
  SetAppId();

  // Portable hijack patch.
  MakeGreen();

  // Ignore enterprise policies.
  IgnorePolicies();

  // Initialize key mapping and translate key. Their handlers come before those
  // of the tabs, so that a mapped key does what it is mapped to.
  KeyMapping();

  // Right-button mouse gestures over web content. Handlers run in the order
  // they were registered, so these go before TabBookmark to own the press.
  MouseGesture();

  // Super drag on native OLE drags of links and selected text (left button).
  SuperDrag();

  // Enhancement of the address bar, tab, and bookmark.
  TabBookmark();

  // Install input hooks (must be called after all handlers are registered).
  InstallInputHooks();

  PatchAboutPage();

  UpgradeNotification();

  // Process the hotkey.
  GetHotkey();
}

// Every `--portable` process gets here, including one that only hands its
// command line to the browser on the same user data directory. The startup and
// exit commands belong to the browser, and a process that hands off exits
// without owning the directory, so this waits on a thread for that ownership.
// `ShutdownPostThreadsStop` in chrome/browser/lifetime/browser_shutdown.cc
// relaunches the browser while the old one is still exiting, so ownership also
// isn't enough: the old browser may not have finished its exit commands. The
// mutex orders the two. Its name comes from the directory's ID because Chrome
// locks a file inside the directory, which makes every spelling of its path one
// browser.
void RunStartupCommands() {
  if (GetConfig().launch_on_startup.empty() &&
      GetConfig().launch_on_exit.empty()) {
    return;
  }
  StartThread([](void*) -> DWORD {
    const std::wstring directory_id = WaitForOwnedUserDataDirId();
    const std::wstring mutex_name = L"Local\\chrome++-launch-" + directory_id;
    const HANDLE mutex = ::CreateMutexW(nullptr, FALSE, mutex_name.c_str());
    if (!mutex || ::WaitForSingleObject(mutex, INFINITE) == WAIT_FAILED) {
      return 0;
    }
    should_run_exit_cmd = true;
    LaunchCommands(GetConfig().launch_on_startup);
    // A mutex goes with the thread that owns it, so this thread has to outlive
    // the browser. Its end abandons the mutex, and the next browser's wait
    // returns WAIT_ABANDONED, which here means only that the holder is gone.
    // https://learn.microsoft.com/en-us/windows/win32/sync/mutex-objects
    ::Sleep(INFINITE);
    return 0;
  });
}

void LogBrowserDetailsOnceOwned() {
  if (!IsDebugLogEnabled()) {
    return;
  }
  StartThread([](void*) -> DWORD {
    WaitForOwnedUserDataDirId();
    LogBrowserDetails();
    return 0;
  });
}

// ExitProcess ends every other thread before DLL_PROCESS_DETACH, and with them
// the owner of the mutex. A relaunched browser would then run its startup
// commands ahead of the exit commands, which may be a `taskkill` of what those
// startup commands started. So run the exit commands here, and let the mutex
// go only when they finish.
// https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess
DECLSPEC_NORETURN void WINAPI MyExitProcess(UINT exit_code) {
  if (should_run_exit_cmd.exchange(false)) {
    LaunchCommands(GetConfig().launch_on_exit, kExitCommandsWaitMs);
  }
  RawExitProcess(exit_code);
}

void ChromePlusCommand(LPWSTR param) {
  LogProcessStart();
  if (GetConfig().managed_updates &&
      GetSwitchValue(param, kFinishUpdateSwitch).has_value()) {
    ExitProcess(FinishUpdate());
  }
  if (!GetSwitchValue(param, L"--portable").has_value()) {
    Portable(param);
  } else {
    ChromePlus();
    InstallHooks(L"Exit", {{RawExitProcess, MyExitProcess}});
    RunStartupCommands();
    LogBrowserDetailsOnceOwned();
  }
}

int Loader() {
  // Only main interface.
  LPWSTR param = GetCommandLineW();
  // A switch without a value also means the browser (`GetProcessType` in
  // chrome/install_static/install_util.cc).
  if (GetSwitchValue(param, L"--type").value_or(L"").empty()) {
    ChromePlusCommand(param);
  }

  // Return to the main function.
  return ExeMain();
}

void InstallLoader() {
  // Get the address of the original entry point of the main module.
  MODULEINFO mi;
  GetModuleInformation(GetCurrentProcess(), GetModuleHandle(nullptr), &mi,
                       sizeof(MODULEINFO));
  ExeMain = reinterpret_cast<Startup>(mi.EntryPoint);

  InstallHooks(L"Startup", {{ExeMain, Loader}});
}

__declspec(dllexport) void portable() {}

BOOL WINAPI DllMain(HINSTANCE hModule, DWORD dwReason, LPVOID pv) {
  if (dwReason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(hModule);

    InstallLoader();
  }
  return TRUE;
}
