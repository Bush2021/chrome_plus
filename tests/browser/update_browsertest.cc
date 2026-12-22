#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "chrome_test.h"
#include "gtest/gtest.h"
#include "test_chrome.h"
#include "update.h"

namespace fs = std::filesystem;

namespace {

// Pitstop stages a new build beside the running one, and Chrome++ swaps it in
// when Chrome runs chrome.exe with `kFinishUpdateSwitch`.
class UpdateTest : public ChromeTest {
 protected:
  void SetUp() override {
    ChromeTest::SetUp();
    if (!IsSkipped() && !HasFatalFailure()) {
      chrome_->WriteIni(L"managed_updates=1\r\n");
    }
  }

  void Write(std::wstring_view name, std::string_view text) const {
    std::ofstream(chrome_->app() / name, std::ios::binary) << text;
  }

  std::string Read(std::wstring_view name) const {
    return ReadAll(chrome_->app() / name);
  }

  // Marks the installed version, whose chrome.dll is there, as staged.
  void Stage() const {
    for (const fs::directory_entry& entry :
         fs::directory_iterator(chrome_->app())) {
      if (entry.is_directory()) {
        Write(L"chrome++.staged", entry.path().filename().string() + "\r\n");
      }
    }
    Write(L"new_chrome.exe", "new");
  }

  // Returns the exit code, which is one of the installer's: 23 for a finished
  // swap and 24 for a failed one (chrome/installer/util/util_constants.h).
  DWORD FinishUpdate() const {
    const Launched chrome = chrome_->Launch(kFinishUpdateSwitch);
    ::WaitForSingleObject(chrome.process.get(),
                          static_cast<DWORD>(kTimeout.count()));
    return ExitCode(chrome);
  }
};

// Builds are compared with `==`: a failed EXPECT_EQ would print them.
TEST_F(UpdateTest, SwapsInAStagedBuild) {
  Stage();
  const std::string old_build = Read(L"chrome.exe");
  EXPECT_EQ(FinishUpdate(), 23u);
  EXPECT_EQ(Read(L"chrome.exe"), "new");
  EXPECT_TRUE(Read(L"old_chrome.exe") == old_build);
  EXPECT_FALSE(fs::exists(chrome_->app() / L"new_chrome.exe"));
  EXPECT_FALSE(fs::exists(chrome_->app() / L"chrome++.staged"));
}

TEST_F(UpdateTest, KeepsTheBuildWithoutAStagedOne) {
  Write(L"new_chrome.exe", "new");
  const std::string build = Read(L"chrome.exe");
  EXPECT_EQ(FinishUpdate(), 24u);
  EXPECT_TRUE(Read(L"chrome.exe") == build);
}

TEST_F(UpdateTest, PutsTheBuildBackWhenTheSwapFails) {
  Stage();
  Write(L"chrome_proxy.exe", "proxy");
  Write(L"new_chrome_proxy.exe", "new proxy");
  // A file can't replace a folder.
  fs::create_directories(chrome_->app() / L"old_chrome_proxy.exe" / L"folder");
  const std::string build = Read(L"chrome.exe");
  EXPECT_EQ(FinishUpdate(), 24u);
  EXPECT_TRUE(Read(L"chrome.exe") == build);
  EXPECT_EQ(Read(L"new_chrome.exe"), "new");
  EXPECT_EQ(Read(L"chrome_proxy.exe"), "proxy");
  EXPECT_EQ(Read(L"new_chrome_proxy.exe"), "new proxy");
  EXPECT_TRUE(fs::exists(chrome_->app() / L"chrome++.staged"));
}

}  // namespace
