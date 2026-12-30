#include <windows.h>

#include <optional>
#include <string>

#include "chrome_test.h"
#include "gtest/gtest.h"
#include "interactive_test.h"

namespace {

// A page with a video, set by .github/workflows/idm.yml, which also starts
// Internet Download Manager and has Chrome install its extension.
std::wstring VideoPage() {
  wchar_t value[MAX_PATH] = {};
  ::GetEnvironmentVariableW(L"CHROME_PLUS_TEST_IDM_PAGE", value, MAX_PATH);
  return value;
}

class IdmTest : public InteractiveTest {
 protected:
  void SetUp() override {
    if (VideoPage().empty()) {
      GTEST_SKIP() << "Needs Internet Download Manager.";
    }
    InteractiveTest::SetUp();
  }
};

// Regression: #130
TEST_F(IdmTest, ShowsTheDownloadPanel) {
  // Without DevTools, for which the launcher stays and the panel doesn't show.
  chrome_->Launch(L"--start-maximized about:blank");
  const std::optional<ChromeProcess> browser = WaitForBrowser();
  ASSERT_TRUE(browser);
  pid_ = browser->pid;
  ASSERT_TRUE(WaitUntil([&] {
    window_ = ChromeUi::MainWindow(pid_);
    return window_ != nullptr;
  }));
  // The extension opens this page once it is installed. IDM ignores a video
  // that was open before the extension started.
  ASSERT_TRUE(WaitUntil([&] {
    return ui_.FindTab(window_, L"IDM Integration Module").has_value();
  }));
  chrome_->Launch(VideoPage());
  // IDM puts the panel into Chrome's window as a child window.
  EXPECT_TRUE(WaitUntil([&] {
    return ::IsWindowVisible(::FindWindowExW(
        window_, nullptr, L"IDM Download Button class", nullptr));
  }));
}

}  // namespace
