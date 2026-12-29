#include <windows.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "chrome_test.h"
#include "devtools.h"
#include "gtest/gtest.h"
#include "test_chrome.h"

using namespace std::chrono_literals;

namespace {

constexpr auto kTimeoutMs = static_cast<DWORD>(kTimeout.count());
constexpr std::string_view kProduct = R"("product":"Chrome/)";

using LauncherTest = ChromeTest;

// Whether a program holds Ctrl+Alt+Shift+F11.
bool IsHotkeyTaken() {
  if (::RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F11)) {
    ::UnregisterHotKey(nullptr, 1);
    return false;
  }
  return true;
}

// Regression: #130
TEST_F(LauncherTest, LeavesAtOnceWhenAPersonStartsChrome) {
  const Launched launcher = chrome_->Launch(L"about:blank");
  ASSERT_EQ(::WaitForSingleObject(launcher.process.get(), kTimeoutMs),
            WAIT_OBJECT_0);
  EXPECT_EQ(ExitCode(launcher), 0u);
  const std::optional<ChromeProcess> browser = WaitForBrowser();
  ASSERT_TRUE(browser);
  EXPECT_EQ(browser->parent_pid, launcher.pid);
}

TEST_F(LauncherTest, ShortcutsCanStartChromeMinimized) {
  chrome_->Launch(L"about:blank", Client::kNone, SW_SHOWMINNOACTIVE);
  const std::optional<ChromeProcess> browser = WaitForBrowser();
  ASSERT_TRUE(browser);
  std::vector<HWND> windows;
  ASSERT_TRUE(WaitUntil([&] {
    windows = chrome_->Windows(browser->pid);
    return !windows.empty();
  }));
  EXPECT_TRUE(::IsIconic(windows.front()));
}

// Regression: 0d80d13 fix: run launch commands once, without a console window
TEST_F(LauncherTest, RunsLaunchCommandsOnce) {
  const std::filesystem::path started = chrome_->dir() / L"started.txt";
  const std::filesystem::path exited = chrome_->dir() / L"exited.txt";
  chrome_->WriteIni(
      std::format(L"launch_on_startup=echo started>>\"{}\";\r\n"
                  L"launch_on_exit=echo exited>>\"{}\";\r\n",
                  started.wstring(), exited.wstring()));
  const Launched first = chrome_->Launch(L"about:blank");
  ASSERT_TRUE(WaitUntil([&] { return LineCount(started) == 1; }));
  const std::optional<ChromeProcess> browser = WaitForBrowser();
  ASSERT_TRUE(browser);

  // A second start hands its command line to the running browser. Its
  // launcher leaves at once, and the `--portable` process it started leaves
  // once the browser has taken the command line.
  const Launched second = chrome_->Launch(L"about:blank");
  ASSERT_EQ(::WaitForSingleObject(second.process.get(), kTimeoutMs),
            WAIT_OBJECT_0);
  EXPECT_EQ(ExitCode(second), 0u);
  ASSERT_TRUE(WaitUntil([&] { return chrome_->Browsers().size() == 1; }));
  ASSERT_EQ(chrome_->Browsers().front().pid, browser->pid);

  ASSERT_TRUE(chrome_->Quit());
  ASSERT_TRUE(WaitUntil([&] { return LineCount(exited) >= 1; }));
  std::this_thread::sleep_for(1s);
  EXPECT_EQ(LineCount(started), 1);
  EXPECT_EQ(LineCount(exited), 1);
}

// Regression: #307
TEST_F(LauncherTest, StandsInForAPipeClient) {
  // Puppeteer brings a profile of its own.
  const std::filesystem::path profile = chrome_->dir() / L"Client Profile";
  const Launched launcher = chrome_->Launch(
      std::format(
          LR"(--remote-debugging-pipe --user-data-dir="{}" about:blank)",
          profile.wstring()),
      Client::kCrtPipes);
  DevToolsPipe devtools(launcher.to_chrome.get(), launcher.from_chrome.get());
  EXPECT_TRUE(devtools.Call("Browser.getVersion").contains(kProduct));
  EXPECT_TRUE(std::filesystem::exists(profile));
  EXPECT_FALSE(std::filesystem::exists(chrome_->data()));
  EXPECT_EQ(::WaitForSingleObject(launcher.process.get(), 0), WAIT_TIMEOUT);
  devtools.Call("Browser.close");
  ASSERT_EQ(::WaitForSingleObject(launcher.process.get(), kTimeoutMs),
            WAIT_OBJECT_0);
  EXPECT_EQ(ExitCode(launcher), 0u);
}

// Regression: #307
TEST_F(LauncherTest, StandsInForChromeDriverPipes) {
  const Launched launcher = chrome_->Launch(L"about:blank", Client::kRawPipes);
  DevToolsPipe devtools(launcher.to_chrome.get(), launcher.from_chrome.get());
  EXPECT_TRUE(devtools.Call("Browser.getVersion").contains(kProduct));
  EXPECT_EQ(::WaitForSingleObject(launcher.process.get(), 0), WAIT_TIMEOUT);
  devtools.Call("Browser.close");
  ASSERT_EQ(::WaitForSingleObject(launcher.process.get(), kTimeoutMs),
            WAIT_OBJECT_0);
  EXPECT_EQ(ExitCode(launcher), 0u);
}

