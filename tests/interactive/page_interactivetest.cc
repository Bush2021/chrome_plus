#include <windows.h>

#include <chrono>
#include <string>
#include <thread>

#include "chrome_ui.h"
#include "gtest/gtest.h"
#include "interactive_test.h"

using namespace std::chrono_literals;

namespace {

using PageTest = InteractiveTest;

// Chrome keeps an accessibility tree of every page from the first time anything
// reads one through UI Automation, which makes large pages lag. This test reads
// Chrome's own UI only after it has seen what Chrome++ did.
// Regression: #270
TEST_F(PageTest, GesturesLeavePageAccessibilityOff) {
  Start(
      L"[tabs]\r\nright_click_close=1\r\nhover_tab=1\r\n"
      L"open_url_new_tab=1\r\nopen_bookmark_new_tab=1\r\n",
      {L"One", L"Two", L"Three"});
  const POINT page = PagePoint();
  DoubleClick(page);
  Wheel(page, 1);
  Click(page, Button::kMiddle);
  Click(page, Button::kRight);
  Press(VK_ESCAPE);
  Click(page);
  Press(VK_RETURN);
  // Enter in the address bar opens the page once more.
  ASSERT_TRUE(WaitUntil([&] {
    Press({VK_CONTROL}, 'L');
    Press(VK_RETURN);
    return WaitUntil([&] { return Pages().size() == 4; }, 20s);
  }));
  Click(page);
  Press(VK_RETURN);
  Press({VK_CONTROL}, 'W');
  ASSERT_TRUE(PagesBecome({"One", "Three", "Two"}));
  std::this_thread::sleep_for(500ms);
  Press({VK_CONTROL}, 'W');
  ASSERT_TRUE(PagesBecome({"One", "Two"}));
  std::this_thread::sleep_for(1s);

  // The box is unchecked until the page has loaded, whatever the real state.
  const auto web_accessibility = [&] {
    const std::string page = devtools_->OpenTab("chrome://accessibility");
    std::string checked;
    WaitUntil([&] {
      checked = devtools_->Evaluate(
          page,
          "document.readyState === 'complete' ? "
          "String(document.querySelector('#web')?.checked ?? '') : ''");
      return !checked.empty();
    });
    return checked;
  };
  EXPECT_EQ(web_accessibility(), "false");
  ui_.Tabs(window_);
  EXPECT_TRUE(WaitUntil([&] { return web_accessibility() == "true"; }));
}

}  // namespace
