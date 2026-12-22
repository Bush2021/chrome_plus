#include <windows.h>

#include "gtest/gtest.h"
#include "interactive_test.h"

namespace {

constexpr wchar_t kPoliciesKey[] = L"Software\\Policies\\Google\\Chrome";

// Turns JavaScript off by policy in every Chrome of this Windows account, so
// this test runs only where the interactive tests do, though it sends no input.
class PoliciesTest : public InteractiveTest {
 protected:
  void SetUp() override {
    InteractiveTest::SetUp();
    if (IsSkipped() || HasFatalFailure()) {
      return;
    }
    HKEY key = nullptr;
    DWORD disposition = 0;
    // Volatile, so that a test that is killed leaves nothing after a restart.
    const LSTATUS status = ::RegCreateKeyExW(
        HKEY_CURRENT_USER, kPoliciesKey, 0, nullptr, REG_OPTION_VOLATILE,
        KEY_SET_VALUE, nullptr, &key, &disposition);
    if (status == ERROR_ACCESS_DENIED) {
      GTEST_SKIP() << "Only an administrator can set policies.";
    }
    ASSERT_EQ(status, ERROR_SUCCESS);
    created_ = disposition == REG_CREATED_NEW_KEY;
    if (created_) {
      constexpr DWORD kBlock = 2;
      EXPECT_EQ(::RegSetValueExW(key, L"DefaultJavaScriptSetting", 0, REG_DWORD,
                                 reinterpret_cast<const BYTE*>(&kBlock),
                                 sizeof(kBlock)),
                ERROR_SUCCESS);
    }
    ::RegCloseKey(key);
    ASSERT_TRUE(created_) << "This account already has Chrome policies.";
  }

  void TearDown() override {
    if (created_) {
      EXPECT_EQ(::RegDeleteKeyW(HKEY_CURRENT_USER, kPoliciesKey),
                ERROR_SUCCESS);
    }
    InteractiveTest::TearDown();
  }

 private:
  bool created_ = false;
};

TEST_F(PoliciesTest, IgnorePoliciesKeepsThemFromApplying) {
  for (const bool ignore : {false, true}) {
    StartWithUrls(ignore ? L"ignore_policies=1\r\n" : L"",
                  {Page(L"Blocked", L"<script>document.title='Ran'</script>")});
    ASSERT_FALSE(HasFatalFailure());
    const Titles expected{ignore ? "Ran" : "Blocked"};
    EXPECT_TRUE(PagesBecome(expected));
    EXPECT_TRUE(PagesStay(expected));
    ASSERT_TRUE(chrome_->Quit());
  }
}

}  // namespace
