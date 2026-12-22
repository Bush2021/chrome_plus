#include <windows.h>

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

#include "chrome_test.h"
#include "devtools.h"
#include "gtest/gtest.h"
#include "test_chrome.h"

using namespace std::chrono_literals;

namespace {

// The text a person sees on a page, including what its web components keep in
// shadow roots, as WebUI pages such as chrome://settings do.
constexpr std::string_view kVisibleText = R"js((function text(node) {
  let s = '';
  for (const child of node.childNodes) {
    if (child.nodeType !== Node.TEXT_NODE) {
      s += text(child);
      continue;
    }
    const range = document.createRange();
    range.selectNodeContents(child);
    if (range.getClientRects().length) s += child.data;
  }
  return node.shadowRoot ? s + text(node.shadowRoot) : s;
})(document.body))js";

// Whether a person sees the update error or its icon, empty before the check
// has failed. The error links to a page about it.
constexpr std::string_view kUpdateError = R"js((function find(root) {
  const link = root.querySelector('#updateStatusMessage a[href*=installer]');
  if (link) {
    const seen = element => element.getClientRects().length > 0;
    const icon = root.querySelector('.icon-container');
    return seen(link) || seen(icon) ? 'shown' : 'hidden';
  }
  for (const element of root.querySelectorAll('*')) {
    const error = element.shadowRoot && find(element.shadowRoot);
    if (error) return error;
  }
  return '';
})(document))js";

class AboutPageTest : public ChromeTest {
 protected:
  // Starts Chrome and returns the session of its about page.
  std::string OpenAboutPage() {
    launcher_ = chrome_->Launch(L"--remote-debugging-pipe about:blank",
                                Client::kCrtPipes);
    devtools_.emplace(launcher_.to_chrome.get(), launcher_.from_chrome.get());
    return devtools_->OpenTab("chrome://settings/help");
  }

  Launched launcher_;
  std::optional<DevToolsPipe> devtools_;
};

// Regression: 15e6d6c fix: show the about page version on Chrome 162
// Regression: #263
TEST_F(AboutPageTest, ShowsChromePlus) {
  const std::string page = OpenAboutPage();
  ASSERT_FALSE(page.empty());
  std::string text;
  EXPECT_TRUE(WaitUntil([&] {
    text = devtools_->Evaluate(page, kVisibleText);
    return text.contains("Powered by Chrome++ Next");
  })) << text;
}

// A portable Chrome has no updater, so its own check always fails.
// Regression: b8f785d fix: hide update errors on Chrome 151
TEST_F(AboutPageTest, HidesTheUpdateError) {
  const std::string page = OpenAboutPage();
  ASSERT_FALSE(page.empty());
  std::string error;
  EXPECT_TRUE(WaitUntil([&] {
    error = devtools_->Evaluate(page, kUpdateError);
    return !error.empty();
  }));
  EXPECT_EQ(error, "hidden");
}

}  // namespace
