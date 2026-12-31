#include <windows.h>

#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "chrome_ui.h"
#include "gtest/gtest.h"
#include "interactive_test.h"

using namespace std::chrono_literals;

namespace {

using KeysTest = InteractiveTest;
using Microsoft::WRL::ComPtr;

using Volumes = std::vector<ComPtr<ISimpleAudioVolume>>;

// Chrome's sounds in the volume mixer, or nothing when this computer has no
// sound device.
std::optional<Volumes> Sounds(const TestChrome& chrome) {
  ComPtr<IMMDeviceEnumerator> devices;
  ComPtr<IMMDevice> device;
  ComPtr<IAudioSessionManager2> manager;
  ComPtr<IAudioSessionEnumerator> sessions;
  int count = 0;
  if (FAILED(::CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
      FAILED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)) ||
      FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL,
                              nullptr, &manager)) ||
      FAILED(manager->GetSessionEnumerator(&sessions)) ||
      FAILED(sessions->GetCount(&count))) {
    return std::nullopt;
  }
  const std::vector<ChromeProcess> processes = chrome.Processes();
  Volumes sounds;
  for (int i = 0; i < count; ++i) {
    ComPtr<IAudioSessionControl> session;
    ComPtr<IAudioSessionControl2> session2;
    ComPtr<ISimpleAudioVolume> volume;
    DWORD pid = 0;
    if (SUCCEEDED(sessions->GetSession(i, &session)) &&
        SUCCEEDED(session.As(&session2)) && SUCCEEDED(session.As(&volume)) &&
        SUCCEEDED(session2->GetProcessId(&pid)) &&
        std::ranges::contains(processes, pid, &ChromeProcess::pid)) {
      sounds.push_back(volume);
    }
  }
  return sounds;
}

// Whether each of Chrome's sounds is muted.
std::optional<std::vector<bool>> MutedSounds(const TestChrome& chrome) {
  const std::optional<Volumes> sounds = Sounds(chrome);
  if (!sounds) {
    return std::nullopt;
  }
  std::vector<bool> muted;
  for (const ComPtr<ISimpleAudioVolume>& sound : *sounds) {
    BOOL mute = FALSE;
    if (SUCCEEDED(sound->GetMute(&mute))) {
      muted.push_back(mute);
    }
  }
  return muted;
}

// Regression: 630eefe fix: stop swapped key mappings from looping
TEST_F(KeysTest, SwappedKeyMappingsDontLoop) {
  StartWithUrls(L"[keymapping]\r\nF1=F2\r\nF2=F1\r\n", {KeyLogPage()});
  Click(PagePoint());
  Press(VK_F1);
  EXPECT_TRUE(PagesBecome({"Keys:F2,"}));
  EXPECT_TRUE(PagesStay({"Keys:F2,"}));
}

// Regression: #284
TEST_F(KeysTest, KeyMappingKeepsAHeldModifierForTheNextPress) {
  StartWithUrls(L"[keymapping]\r\nCtrl+Q=F2\r\n", {KeyLogPage()});
  Click(PagePoint());
  KeyDown(VK_CONTROL);
  Press('Q');
  Press('Q');
  KeyUp(VK_CONTROL);
  EXPECT_TRUE(PagesBecome({"Keys:F2,F2,"}));
}

// Chrome++ once let go of the left key and pressed it again, which left it
// stuck after the person had let go of the right one.
TEST_F(KeysTest, KeyMappingTakesTheRightModifierKeys) {
  StartWithUrls(
      L"[keymapping]\r\nCtrl+Q=F2\r\nShift+F8=F6\r\n",
      {Page(L"Keys:",
            L"<script>addEventListener('keydown', e => { if (e.key[0] "
            L"== 'F') document.title += (e.ctrlKey ? 'Ctrl' : '') + "
            L"(e.shiftKey ? 'Shift' : '') + e.key + ','; });"
            L"</script>")});
  Click(PagePoint());
  Press({VK_RCONTROL}, 'Q');
  EXPECT_TRUE(PagesBecome({"Keys:F2,"}));
  EXPECT_FALSE(::GetAsyncKeyState(VK_CONTROL) & 0x8000);
  Press({VK_RSHIFT}, VK_F8);
  EXPECT_TRUE(PagesBecome({"Keys:F2,F6,"}));
  EXPECT_FALSE(::GetAsyncKeyState(VK_SHIFT) & 0x8000);
  for (WORD key : {VK_LCONTROL, VK_LSHIFT}) {
    KeyUp(key);
  }
}

