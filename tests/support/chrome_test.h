#ifndef CHROME_PLUS_TESTS_SUPPORT_CHROME_TEST_H_
#define CHROME_PLUS_TESTS_SUPPORT_CHROME_TEST_H_

#include <optional>

#include "gtest/gtest.h"
#include "test_chrome.h"

// A test with a portable Chrome of its own. After each one Chrome has to close
// by itself and leave no crash dump.
class ChromeTest : public testing::Test {
 protected:
  void SetUp() override;
  void TearDown() override;

  // Waits for the browser process that the launcher starts.
  std::optional<ChromeProcess> WaitForBrowser() const;

  std::optional<TestChrome> chrome_;
};

#endif  // CHROME_PLUS_TESTS_SUPPORT_CHROME_TEST_H_