// Regression: #307
TEST_F(LauncherTest, StandsInForAPortClient) {
  const Launched launcher = chrome_->Launch(
      L"--remote-debugging-port=0 about:blank", Client::kStderr);
  const std::wstring url =
      ReadDevToolsUrl(launcher.from_chrome.get(), kTimeout);
  ASSERT_TRUE(url.starts_with(L"ws://"));
  DevToolsSocket devtools;
  ASSERT_TRUE(devtools.Connect(url));
  EXPECT_TRUE(devtools.Call("Browser.getVersion").contains(kProduct));
  EXPECT_EQ(::WaitForSingleObject(launcher.process.get(), 0), WAIT_TIMEOUT);
  devtools.Call("Browser.close");
  ASSERT_EQ(::WaitForSingleObject(launcher.process.get(), kTimeoutMs),
            WAIT_OBJECT_0);
  EXPECT_EQ(ExitCode(launcher), 0u);
}

// Regression: #307
TEST_F(LauncherTest, EndingTheLauncherEndsTheBrowser) {
  const Launched launcher = chrome_->Launch(
      L"--remote-debugging-pipe about:blank", Client::kCrtPipes);
  DevToolsPipe devtools(launcher.to_chrome.get(), launcher.from_chrome.get());
  ASSERT_TRUE(devtools.Call("Browser.getVersion").contains(kProduct));
  ::TerminateProcess(launcher.process.get(), 1);
  EXPECT_TRUE(WaitUntil([&] { return chrome_->Processes().empty(); }));
}

// Regression: #307
TEST_F(LauncherTest, WaitsForAHeadlessPdf) {
  // Not `--screenshot`, which can hang while the display sleeps, with or
  // without Chrome++.
  const std::filesystem::path pdf = chrome_->dir() / L"page.pdf";
  const Launched launcher =
      chrome_->Launch(std::format(LR"(--headless --print-to-pdf="{}" )"
                                  L"data:text/html,<h1>Chrome++</h1>",
                                  pdf.wstring()));
  ASSERT_EQ(::WaitForSingleObject(launcher.process.get(), kTimeoutMs),
            WAIT_OBJECT_0);
  EXPECT_EQ(ExitCode(launcher), 0u);
  EXPECT_TRUE(std::filesystem::exists(pdf));
}

// Regression: 84d01b5 fix: run exit commands before a relaunched browser's
// startup commands
TEST_F(LauncherTest, RunsExitCommandsBeforeARelaunchedBrowsersStartup) {
  const std::filesystem::path commands = chrome_->dir() / L"commands.txt";
  // The exit commands take a second, which a relaunched browser that doesn't
  // wait for them starts within.
  chrome_->WriteIni(std::format(
      L"launch_on_startup=echo started>>\"{0}\";\r\n"
      L"launch_on_exit=ping -n 2 127.0.0.1>NUL & echo exited>>\"{0}\";\r\n",
      commands.wstring()));
  const Launched launcher = chrome_->Launch(
      L"--remote-debugging-port=0 about:blank", Client::kStderr);
  DevToolsSocket devtools;
  ASSERT_TRUE(
      devtools.Connect(ReadDevToolsUrl(launcher.from_chrome.get(), kTimeout)));
  ASSERT_TRUE(WaitUntil([&] { return LineCount(commands) == 1; }));
  devtools.Call("Target.createTarget", R"({"url":"chrome://restart"})");
  ASSERT_TRUE(WaitUntil([&] { return LineCount(commands) == 3; }));
  EXPECT_EQ(ReadLines(commands),
            (std::vector<std::string>{"started", "exited", "started"}));
}

// The job that ends the browser with the launcher lets go of a browser that
// Chrome relaunches.
TEST_F(LauncherTest, RelaunchedBrowserOutlivesTheLauncher) {
  const Launched launcher = chrome_->Launch(
      L"--remote-debugging-port=0 about:blank", Client::kStderr);
  const std::wstring url =
      ReadDevToolsUrl(launcher.from_chrome.get(), kTimeout);
  const std::optional<ChromeProcess> first = WaitForBrowser();
  ASSERT_TRUE(first);
  DevToolsSocket devtools;
  ASSERT_TRUE(devtools.Connect(url));
  devtools.Call("Target.createTarget", R"({"url":"chrome://restart"})");

  std::optional<DWORD> relaunched;
  ASSERT_TRUE(WaitUntil([&] {
    for (const ChromeProcess& browser : chrome_->Browsers()) {
      if (browser.pid != first->pid) {
        relaunched = browser.pid;
      }
    }
    return relaunched.has_value();
  }));
  ASSERT_EQ(::WaitForSingleObject(launcher.process.get(), kTimeoutMs),
            WAIT_OBJECT_0);
  std::this_thread::sleep_for(2s);
  Handle browser(::OpenProcess(SYNCHRONIZE, FALSE, *relaunched));
  ASSERT_TRUE(browser.get());
  EXPECT_EQ(::WaitForSingleObject(browser.get(), 0), WAIT_TIMEOUT);
}

// The old browser still holds the boss key while its exit commands run.
TEST_F(LauncherTest, RelaunchedBrowserTakesTheBossKey) {
  chrome_->WriteIni(
      L"boss_key=Ctrl+Alt+Shift+F11\r\n"
      L"launch_on_exit=ping -n 3 127.0.0.1>NUL\r\n");
  const Launched launcher = chrome_->Launch(
      L"--remote-debugging-port=0 about:blank", Client::kStderr);
  DevToolsSocket devtools;
  ASSERT_TRUE(
      devtools.Connect(ReadDevToolsUrl(launcher.from_chrome.get(), kTimeout)));
  const std::optional<ChromeProcess> first = WaitForBrowser();
  ASSERT_TRUE(first);
  ASSERT_TRUE(WaitUntil(IsHotkeyTaken));
  devtools.Call("Target.createTarget", R"({"url":"chrome://restart"})");
  ASSERT_TRUE(WaitUntil([&] {
    const std::vector<ChromeProcess> browsers = chrome_->Browsers();
    return browsers.size() == 1 && browsers.front().pid != first->pid;
  }));
  EXPECT_TRUE(WaitUntil(IsHotkeyTaken));
}

}  // namespace