// Chrome does these once however long their own keys are held.
TEST_F(KeysTest, HeldKeyOpensOneTab) {
  Start(L"[keymapping]\r\nF8=command:34014\r\nF9=Ctrl+T\r\n", {L"One"});
  for (size_t tabs = 2; WORD key : {VK_F8, VK_F9}) {
    for (int i = 0; i < 5; ++i) {
      KeyDown(key);
    }
    KeyUp(key);
    EXPECT_TRUE(WaitUntil([&] { return Pages().size() == tabs; }));
    std::this_thread::sleep_for(1s);
    EXPECT_EQ(Pages().size(), tabs++);
  }
}

TEST_F(KeysTest, KeyMappingWithAltAndShiftKeepsTheInputLanguage) {
  LoadTwoKeyboardLayouts();
  StartWithUrls(
      L"[keymapping]\r\nAlt+Shift+F8=F2\r\nAlt+Shift+F9=command:34014\r\nF7="
      L"Alt+Shift+F6\r\n",
      {KeyLogPage()});
  Click(PagePoint());
  const HKL layout = KeyboardLayout();
  Press({VK_MENU, VK_SHIFT}, VK_F8);
  EXPECT_TRUE(PagesBecome({"Keys:F2,"}));
  EXPECT_EQ(KeyboardLayout(), layout) << "to a key";
  Press(VK_F7);
  EXPECT_TRUE(PagesBecome({"Keys:F2,F6,"}));
  EXPECT_EQ(KeyboardLayout(), layout) << "from a key";
  Press({VK_MENU, VK_SHIFT}, VK_F9);
  EXPECT_TRUE(WaitUntil([&] { return Pages().size() == 2; }));
  EXPECT_EQ(KeyboardLayout(), layout) << "to a command";
}

// Trial: what a mapping does when Chrome stalls while the keys go up.
class StallTest : public KeysTest {
 protected:
  using Suspend = LONG(NTAPI*)(HANDLE);
  static Suspend Nt(const char* name) {
    return reinterpret_cast<Suspend>(
        ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), name));
  }
  size_t Count(std::string_view what) {
    const std::string title = Pages().front();
    size_t n = 0;
    for (size_t at = 0; (at = title.find(what, at)) != std::string::npos;
         at += what.size()) {
      ++n;
    }
    return n;
  }
  void Run(const char* name, std::vector<WORD> modifiers, WORD vk, int taps) {
    LoadTwoKeyboardLayouts();
    StartWithUrls(L"[keymapping]\r\nAlt+Shift+F8=F2\r\nAlt+F9=F2\r\nCtrl+Q=F2\r\n",
                  {KeyLogPage()});
    Click(PagePoint());
    const HKL layout = KeyboardLayout();
    const HANDLE process =
        ::OpenProcess(PROCESS_SUSPEND_RESUME | SYNCHRONIZE, FALSE, pid_);
    ASSERT_TRUE(process);
    for (int stall : {-1, 0, 30, 60, 80, 100, 110, 120, 130, 140, 150, 160, 180, 200, 250}) {
      int lost = 0, switched = 0, stuck = 0, focus = 0;
      constexpr int kRounds = 4;
      for (int round = 0; round < kRounds; ++round) {
        const size_t before = Count("F2,");
        const size_t letters = Count("a,");
        for (WORD key : modifiers) {
          KeyDown(key);
        }
        std::thread resume;
        if (stall >= 0) {
          Nt("NtSuspendProcess")(process);
          resume = std::thread([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(stall + round * 3));
            Nt("NtResumeProcess")(process);
          });
        }
        for (int i = 0; i < taps; ++i) {
          Press(vk);
        }
        for (auto it = modifiers.rbegin(); it != modifiers.rend(); ++it) {
          KeyUp(*it);
        }
        if (resume.joinable()) {
          resume.join();
        }
        std::this_thread::sleep_for(400ms);
        lost += Count("F2,") - before != static_cast<size_t>(taps);
        bool down = false;
        for (WORD key : {VK_LMENU, VK_LSHIFT, VK_LCONTROL}) {
          if (::GetAsyncKeyState(key) & 0x8000) {
            down = true;
            KeyUp(key);
          }
        }
        stuck += down;
        if (KeyboardLayout() != layout) {
          ++switched;
          UseKeyboardLayout(L"00000409");
        }
        Press('A');
        std::this_thread::sleep_for(150ms);
        if (Count("a,") == letters) {
          ++focus;
          Press(VK_ESCAPE);
          Click(PagePoint());
          std::this_thread::sleep_for(150ms);
        }
      }
      std::cout << std::format(
                       "STALL {} {} ms: lost {} stuck {} switched {} focus {} of {}",
                       name, stall, lost, stuck, switched, focus, kRounds)
                << std::endl;
    }
    ::CloseHandle(process);
  }
};
TEST_F(StallTest, AltShift) { Run("Alt+Shift+F8", {VK_MENU, VK_SHIFT}, VK_F8, 1); }
TEST_F(StallTest, Alt) { Run("Alt+F9", {VK_MENU}, VK_F9, 1); }
TEST_F(StallTest, CtrlTwice) { Run("Ctrl+Q,Q", {VK_CONTROL}, 'Q', 2); }

