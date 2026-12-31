#include <windows.h>

#include <uiautomation.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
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
      // Windows would put another window in place of this one, which gets no
      // messages while Chrome starts.
      ::DisableProcessWindowsGhosting();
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

// The DLL that 7-Zip adds to the menus of files, or nothing without a 7-Zip
// for this architecture.
std::wstring SevenZipMenuDll() {
  wchar_t path[MAX_PATH] = {};
  DWORD size = sizeof(path);
  ::RegGetValueW(HKEY_CLASSES_ROOT,
                 L"CLSID\\{23170F69-40C1-278A-1000-000100020000}\\"
                 L"InprocServer32",
                 nullptr, RRF_RT_REG_SZ, nullptr, path, &size);
  const HMODULE dll = ::LoadLibraryW(path);
  if (!dll) {
    return {};
  }
  ::FreeLibrary(dll);
  return std::filesystem::path(path).filename().wstring();
}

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

// Chrome gives Windows the entries of this menu under an ID of its own, and
// Windows starts another chrome.exe for the one a person picks.
TEST_F(WindowTest, TaskbarMenuOpensAWindowInTheSameGroup) {
  Start(L"", {L"One"});
  const std::wstring id = AppUserModelId(window_);
  const HWND taskbar = ::FindWindowW(L"Shell_TrayWnd", nullptr);
  ASSERT_TRUE(WaitUntil([&] {
    const std::optional<RECT> button = ui_.FindById(taskbar, L"Appid: " + id);
    if (!button) {
      return false;
    }
    Click(Center(*button), Button::kRight);
    // The first entry has the keyboard.
    if (WaitUntil([&] { return ui_.FocusedName() == L"New window"; }, 5s)) {
      return true;
    }
    Press(VK_ESCAPE);
    return false;
  })) << Narrow(ui_.FocusedName());
  Press(VK_RETURN);
  std::vector<HWND> windows;
  EXPECT_TRUE(WaitUntil([&] {
    windows = chrome_->Windows(pid_);
    std::erase_if(windows, [&](HWND window) {
      return window == window_ || AppUserModelId(window) != id;
    });
    return !windows.empty();
  }));
  EXPECT_EQ(chrome_->Browsers().size(), 1u);
}

// Chrome shows this window in a process of its own, which loads Chrome++ and
// what other programs add to the menus of files.
TEST_F(WindowTest, FileDialogShowsTheMenuOfAFile) {
  Start(L"", {L"One"});
  const std::filesystem::path folder = chrome_->dir() / L"Files";
  std::filesystem::create_directory(folder);
  std::ofstream(folder / L"Document") << "text";
  HWND dialog = nullptr;
  DWORD pid = 0;
  Press({VK_CONTROL}, 'O');
  ASSERT_TRUE(WaitUntil([&] {
    dialog = ::GetForegroundWindow();
    ::GetWindowThreadProcessId(dialog, &pid);
    wchar_t name[16] = {};
    ::GetClassNameW(dialog, name, 16);
    return std::wstring_view(name) == L"#32770" &&
           std::ranges::contains(chrome_->Processes(), pid,
                                 &ChromeProcess::pid);
  })) << ForegroundWindowText();
  // The field can miss what is typed while the window opens.
  ASSERT_TRUE(WaitUntil([&] {
    Press({VK_MENU}, 'N');
    Press({VK_CONTROL}, 'A');
    Type(folder.wstring());
    return WaitUntil([&] { return ui_.FocusedText() == folder; }, 2s);
  })) << Narrow(ui_.FocusedText());
  Press(VK_RETURN);
  std::optional<RECT> file;
  ASSERT_TRUE(WaitUntil([&] {
    file = ui_.Find(dialog, UIA_ListItemControlTypeId, L"Document");
    return file.has_value();
  }));
  Click({file->left + 20, (file->top + file->bottom) / 2}, Button::kRight);
  EXPECT_TRUE(WaitUntil([&] {
    DWORD owner = 0;
    ::GetWindowThreadProcessId(::FindWindowW(L"#32768", nullptr), &owner);
    return owner == pid;
  }));
  for (const ChromeProcess& process : chrome_->Processes()) {
    PROCESS_MITIGATION_IMAGE_LOAD_POLICY policy{};
    const HANDLE handle =
        ::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, process.pid);
    ::GetProcessMitigationPolicy(handle, ProcessImageLoadPolicy, &policy,
                                 sizeof(policy));
    ::CloseHandle(handle);
    std::cout << "PROBE " << (process.pid == pid ? "DIALOG " : "")
              << process.pid << " prefer32 " << policy.PreferSystem32Images
              << ' ' << Narrow(process.command_line).substr(0, 400) << '\n';
    for (const auto& dll : LoadedModules(process.pid, L"version.dll")) {
      std::cout << "PROBE     " << Narrow(dll.wstring()) << '\n';
    }
  }
  EXPECT_TRUE(std::ranges::any_of(LoadedModules(pid, L"version.dll"),
                                  [&](const std::filesystem::path& dll) {
                                    return std::filesystem::equivalent(
                                        dll.parent_path(), chrome_->app());
                                  }));
  if (const std::wstring dll = SevenZipMenuDll(); !dll.empty()) {
    EXPECT_FALSE(LoadedModules(pid, dll).empty()) << Narrow(dll);
  }
  Press(VK_ESCAPE);
  Press(VK_ESCAPE);
  EXPECT_TRUE(WaitUntil([&] { return !::IsWindow(dialog); }));
}

}  // namespace
