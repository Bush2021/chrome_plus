#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "interactive_test.h"

namespace {

// The program in CHROME_PLUS_TEST_PROGRAM, which .github/workflows/build.yml
// has installed. A test without its program skips.
class ProgramsTest : public InteractiveTest {
 protected:
  void SetUp() override {
    wchar_t program[32] = {};
    ::GetEnvironmentVariableW(L"CHROME_PLUS_TEST_PROGRAM", program, 32);
    const std::string test =
        testing::UnitTest::GetInstance()->current_test_info()->name();
    if (test != Narrow(program)) {
      GTEST_SKIP() << "Needs CHROME_PLUS_TEST_PROGRAM=" << test << ".";
    }
    InteractiveTest::SetUp();
  }
};

// Weasel, an input method that Chrome loads into its browser process.
TEST_F(ProgramsTest, Weasel) {
  StartWithUrls(
      L"", {Page(L"Typed:",
                 L"<textarea style='width:99vw;height:90vh'></textarea><script>"
                 L"addEventListener('input', e => { if (e.inputType != "
                 L"'insertCompositionText' || !e.isComposing) document.title = "
                 L"'Typed:' + escape(e.target.value); });"
                 L"addEventListener('compositionend', e => document.title = "
                 L"'Typed:' + escape(e.target.value))</script>")});
  Click(PagePoint());
  for (WORD key : {'N', 'I', 'H', 'A', 'O'}) {
    Press(key);
  }
  EXPECT_TRUE(PagesStay({"Typed:"}));
  Press(VK_SPACE);
  EXPECT_TRUE(PagesBecome({"Typed:%u4F60%u597D"}));
}

// MacType draws the text of every program it is in.
// Regression: #76
// Chrome 159 and MacType 2025.6.9 don't crash without the fix either.
TEST_F(ProgramsTest, MacType) {
  Start(L"", {L"One"});
  std::vector<std::string> pages;
  for (const std::string_view url :
       {"data:text/html,<title>Text</title><h1>Text</h1>", "chrome://flags",
        "chrome://extensions"}) {
    pages.push_back(devtools_->OpenTab(url));
  }
  for (const std::string& page : pages) {
    EXPECT_TRUE(WaitUntil([&] {
      return devtools_->Evaluate(page, "document.readyState") == "complete";
    }));
  }
  // Chrome keeps starting renderers, and a new one doesn't have it yet.
  EXPECT_TRUE(WaitUntil([&] {
    const std::vector<ChromeProcess> processes = chrome_->Processes();
    const auto is_renderer = [](const ChromeProcess& process) {
      return process.command_line.contains(L"--type=renderer");
    };
    return std::ranges::any_of(processes, &ChromeProcess::IsBrowser) &&
           std::ranges::any_of(processes, is_renderer) &&
           std::ranges::all_of(processes, [&](const ChromeProcess& process) {
             return (!process.IsBrowser() && !is_renderer(process)) ||
                    !LoadedModules(process.pid, L"MacType64.dll").empty();
           });
  }));
}

}  // namespace