TEST_F(KeysTest, BossKeyHidesAndShowsChrome) {
  Start(L"boss_key=Ctrl+Alt+Shift+F12\r\n", {L"One"});
  Press({VK_CONTROL, VK_MENU, VK_SHIFT}, VK_F12);
  EXPECT_TRUE(WaitUntil([&] { return !::IsWindowVisible(window_); }));
  Press({VK_CONTROL, VK_MENU, VK_SHIFT}, VK_F12);
  EXPECT_TRUE(WaitUntil([&] { return ::IsWindowVisible(window_); }));
}

// The spaces once hid every part of a hotkey but those without one.
TEST_F(KeysTest, HotkeysCanHaveSpaces) {
  Start(L"boss_key=Ctrl + Alt+ F12\r\n", {L"One"});
  Press({VK_CONTROL, VK_MENU}, VK_F12);
  EXPECT_TRUE(WaitUntil([&] { return !::IsWindowVisible(window_); }));
  Press({VK_CONTROL, VK_MENU}, VK_F12);
  EXPECT_TRUE(WaitUntil([&] { return ::IsWindowVisible(window_); }));
}

TEST_F(KeysTest, MisspelledHotkeyTakesNoKey) {
  Start(L"boss_key=Strg+F9\r\n[keymapping]\r\nControll+F8=command:34014\r\n",
        {L"One"});
  Press(VK_F9);
  Press(VK_F8);
  EXPECT_TRUE(PagesStay({"One"}));
  EXPECT_TRUE(::IsWindowVisible(window_));
}

// Regression: #203
TEST_F(KeysTest, BossKeyMutesChromeOnlyWhileHidden) {
  StartWithUrls(L"boss_key=F9\r\n", {SoundPage()}, kAllowSound);
  if (!MutedSounds(*chrome_)) {
    GTEST_SKIP() << "This computer has no sound device.";
  }
  using Muted = std::vector<bool>;
  ASSERT_TRUE(WaitUntil([&] { return MutedSounds(*chrome_) == Muted{false}; }));
  Press(VK_F9);
  EXPECT_TRUE(WaitUntil([&] { return MutedSounds(*chrome_) == Muted{true}; }));
  Press(VK_F9);
  EXPECT_TRUE(WaitUntil([&] { return MutedSounds(*chrome_) == Muted{false}; }));
}

