#include <windows.h>

#include <chrono>
#include <vector>

#include "chrome_ui.h"
#include "gtest/gtest.h"
#include "interactive_test.h"

using namespace std::chrono_literals;

namespace {

class WindowTest : public InteractiveTest {
 protected:
  void TearDown() override {
    if (other_) {
      ::DestroyWindow(other_);
      SetLockTimeout(lock_timeout_);
    }
    InteractiveTest::TearDown();
  }

  // Puts a window of this program in front, as a person does who clicks it.
  void ClickOtherProgram() {
    if (!other_) {
      // On top, where Chrome can't cover it.
      other_ = ::CreateWindowExW(WS_EX_TOPMOST, L"EDIT", L"Other program",
                                 WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 400,
                                 300, nullptr, nullptr, nullptr, nullptr);
      ::SystemParametersInfoW(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &lock_timeout_,
                              0);
    }
    RECT rect;
    ::GetWindowRect(other_, &rect);
    Click(Center(rect));
    ASSERT_TRUE(WaitUntil([this] {
      MSG message;
      while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        ::DispatchMessageW(&message);
      }
      return ::GetForegroundWindow() == other_;
    })) << ForegroundWindowText();
    // While this is 0, any program may take the front.
    constexpr DWORD kWindowsDefault = 200000;
    SetLockTimeout(kWindowsDefault);
  }

  bool ChromeComesToTheFront() {
    return WaitUntil(
        [this] {
          const std::vector<ChromeProcess> browsers = chrome_->Browsers();
          window_ = browsers.empty()
                        ? nullptr
                        : ChromeUi::MainWindow(browsers.front().pid);
          return window_ && ::GetForegroundWindow() == window_;
        },
        30s);
  }

 private:
  static void SetLockTimeout(DWORD timeout) {
    ::SystemParametersInfoW(SPI_SETFOREGROUNDLOCKTIMEOUT, 0,
                            reinterpret_cast<void*>(ULONG_PTR{timeout}), 0);
  }

  HWND other_ = nullptr;
  DWORD lock_timeout_ = 0;
};

// Only what the program in front starts may take the front, and the launcher
// has to pass that on to the browser.
TEST_F(WindowTest, OpensInFrontOfTheProgramThatStartsIt) {
  chrome_->WriteIni();
  ClickOtherProgram();
  chrome_->Launch(Page(L"One"));
  EXPECT_TRUE(ChromeComesToTheFront()) << ForegroundWindowText();

  // Chrome is running now, and opens the page in the window it has.
  ClickOtherProgram();
  chrome_->Launch(Page(L"Two"));
  EXPECT_TRUE(ChromeComesToTheFront()) << ForegroundWindowText();
}

}  // namespace
