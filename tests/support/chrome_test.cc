#include "chrome_test.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

using namespace std::chrono_literals;

namespace {

class CopyEnvironment : public testing::Environment {
 public:
  void TearDown() override {
    if (!TestChrome::SkipReason()) {
      TestChrome::RemoveCopy();
    }
  }
};

testing::Environment* const copy_environment =
    testing::AddGlobalTestEnvironment(new CopyEnvironment);

}  // namespace

void ChromeTest::SetUp() {
  if (const std::optional<std::string> reason = TestChrome::SkipReason()) {
    GTEST_SKIP() << *reason;
  }
  static const std::string copy_error = TestChrome::MakeCopy();
  ASSERT_EQ(copy_error, "");
  const std::string name =
      testing::UnitTest::GetInstance()->current_test_info()->name();
  chrome_.emplace(std::wstring(name.begin(), name.end()));
  ASSERT_EQ(chrome_->Install(), "");
  chrome_->WriteIni();
}

void ChromeTest::TearDown() {
  if (!chrome_) {
    return;
  }
  // Regression: #271
  // Chrome 162 exits without the fix too.
  EXPECT_TRUE(chrome_->Quit()) << "Chrome didn't exit.";
  // Chrome++ runs in the browser and in the renderers, so a crash in either
  // fails the test.
  const std::vector<std::filesystem::path> dumps = chrome_->CrashDumps();
  EXPECT_TRUE(dumps.empty()) << dumps.size() << " crash dumps";
  for (const std::filesystem::path& dump : dumps) {
    if (const std::optional<std::filesystem::path> artifacts = ArtifactsDir()) {
      std::filesystem::copy_file(
          dump, *artifacts / dump.filename(),
          std::filesystem::copy_options::overwrite_existing);
    }
  }
  if (HasFailure()) {
    std::cout << "Chrome++_Debug.log:\n" << chrome_->DebugLog() << '\n';
  }
  chrome_.reset();
}

std::optional<ChromeProcess> ChromeTest::WaitForBrowser() const {
  std::optional<ChromeProcess> browser;
  WaitUntil([&] {
    const std::vector<ChromeProcess> browsers = chrome_->Browsers();
    if (!browsers.empty()) {
      browser = browsers.front();
    }
    return browser.has_value();
  });
  return browser;
}