TEST_F(KeysTest, BossKeyKeepsAMutedChromeMuted) {
  StartWithUrls(L"boss_key=F9\r\n", {SoundPage()}, kAllowSound);
  if (!MutedSounds(*chrome_)) {
    GTEST_SKIP() << "This computer has no sound device.";
  }
  using Muted = std::vector<bool>;
  ASSERT_TRUE(WaitUntil([&] { return MutedSounds(*chrome_) == Muted{false}; }));
  // As a person does in the volume mixer.
  ASSERT_EQ(Sounds(*chrome_)->front()->SetMute(TRUE, nullptr), S_OK);
  Press(VK_F9);
  ASSERT_TRUE(WaitUntil([&] { return !::IsWindowVisible(window_); }));
  Press(VK_F9);
  ASSERT_TRUE(WaitUntil([&] { return ::IsWindowVisible(window_); }));
  std::this_thread::sleep_for(1s);
  EXPECT_EQ(MutedSounds(*chrome_), Muted{true});
}

TEST_F(KeysTest, BossKeyLeavesTheSoundOfAnotherChromeOn) {
  TestChrome other(L"AnotherChrome");
  ASSERT_EQ(other.Install(), "");
  other.WriteIni();
  other.Launch(std::wstring(kAllowSound) + L" " + SoundPage());
  if (!MutedSounds(other)) {
    GTEST_SKIP() << "This computer has no sound device.";
  }
  using Muted = std::vector<bool>;
  ASSERT_TRUE(WaitUntil([&] { return MutedSounds(other) == Muted{false}; }));
  StartWithUrls(L"boss_key=F9\r\n", {SoundPage()}, kAllowSound);
  ASSERT_TRUE(WaitUntil([&] { return MutedSounds(*chrome_) == Muted{false}; }));
  Press(VK_F9);
  EXPECT_TRUE(WaitUntil([&] { return MutedSounds(*chrome_) == Muted{true}; }));
  EXPECT_EQ(MutedSounds(other), Muted{false});
  Press(VK_F9);
  EXPECT_TRUE(other.Quit());
}

// A picture-in-picture video is such a window.
TEST_F(KeysTest, BossKeyKeepsAWindowOnTop) {
  Start(L"boss_key=F9\r\n", {L"One"});
  ::SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
  Press(VK_F9);
  ASSERT_TRUE(WaitUntil([&] { return !::IsWindowVisible(window_); }));
  Press(VK_F9);
  ASSERT_TRUE(WaitUntil([&] { return ::GetForegroundWindow() == window_; }));
  std::this_thread::sleep_for(500ms);
  EXPECT_TRUE(::GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_TOPMOST);
}

TEST_F(KeysTest, KeyRunsACommand) {
  Start(L"[keymapping]\r\nF8=command:34014\r\n", {L"One"});
  Press(VK_F8);
  EXPECT_TRUE(WaitUntil([&] { return Pages().size() == 2; }));
}

// Chrome++ starts the translation with an arrow key, which once went to the
// page.
TEST_F(KeysTest, TranslateKeyLeavesThePageAlone) {
  Start(L"translate_key=F7\r\n", {L"One"});
  // The translation changes the title.
  const std::string page = devtools_->OpenTab(Narrow(
      Page(L"Keys",
           L"<script>pressed='';addEventListener('keydown', e => pressed += "
           L"e.key + ',')</script>")));
  ASSERT_TRUE(PagesBecome({"Keys", "One"}));
  Click(PagePoint());
  Press(VK_F7);
  std::this_thread::sleep_for(3s);
  EXPECT_EQ(devtools_->Evaluate(page, "pressed"), "");
}

// Regression: #161
TEST_F(KeysTest, TranslateKeyStaysFreeForOtherPrograms) {
  Start(L"translate_key=F7\r\nboss_key=F9\r\n", {L"One"});
  // The boss key works while another program is in front, so it does take F9.
  ASSERT_TRUE(WaitUntil([&] {
    if (::RegisterHotKey(nullptr, 1, 0, VK_F9)) {
      ::UnregisterHotKey(nullptr, 1);
      return false;
    }
    return true;
  }));
  EXPECT_TRUE(::RegisterHotKey(nullptr, 1, 0, VK_F7));
  ::UnregisterHotKey(nullptr, 1);
}

}  // namespace
