#include "command_line.h"

#include <windows.h>

#include <shellapi.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

std::vector<std::wstring> ArgumentsFromWindows(const std::wstring& line) {
  int count = 0;
  wchar_t** const values = ::CommandLineToArgvW(line.c_str(), &count);
  std::vector<std::wstring> args(values + 1, values + count);
  ::LocalFree(values);
  return args;
}

TEST(ParseArgumentsTest, SplitsAsWindowsDoes) {
  for (const wchar_t* line :
       {L"chrome.exe", L"chrome.exe  a\tb ", L"\"C:\\My Chrome\\chrome.exe\" a",
        L"\"C:\\My Chrome\\chrome.exe\"a b", L"\"chrome.exe a b",
        L"C:\\\"My Chrome\"\\chrome.exe a", L" a b", L"\ta", L"chrome.exe a\nb",
        L"chrome.exe --user-data-dir=\"C:\\My Data\\\\\" --lang=\"zh CN\""}) {
    EXPECT_EQ(ParseArguments(line), ArgumentsFromWindows(line)) << line;
  }

  // Every argument text of up to 8 characters that the rules tell apart.
  constexpr std::wstring_view kCharacters = L"a \\\"";
  constexpr size_t kLength = 8;
  for (size_t length = 1; length <= kLength; ++length) {
    for (size_t number = 0; number < size_t{1} << (2 * length); ++number) {
      std::wstring line = L"chrome.exe ";
      for (size_t i = 0; i < length; ++i) {
        line += kCharacters[number >> (2 * i) & 3];
      }
      ASSERT_EQ(ParseArguments(line), ArgumentsFromWindows(line)) << line;
    }
  }
}

TEST(GetBrowserArgsTest, AddsPortable) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe https://example.com/"),
            L"https://example.com/ --portable");
}

// Regression: #11
TEST(GetBrowserArgsTest, KeepsConfiguredSwitchesWhole) {
  EXPECT_EQ(
      BrowserArgs(L"chrome.exe", L"--disk-cache-size=1 --force-dark-mode"),
      L"--disk-cache-size=1 --force-dark-mode --portable");
}

// Regression: #176
TEST(GetBrowserArgsTest, MergesDisableFeaturesIntoOneSwitch) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe --disable-features=A",
                        L"--disable-features=B,C"),
            L"--portable --disable-features=A,B,C");
}

TEST(GetBrowserArgsTest, AddsConfiguredDirectories) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe", L"", L"D:\\Data", L"D:\\Cache"),
            L"--portable --user-data-dir=D:\\Data --disk-cache-dir=D:\\Cache");
}

// Regression: #127
// Regression: #212
TEST(GetBrowserArgsTest, LauncherDirectoriesWin) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe --user-data-dir=C:\\Work "
                        L"--disk-cache-dir=C:\\Temp",
                        L"", L"D:\\Data", L"D:\\Cache"),
            L"--user-data-dir=C:\\Work --disk-cache-dir=C:\\Temp --portable");
}

// Regression: #229
TEST(GetBrowserArgsTest, QuotesOnlyArgumentsWithSpaces) {
  const std::wstring args =
      BrowserArgs(L"chrome.exe", L"--lang=en", L"D:\\My Chrome\\Data");
  EXPECT_EQ(args,
            L"--lang=en --portable \"--user-data-dir=D:\\My Chrome\\Data\"");
  EXPECT_EQ(GetSwitchValue((L"chrome.exe " + args).c_str(), L"--user-data-dir"),
            L"D:\\My Chrome\\Data");
}

// A backslash before the closing quotation mark once made the next switch part
// of the directory.
TEST(GetBrowserArgsTest, DirectoryCanEndWithABackslash) {
  const std::wstring args =
      L"chrome.exe " +
      BrowserArgs(L"chrome.exe", L"", L"D:\\My Data\\", L"D:\\My Cache\\");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--user-data-dir"), L"D:\\My Data\\");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--disk-cache-dir"),
            L"D:\\My Cache\\");
}

TEST(GetBrowserArgsTest, QuotationMarksInTheCommandLineStay) {
  const std::wstring args =
      L"chrome.exe " +
      BrowserArgs(LR"(chrome.exe --app-name="My \"big\" app" --a=\"b\")");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--app-name"), LR"(My "big" app)");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--a"), LR"("b")");
}

TEST(GetBrowserArgsTest, ConfiguredValuesCanHaveQuotationMarks) {
  const std::wstring args =
      L"chrome.exe " +
      BrowserArgs(L"chrome.exe",
                  LR"~(--user-agent="Mozilla/5.0 (X)"  --lang="en" )~"
                  LR"~(--js-flags="--expose-gc --max-lazy")~"
                  L" --host-rules=MAP a b --mute-audio ");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--user-agent"), L"Mozilla/5.0 (X)");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--lang"), L"en");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--js-flags"),
            L"--expose-gc --max-lazy");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--host-rules"), L"MAP a b");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--mute-audio"), L"");
}

TEST(GetBrowserArgsTest, ConfiguredValuesCanEndWithABackslash) {
  const std::wstring args =
      L"chrome.exe " +
      BrowserArgs(L"chrome.exe", LR"(--a="D:\My Data\\" --mute-audio)");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--a"), LR"(D:\My Data\)");
  EXPECT_EQ(GetSwitchValue(args.c_str(), L"--mute-audio"), L"");
}

TEST(GetBrowserArgsTest, ConfiguredSwitchesCanBeQuotedWhole) {
  for (const wchar_t* configured : {LR"("--proxy-server=a b" --mute-audio)",
                                    LR"(--mute-audio "--proxy-server=a b")"}) {
    const std::wstring args =
        L"chrome.exe " + BrowserArgs(L"chrome.exe", configured);
    EXPECT_EQ(GetSwitchValue(args.c_str(), L"--proxy-server"), L"a b");
    EXPECT_EQ(GetSwitchValue(args.c_str(), L"--mute-audio"), L"");
  }
}

// Regression: #181
TEST(GetBrowserArgsTest, KeepsSingleArgumentVerbatim) {
  EXPECT_EQ(BrowserArgs(L"chrome.exe --single-argument D:\\Docs\\你  好.pdf",
                        L"", L"D:\\Data"),
            L"--portable --user-data-dir=D:\\Data --single-argument "
            L"D:\\Docs\\你  好.pdf");
}

// Regression: #181
TEST(GetBrowserArgsTest, KeepsArgumentsAfterSentinelLast) {
  EXPECT_EQ(
      BrowserArgs(L"chrome.exe --incognito -- --not-a-switch", L"",
                  L"D:\\Data"),
      L"--incognito --portable --user-data-dir=D:\\Data -- --not-a-switch");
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
