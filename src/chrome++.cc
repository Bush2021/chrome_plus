#include <windows.h>

#include <psapi.h>

#include <atomic>
#include <optional>
#include <string>
#include <thread>

#include "detours.h"

#include "aboutpage.h"
#include "appid.h"
#include "command_line.h"
#include "config.h"
#include "diagnostics.h"
#include "green.h"
#include "hijack.h"
#include "hotkey.h"
#include "inputhook.h"
#include "keymapping.h"
#include "policies.h"
#include "portable.h"
#include "tabbookmark.h"
#include "update.h"
#include "upgradenotification.h"
#include "utils.h"
#include "version.h"

using Startup = int (*)();
constexpr DWORD kExitCommandsWaitMs = 3000;
static std::atomic<bool> should_run_exit_cmd = false;
Startup ExeMain = nullptr;
auto RawExitProcess = ExitProcess;

void ChromePlus() {
  // Shortcut.
  SetAppId();

  // Portable hijack patch.
  MakeGreen();

  // Ignore enterprise policies.
  IgnorePolicies();

  // Initialize key mapping and translate key
  KeyMapping();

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
  if (config.GetLaunchOnStartup().empty() && config.GetLaunchOnExit().empty()) {
    return;
  }
  std::thread([] {
    const std::wstring directory_id = WaitForOwnedUserDataDirId();
    const std::wstring mutex_name = L"Local\\chrome++-launch-" + directory_id;
    const HANDLE mutex = ::CreateMutexW(nullptr, FALSE, mutex_name.c_str());
    if (!mutex || ::WaitForSingleObject(mutex, INFINITE) == WAIT_FAILED) {
      return;
    }
    should_run_exit_cmd = true;
    LaunchCommands(config.GetLaunchOnStartup());
    // A mutex goes with the thread that owns it, so this thread has to outlive
    // the browser. Its end abandons the mutex, and the next browser's wait
    // returns WAIT_ABANDONED, which here means only that the holder is gone.
    // https://learn.microsoft.com/en-us/windows/win32/sync/mutex-objects
    ::Sleep(INFINITE);
  }).detach();
}

void LogBrowserDetailsOnceOwned() {
  if (!IsDebugLogEnabled()) {
    return;
  }
  std::thread([] {
    WaitForOwnedUserDataDirId();
    LogBrowserDetails();
  }).detach();
}

// ExitProcess ends every other thread before DLL_PROCESS_DETACH, and with them
// the owner of the mutex. A relaunched browser would then run its startup
// commands ahead of the exit commands, which may be a `taskkill` of what those
// startup commands started. So run the exit commands here, and let the mutex
// go only when they finish.
// https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess
DECLSPEC_NORETURN void WINAPI MyExitProcess(UINT exit_code) {
  if (should_run_exit_cmd.exchange(false)) {
    LaunchCommands(config.GetLaunchOnExit(), kExitCommandsWaitMs);
  }
  RawExitProcess(exit_code);
}

void InstallExitHook() {
  DetourTransactionBegin();
  DetourUpdateThread(GetCurrentThread());
  DetourAttach(&RawExitProcess, MyExitProcess);
  auto status = DetourTransactionCommit();
  if (status != NO_ERROR) {
    DebugLog(L"InstallExitHook failed: {}", status);
  }
}

void ChromePlusCommand(LPWSTR param) {
  LogProcessStart();
  if (config.IsManagedUpdates() &&
      GetSwitchValue(param, kFinishUpdateSwitch).has_value()) {
    ExitProcess(FinishUpdate());
  }
  if (!GetSwitchValue(param, L"--portable").has_value()) {
    Portable(param);
  } else {
    ChromePlus();
    InstallExitHook();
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

  DetourTransactionBegin();
  DetourUpdateThread(GetCurrentThread());
  DetourAttach(&ExeMain, Loader);
  auto status = DetourTransactionCommit();
  if (status != NO_ERROR) {
    DebugLog(L"InstallLoader failed: {}", status);
  }
}

__declspec(dllexport) void portable() {}

BOOL WINAPI DllMain(HINSTANCE hModule, DWORD dwReason, LPVOID pv) {
  if (dwReason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(hModule);
    hInstance = hModule;

    // Maintain the original function of system DLLs.
    LoadSysDll(hModule);

    InstallLoader();
  }
  return TRUE;
}
