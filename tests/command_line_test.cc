#include "command_line.h"

#include <optional>
#include <string>
#include <string_view>

#include "gtest/gtest.h"

namespace {

std::wstring BrowserArgs(
    const wchar_t* command_line,
    std::wstring_view configured_args = L"",
    const std::optional<std::wstring>& user_data_dir = std::nullopt,
    const std::optional<std::wstring>& disk_cache_dir = std::nullopt) {
  return GetBrowserArgs(command_line, configured_args, user_data_dir,
                        disk_cache_dir);
}

// Regression: #76
TEST(GetBrowserArgsTest, AddsPortableAndDisablesWinSboxNoFakeGdiInit) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe https://example.com/"),
            L"https://example.com/ --portable "
            L"--disable-features=WinSboxNoFakeGdiInit");
}

// Regression: #11
TEST(GetBrowserArgsTest, KeepsConfiguredSwitchesWhole) {
  EXPECT_EQ(
      BrowserArgs(L"chrome.exe", L"--disk-cache-size=1 --force-dark-mode"),
      L"--disk-cache-size=1 --force-dark-mode --portable "
      L"--disable-features=WinSboxNoFakeGdiInit");
}

// Regression: #176
TEST(GetBrowserArgsTest, MergesDisableFeaturesIntoOneSwitch) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe --disable-features=A",
                        L"--disable-features=B,C"),
            L"--portable --disable-features=A,B,C,WinSboxNoFakeGdiInit");
}

TEST(GetBrowserArgsTest, AddsConfiguredDirectories) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe", L"", L"D:\\Data", L"D:\\Cache"),
            L"--portable --disable-features=WinSboxNoFakeGdiInit "
            L"--user-data-dir=D:\\Data --disk-cache-dir=D:\\Cache");
}

// Regression: #127
// Regression: #212
TEST(GetBrowserArgsTest, LauncherDirectoriesWin) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe --user-data-dir=C:\\Work "
                        L"--disk-cache-dir=C:\\Temp",
                        L"", L"D:\\Data", L"D:\\Cache"),
            L"--user-data-dir=C:\\Work --disk-cache-dir=C:\\Temp --portable "
            L"--disable-features=WinSboxNoFakeGdiInit");
}

// Regression: #229
TEST(GetBrowserArgsTest, QuotesOnlyArgumentsWithSpaces) {
  const std::wstring args =
      BrowserArgs(L"chrome.exe", L"--lang=en", L"D:\\My Chrome\\Data");
  EXPECT_EQ(args,
            L"--lang=en --portable --disable-features=WinSboxNoFakeGdiInit "
            L"\"--user-data-dir=D:\\My Chrome\\Data\"");
  EXPECT_EQ(GetSwitchValue((L"chrome.exe " + args).c_str(), L"--user-data-dir"),
            L"D:\\My Chrome\\Data");
}

// Regression: #181
TEST(GetBrowserArgsTest, KeepsSingleArgumentVerbatim) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe --single-argument D:\\Docs\\你  好.pdf",
                        L"", L"D:\\Data"),
            L"--portable --disable-features=WinSboxNoFakeGdiInit "
            L"--user-data-dir=D:\\Data --single-argument D:\\Docs\\你  好.pdf");
}

// Regression: #181
TEST(GetBrowserArgsTest, KeepsArgumentsAfterSentinelLast) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe --incognito -- --not-a-switch", L"",
                        L"D:\\Data"),
            L"--incognito --portable --disable-features=WinSboxNoFakeGdiInit "
            L"--user-data-dir=D:\\Data -- --not-a-switch");
}

TEST(GetSwitchValueTest, ReadsSwitches) {
  const wchar_t* command_line = L"chrome.exe --type=renderer --portable";
  EXPECT_EQ(GetSwitchValue(command_line, L"--type"), L"renderer");
  EXPECT_EQ(GetSwitchValue(command_line, L"--portable"), L"");
  EXPECT_EQ(GetSwitchValue(command_line, L"--port"), std::nullopt);
}

// Regression: 7b80a11 fix: match launch switches by argument, not by substring
TEST(GetSwitchValueTest, IgnoresSwitchTextInOtherArguments) {
  const wchar_t* link =
      L"chrome.exe https://example.com/?content-type=a&b=--portable";
  EXPECT_EQ(GetSwitchValue(link, L"--type"), std::nullopt);
  EXPECT_EQ(GetSwitchValue(link, L"--portable"), std::nullopt);
  EXPECT_EQ(GetSwitchValue(L"chrome.exe -- --portable", L"--portable"),
            std::nullopt);
  EXPECT_EQ(GetSwitchValue(L"chrome.exe --single-argument D:\\a --portable.pdf",
                           L"--portable"),
            std::nullopt);
}

// Regression: #130
TEST(LauncherWaitsForBrowserTest, NotForAPerson) {
  EXPECT_FALSE(LauncherWaitsForBrowser(L"chrome.exe"));
  EXPECT_FALSE(LauncherWaitsForBrowser(L"chrome.exe https://example.com/"));
  EXPECT_FALSE(
      LauncherWaitsForBrowser(L"chrome.exe --single-argument D:\\a.pdf"));
  EXPECT_FALSE(LauncherWaitsForBrowser(
      L"chrome.exe https://example.com/?--remote-debugging-port=9222"));
  EXPECT_FALSE(LauncherWaitsForBrowser(L"chrome.exe -- --headless"));
}

// Regression: #307
TEST(LauncherWaitsForBrowserTest, ForAProgram) {
  // Puppeteer and Playwright
  EXPECT_TRUE(LauncherWaitsForBrowser(
      L"chrome.exe --remote-debugging-pipe --user-data-dir=D:\\p about:blank"));
  // Puppeteer without a pipe, ChromeDriver
  EXPECT_TRUE(LauncherWaitsForBrowser(
      L"chrome.exe --remote-debugging-port=0 --user-data-dir=D:\\p"));
  // ChromeDriver with pipes
  EXPECT_TRUE(LauncherWaitsForBrowser(
      L"chrome.exe --remote-debugging-pipe --remote-debugging-io-pipes=8,12"));
  EXPECT_TRUE(LauncherWaitsForBrowser(
      L"chrome.exe --headless --screenshot=D:\\a.png https://example.com/"));
  EXPECT_TRUE(LauncherWaitsForBrowser(
      L"chrome.exe --headless=new --print-to-pdf about:blank"));
}

}  // namespace
