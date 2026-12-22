#include "appid.h"

#include "gtest/gtest.h"

namespace {

// Regression: e6668a0 fix(appid): map every AppUserModelID Chrome hands to
// Windows
TEST(IsWebAppIdTest, KeepsOnlyWebAppIds) {
  EXPECT_TRUE(IsWebAppId(L"Chrome._crx_abcdefghijklmnopabcdefghijklmnop"));
  EXPECT_TRUE(
      IsWebAppId(L"Chrome._crx_abcdefghijklmnopabcdefghijklmnop.Profile 1"));
  EXPECT_FALSE(IsWebAppId(L"Chrome"));
  EXPECT_FALSE(IsWebAppId(L"Chrome.UserData.Profile 1"));
  // An `--app=<url>` window.
  EXPECT_FALSE(IsWebAppId(L"Chrome.example.com_/app"));
  EXPECT_FALSE(IsWebAppId(L"_crx_abcdefghijklmnop"));
}

}  // namespace
