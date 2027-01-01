#include <windows.h>

#include <algorithm>
#include <chrono>
#include <format>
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

// `tabs::kTabStripUnification` in chrome/browser/ui/tabs/features.cc
constexpr wchar_t kNewTabStrip[] =
    L"--enable-features=TabStripUnification,IPH_TabScrollButtonFeature";

class TabsTest : public InteractiveTest {
 protected:
  // Whether a New Tab page took the place of the tab `title`, and stays.
  bool IsReplaced(const std::string& title) {
    const auto replaced = [&] {
      const Titles pages = Pages();
      return pages.size() == 1 && pages.front() != title;
    };
    if (!WaitUntil(replaced)) {
      return false;
    }
    std::this_thread::sleep_for(1s);
    return replaced();
  }

  // Whether quick clicks at `point` close every tab but the last one, `title`,
  // which is replaced. Not a fixed number of clicks: Chrome can ignore those on
  // a tab that is closing, and a CI runner once took 2 s to close one.
  bool QuickClicksReplace(const std::string& title,
                          POINT point,
                          Button button) {
    WaitUntil([&] {
      for (int i = 0; i < 10; ++i) {
        Click(point, button);
      }
      const Titles pages = Pages();
      return pages.empty() || (pages.size() == 1 && pages.front() != title);
    });
    return IsReplaced(title);
  }

  // Starts Chrome with a tab `Other` and a selected one, `Stay`, whose page
  // asks before it closes.
  void StartWithAPageThatAsks() {
    Start(L"", {L"Other"});
    stay_ = devtools_->OpenTab(Narrow(
        Page(L"Stay",
             L"<script>onbeforeunload = e => e.preventDefault()</script>")));
    ASSERT_TRUE(PagesBecome({"Other", "Stay"}));
    // Chrome asks only for a page that the person has used.
    Click(PagePoint());
    ASSERT_TRUE(WaitUntil([&] {
      return devtools_->Evaluate(
                 stay_, "String(navigator.userActivation.hasBeenActive)") ==
             "true";
    }));
  }

  // Else Chrome asks again when the test closes it.
  void StopAsking() {
    devtools_->Evaluate(stay_, "String(onbeforeunload = null)");
  }

  // The buttons with which a page asks whether to leave it, left to right.
  std::vector<RECT> LeaveOrCancel() const {
    for (const HWND window : chrome_->Windows(pid_)) {
      std::vector<RECT> buttons = ui_.FindByClass(window, L"MdTextButton");
      if (!buttons.empty()) {
        return buttons;
      }
    }
    return {};
  }

  // Whether a page asks that before the time is up.
  bool Asks() const {
    return WaitUntil([&] { return !LeaveOrCancel().empty(); });
  }
  bool StopsAsking() const {
    return WaitUntil([&] { return LeaveOrCancel().empty(); });
  }

 private:
  std::string stay_;
};

// Regression: #199
TEST_F(TabsTest, DoubleClickClosesATab) {
  Start(L"", {L"One", L"Two", L"Three"});
  DoubleClick(TabPoint(L"Two"));
  EXPECT_TRUE(PagesBecome({"One", "Three"}));
}

// Regression: #280
TEST_F(TabsTest, DoubleClickCloseLeavesTheNextCaptionClickAlone) {
  Start(L"", {L"One", L"Two", L"Three"});
  DoubleClick(TabPoint(L"Two"));
  ASSERT_TRUE(PagesBecome({"One", "Three"}));
  // Minimize, restore and close, left to right.
  const std::vector<RECT> buttons =
      ui_.FindByClass(window_, L"WindowsCaptionButton");
  ASSERT_EQ(buttons.size(), 3u);
  ASSERT_TRUE(::IsZoomed(window_));
  Click(Center(buttons[1]));
  EXPECT_TRUE(WaitUntil([&] { return !::IsZoomed(window_); }));
}

// Regression: #228
TEST_F(TabsTest, DoubleClickClosesOnlyThatTab) {
  Start(L"", {L"One", L"Two"});
  DoubleClick(TabPoint(L"One"));
  ASSERT_TRUE(PagesBecome({"Two"}));
  EXPECT_TRUE(PagesStay({"Two"}));
}

// Regression: #69
TEST_F(TabsTest, RightClickClosesOnlyThatTab) {
  Start(L"[tabs]\r\nright_click_close=1\r\n", {L"One", L"Two"});
  Click(TabPoint(L"Two"), Button::kRight);
  EXPECT_TRUE(PagesBecome({"One"}));
  EXPECT_TRUE(PagesStay({"One"}));
  EXPECT_FALSE(ui_.MenuOpen(pid_, window_));
}

// Regression: #21
// Regression: #198
TEST_F(TabsTest, RightClickClosesATabAfterAWheelSwitch) {
  Start(L"[tabs]\r\nright_click_close=1\r\n", {L"One", L"Two", L"Three"});
  Wheel(TabPoint(L"Three"), 1);
  ASSERT_TRUE(SelectedBecomes(L"Two"));
  Click(TabPoint(L"One"), Button::kRight);
  EXPECT_TRUE(PagesBecome({"Three", "Two"}));
}

// Regression: #250
// Chrome 162 passes this without the fix too, so it only guards against the
// bug coming back.
TEST_F(TabsTest, RightClickClosesATabWithDevToolsOpen) {
  Start(L"[tabs]\r\nright_click_close=1\r\n", {L"One", L"Two", L"Three"});
  Press(VK_F12);
  ASSERT_TRUE(WaitUntil([&] {
    return devtools_->Call("Target.getTargets")
        .contains(R"("url":"devtools://)");
  }));
  std::this_thread::sleep_for(1s);
  Click(TabPoint(L"Two"), Button::kRight);
  EXPECT_TRUE(PagesBecome({"One", "Three"}));
}

// The second click of a fast pair is a double-click to Windows, and the tabs
// have moved the next close button under it.
// Regression: 085aca9 fix: quick clicking on close button triggers double-click
// close command
TEST_F(TabsTest, QuickClicksOnCloseButtonsCloseThoseTabs) {
  // The next button is under the cursor only once the tabs have moved.
  SetAnimations(false);
  Start(L"", {L"One", L"Two", L"Three", L"Four"});
  const POINT button = CloseButtonPoint(L"One");
  Click(button);
  // The new strip moves them in the next frame.
  std::this_thread::sleep_for(200ms);
  Click(button);
  EXPECT_TRUE(PagesBecome({"Four", "Three"}));
}

TEST_F(TabsTest, WheelSwitchesTabs) {
  Start(L"", {L"One", L"Two", L"Three"});
  Wheel(TabPoint(L"Two"), 1);
  EXPECT_TRUE(SelectedBecomes(L"Two"));
  // One turn of the wheel gets one switch, so the next waits for it to rest.
  std::this_thread::sleep_for(700ms);
  Wheel(TabPoint(L"Two"), -1);
  EXPECT_TRUE(SelectedBecomes(L"Three"));
}

// Smooth wheels and touchpads turn in small steps. Each once switched a tab.
TEST_F(TabsTest, WheelSwitchesATabPerNotch) {
  Start(L"", {L"One", L"Two", L"Three", L"Four", L"Five"});
  const POINT tab = TabPoint(L"Two");
  for (int i = 0; i < 8; ++i) {
    TurnWheel(tab, WHEEL_DELTA / 4);
  }
  EXPECT_TRUE(SelectedBecomes(L"Three"));
  std::this_thread::sleep_for(500ms);
  EXPECT_TRUE(Selected().starts_with(L"Three"));
  // What is left of a notch doesn't count towards a later turn.
  TurnWheel(tab, WHEEL_DELTA * 3 / 4);
  std::this_thread::sleep_for(1500ms);
  TurnWheel(tab, WHEEL_DELTA / 4);
  std::this_thread::sleep_for(500ms);
  EXPECT_TRUE(Selected().starts_with(L"Three"));
}

// Chrome++ once sent the switch to the window in front, whoever's it was.
TEST_F(TabsTest, WheelSwitchesTabsBehindAnotherWindow) {
  Start(L"", {L"One", L"Two", L"Three"});
  const POINT tab = TabPoint(L"Two");
  Press({VK_CONTROL}, 'N');
  HWND second = nullptr;
  ASSERT_TRUE(WaitUntil([&] {
    second = ::GetForegroundWindow();
    DWORD pid = 0;
    ::GetWindowThreadProcessId(second, &pid);
    return pid == pid_ && second != window_ && ui_.Tabs(second).size() == 1;
  }));
  RECT rect;
  ::GetWindowRect(window_, &rect);
  ::ShowWindow(second, SW_RESTORE);
  ::SetWindowPos(second, nullptr, rect.left + 100, tab.y + 200, 600, 400,
                 SWP_NOZORDER);
  ASSERT_TRUE(WaitUntil([&] {
    return ::GetAncestor(::WindowFromPoint(tab), GA_ROOT) == window_ &&
           ::GetForegroundWindow() == second;
  }));
  Wheel(tab, 1);
  EXPECT_TRUE(SelectedBecomes(L"Two"));

  // Chrome++ remembers where the tabs of each window are.
  const auto selected_in_second = [&] {
    const std::vector<Tab> tabs = ui_.Tabs(second);
    return std::ranges::find_if(tabs, &Tab::selected) - tabs.begin();
  };
  Press({VK_CONTROL}, 'T');
  ASSERT_TRUE(WaitUntil([&] { return ui_.Tabs(second).size() == 2; }));
  std::this_thread::sleep_for(1s);
  const POINT other_tab = Center(ui_.Tabs(second).front().rect);
  Wheel(other_tab, 1);
  EXPECT_TRUE(WaitUntil([&] { return selected_in_second() == 0; }));
  Wheel(tab, 1);
  EXPECT_TRUE(SelectedBecomes(L"One"));
  Wheel(other_tab, -1);
  EXPECT_TRUE(WaitUntil([&] { return selected_in_second() == 1; }));
  ::PostMessageW(second, WM_CLOSE, 0, 0);
  ASSERT_TRUE(WaitUntil([&] { return !::IsWindow(second); }));
  Wheel(tab, -1);
  EXPECT_TRUE(SelectedBecomes(L"Two"));
}

// The wheel gesture (holding the right button while turning the wheel) was
// removed: only right-button drags are gestures. The press behaves like a
// plain right click and does not switch tabs.
TEST_F(TabsTest, WheelWithTheRightButtonDoesNotSwitchTabs) {
  Start(L"", {L"One", L"Two", L"Three"});
  const POINT page = PagePoint();
  ButtonDown(page, Button::kRight);
  Wheel(page, 1);
  ButtonUp(page, Button::kRight);
  EXPECT_TRUE(WaitUntil([&] { return ui_.MenuOpen(pid_, window_); }));
  EXPECT_TRUE(Selected().starts_with(L"Three"));
  Press(VK_ESCAPE);
}

TEST_F(TabsTest, PartOfAWheelNotchLeavesTheMenuOfTheRightButton) {
  StartWithUrls(
      L"", {Page(L"One"), Page(L"Two",
                               L"<script>addEventListener('mousedown', () "
                               L"=> document.title = 'Pressed')</script>")});
  const POINT page = PagePoint();
  // On a CI runner, a page now and then gets no mouse events in its first
  // seconds. A right click would open a menu, which takes the next press.
  ASSERT_TRUE(WaitUntil([&] {
    Click(page);
    return WaitUntil([&] { return Selected().starts_with(L"Pressed"); }, 2s);
  }));
  ButtonDown(page, Button::kRight);
  TurnWheel(page, WHEEL_DELTA / 4);
  ButtonUp(page, Button::kRight);
  EXPECT_TRUE(WaitUntil([&] { return ui_.MenuOpen(pid_, window_); }));
}

TEST_F(TabsTest, HoverSelectsATab) {
  Start(L"[tabs]\r\nhover_tab=1\r\nhover_tab_delay=200\r\n", {L"One", L"Two"});
  const POINT one = TabPoint(L"One");
  MoveTo(one);
  MoveTo({one.x + 2, one.y});
  EXPECT_TRUE(SelectedBecomes(L"One"));
}

// Regression: 49aec73 fix: stop `hover_tab` reverting wheel tab switches
TEST_F(TabsTest, HoverDoesNotUndoAWheelSwitch) {
  Start(L"[tabs]\r\nhover_tab=1\r\nhover_tab_delay=200\r\n",
        {L"One", L"Two", L"Three"});
  const POINT three = TabPoint(L"Three");
  Wheel(three, 1);
  ASSERT_TRUE(SelectedBecomes(L"Two"));
  // A turn of the wheel nudges the cursor.
  MoveTo({three.x + 1, three.y});
  std::this_thread::sleep_for(1s);
  EXPECT_TRUE(Selected().starts_with(L"Two"));
}

TEST_F(TabsTest, KeepsTheLastTabOnADoubleClick) {
  Start(L"", {L"Only"});
  DoubleClick(TabPoint(L"Only"));
  EXPECT_TRUE(IsReplaced("Only"));
}

TEST_F(TabsTest, KeepsTheLastTabOnARightClick) {
  Start(L"[tabs]\r\nright_click_close=1\r\n", {L"Only"});
  Click(TabPoint(L"Only"), Button::kRight);
  EXPECT_TRUE(IsReplaced("Only"));
}

TEST_F(TabsTest, KeepsTheLastTabOnAMiddleClick) {
  Start(L"", {L"Only"});
  Click(TabPoint(L"Only"), Button::kMiddle);
  EXPECT_TRUE(IsReplaced("Only"));
}

TEST_F(TabsTest, KeepsTheLastTabOnItsCloseButton) {
  Start(L"", {L"Only"});
  Click(CloseButtonPoint(L"Only"));
  EXPECT_TRUE(IsReplaced("Only"));
}

// A tab that slides out still looks open to Chrome++, so quick gestures on the
// last tabs can close the window.
// Regression: #32
// Regression: #59
TEST_F(TabsTest, KeepsTheLastTabOnQuickCtrlW) {
  Start(L"", {L"Only"});
  for (int i = 0; i < 3; ++i) {
    Press({VK_CONTROL}, 'W');
  }
  EXPECT_TRUE(IsReplaced("Only"));
}

// AltGr+W types å on this layout, and AltGr holds down Ctrl.
TEST_F(TabsTest, AltGrWTypesALetterInTheLastTab) {
  StartWithUrls(L"", {KeyLogPage()});
  UseKeyboardLayout(L"00020409");  // United States-International
  Click(PagePoint());
  Press({VK_RMENU}, 'W');
  EXPECT_TRUE(WaitUntil([&] { return Selected().starts_with(L"Keys:å,"); }));
  EXPECT_TRUE(PagesStay(Pages()));
}

// Chrome++ once took each repeat of the held key for a press, and replaced the
// last tab after Chrome had closed the other one.
TEST_F(TabsTest, HeldCtrlWClosesOneTab) {
  Start(L"", {L"One", L"Two"});
  KeyDown(VK_CONTROL);
  for (int i = 0; i < 10; ++i) {
    KeyDown('W');
  }
  KeyUp('W');
  KeyUp(VK_CONTROL);
  EXPECT_TRUE(PagesBecome({"One"}));
  EXPECT_TRUE(PagesStay({"One"}));
}

// On a CI runner, Windows once lost track of the held key, and marked the next
// repeat as a press.
TEST_F(TabsTest, HeldCtrlWClosesOneTabWhenWindowsForgetsTheKey) {
  Start(L"", {L"One", L"Two"});
  KeyDown(VK_CONTROL);
  KeyDown('W');
  ASSERT_TRUE(PagesBecome({"One"}));
  KeyDown('W');
  const DWORD chrome_thread = ::GetWindowThreadProcessId(window_, nullptr);
  ASSERT_TRUE(::AttachThreadInput(::GetCurrentThreadId(), chrome_thread, true));
  BYTE keys[256];
  EXPECT_TRUE(::GetKeyboardState(keys));
  keys['W'] = 0;
  EXPECT_TRUE(::SetKeyboardState(keys));
  KeyDown('W');
  std::this_thread::sleep_for(500ms);
  ::AttachThreadInput(::GetCurrentThreadId(), chrome_thread, false);
  KeyUp('W');
  KeyUp(VK_CONTROL);
  EXPECT_TRUE(PagesStay({"One"}));
}

// A page that keeps Ctrl+W to itself where Chrome lets it, and counts it in its
// title. A web terminal, for one, deletes a word with each repeat.
std::wstring CtrlWPage() {
  return Page(L"0",
              L"<script>addEventListener('keydown', e => { if (e.key == 'w') { "
              L"e.preventDefault(); document.title = +document.title + 1 } "
              L"})</script>");
}

TEST_F(TabsTest, HeldCtrlWReachesThePageOfAnAppWindow) {
  StartWithUrls(L"", {L"--app=" + CtrlWPage()});
  Click(PagePoint());
  KeyDown(VK_CONTROL);
  // Windows merges repeats that Chrome hasn't read yet, so wait for each.
  for (const char* count : {"1", "2", "3", "4", "5"}) {
    KeyDown('W');
    EXPECT_TRUE(PagesBecome({count}));
  }
  KeyUp('W');
  KeyUp(VK_CONTROL);
}

TEST_F(TabsTest, HeldCtrlWReachesThePageInFullscreen) {
  StartWithUrls(L"", {Page(L"Other"), CtrlWPage()});
  Click(PagePoint());
  Press(VK_F11);
  std::this_thread::sleep_for(2s);
  KeyDown(VK_CONTROL);
  for (const char* count : {"1", "2", "3", "4", "5"}) {
    KeyDown('W');
    EXPECT_TRUE(PagesBecome({count, "Other"}));
  }
  KeyUp('W');
  KeyUp(VK_CONTROL);
}

// The person still holds W when Chrome gets the one of Ctrl+W.
TEST_F(TabsTest, CtrlWMappedFromTheSameLetterClosesTabs) {
  Start(L"[keymapping]\r\nAlt+W=Ctrl+W\r\n", {L"One", L"Two"});
  Press({VK_MENU}, 'W');
  ASSERT_TRUE(PagesBecome({"One"}));
  Press({VK_MENU}, 'W');
  EXPECT_TRUE(IsReplaced("One"));
}

// Chrome closes no tab then, but Chrome++ once took the one under the release
// for closed, and the next Ctrl+W replaced the last tab.
TEST_F(TabsTest, MiddleClickReleasedOnAnotherTabClosesNone) {
  Start(L"", {L"One", L"Two"});
  const POINT one = TabPoint(L"One");
  ButtonDown(TabPoint(L"Two"), Button::kMiddle);
  ButtonUp(one, Button::kMiddle);
  Press({VK_CONTROL}, 'W');
  ASSERT_TRUE(PagesBecome({"One"}));
  EXPECT_TRUE(PagesStay({"One"}));
}

TEST_F(TabsTest, RightClickReleasedOnAnotherTabClosesNone) {
  Start(L"[tabs]\r\nright_click_close=1\r\n", {L"One", L"Two"});
  const POINT one = TabPoint(L"One");
  ButtonDown(TabPoint(L"Two"), Button::kRight);
  ButtonUp(one, Button::kRight);
  Press({VK_CONTROL}, 'W');
  ASSERT_TRUE(PagesBecome({"One"}));
  EXPECT_TRUE(PagesStay({"One"}));
}

// Chrome wants Ctrl+W twice for a pinned tab. Chrome++ once took one that got
// it once for closed, and replaced the last of the others.
TEST_F(TabsTest, MiddleClickFromAPinnedTabThatStayedClosesNone) {
  Start(L"", {L"One", L"Two"});
  Press({VK_CONTROL}, '1');
  ASSERT_TRUE(SelectedBecomes(L"One"));
  Command(kPinTab);
  std::this_thread::sleep_for(1s);
  const POINT one = PinnedTabPoint(L"One");
  const POINT two = PinnedTabPoint(L"Two");
  Press({VK_CONTROL}, 'W');
  Press({VK_CONTROL}, '2');
  ASSERT_TRUE(SelectedBecomes(L"Two"));
  ButtonDown(one, Button::kMiddle);
  ButtonUp(two, Button::kMiddle);
  EXPECT_TRUE(PagesStay({"One", "Two"}));
}

TEST_F(TabsTest, CtrlWClosesTheTabBesideAPinnedOneThatStayed) {
  Start(L"", {L"One", L"Two"});
  Press({VK_CONTROL}, '1');
  ASSERT_TRUE(SelectedBecomes(L"One"));
  Command(kPinTab);
  std::this_thread::sleep_for(1s);
  Press({VK_CONTROL}, 'W');
  Press({VK_CONTROL}, '2');
  ASSERT_TRUE(SelectedBecomes(L"Two"));
  Press({VK_CONTROL}, 'W');
  EXPECT_TRUE(PagesBecome({"One"}));
  EXPECT_TRUE(PagesStay({"One"}));
}

// By this, Chrome++ tells a tab that closes from one that stayed.
TEST_F(TabsTest, AClosingTabStaysSelected) {
  const auto close = [&](std::wstring_view title, const Titles& rest) {
    Press({VK_CONTROL}, 'W');
    EXPECT_TRUE(WaitUntil([&] {
      const bool closed = Pages() == rest;
      const std::optional<Tab> tab = ui_.FindTab(window_, title);
      EXPECT_TRUE(!tab || tab->selected) << Narrow(title);
      return closed && !tab;
    }));
  };
  Start(L"", {L"One", L"Two", L"Three"});
  TabPoint(L"Three");
  close(L"Three", {"One", "Two"});
  Command(kToggleVerticalTabs);
  std::this_thread::sleep_for(1s);
  close(L"Two", {"One"});
}

// The tab under the release is where the pressed one was. Chrome++ once took it
// for closed, and the next Ctrl+W replaced the other two.
TEST_F(TabsTest, MiddleClickWhileTheTabsSlideClosesNone) {
  Start(L"", {L"One", L"Two", L"Three"});
  Press({VK_CONTROL}, '2');
  ASSERT_TRUE(SelectedBecomes(L"Two"));
  const POINT two = TabPoint(L"Two");
  const std::string targets = devtools_->Call("Target.getTargets");
  const size_t id =
      targets.rfind(R"("targetId")", targets.find(R"("title":"One")"));
  ASSERT_NE(id, std::string::npos);
  ButtonDown(two, Button::kMiddle);
  devtools_->Call(
      "Target.closeTarget",
      "{\"targetId\":\"" +
          JsonString(std::string_view(targets).substr(id), "targetId") + "\"}");
  ASSERT_TRUE(PagesBecome({"Three", "Two"}));
  ASSERT_TRUE(WaitUntil([&] {
    const std::optional<Tab> three = ui_.FindTab(window_, L"Three");
    return three && ::PtInRect(&three->rect, two);
  }));
  ButtonUp(two, Button::kMiddle);
  Press({VK_CONTROL}, 'W');
  ASSERT_TRUE(PagesBecome({"Three"}));
  EXPECT_TRUE(PagesStay({"Three"}));
}

TEST_F(TabsTest, KeepsTheLastTabOnQuickMiddleClicks) {
  Start(L"", {L"One", L"Two", L"Three"});
  EXPECT_TRUE(QuickClicksReplace("Three", TabPoint(L"One"), Button::kMiddle));
}

// Chrome closes the tab that slides under the cursor between a press on a
// closing tab and its release.
TEST_F(TabsTest, KeepsTheLastTabThatSlidesUnderAMiddleClick) {
  Start(L"", {L"One", L"Two"});
  POINT point = TabPoint(L"One");
  const std::optional<Tab> one = ui_.FindTab(window_, L"One");
  ASSERT_TRUE(one);
  // The far side of the tab, which it soon shrinks away from.
  point.x += (one->rect.right - one->rect.left) / 5;
  MiddleClickAndHold(point);
  ButtonUp(point, Button::kMiddle);
  // On a slow computer the first tab is gone before the release, which then
  // closes nothing.
  EXPECT_TRUE(WaitUntil([&] { return Pages().size() == 1; }));
  std::this_thread::sleep_for(1s);
  EXPECT_EQ(Pages().size(), 1u);
}

TEST_F(TabsTest, KeepsTheLastTabOnQuickRightClicks) {
  Start(L"[tabs]\r\nright_click_close=1\r\n", {L"One", L"Two", L"Three"});
  EXPECT_TRUE(QuickClicksReplace("Three", TabPoint(L"One"), Button::kRight));
}

// A vertical tab that is closing ignores clicks. One of the old horizontal
// strip passes them on to the next tab.
TEST_F(TabsTest, KeepsTheLastVerticalTabOnQuickRightClicks) {
  Start(L"[tabs]\r\nright_click_close=1\r\n", {L"One", L"Two", L"Three"});
  Command(kToggleVerticalTabs);
  std::this_thread::sleep_for(1s);
  EXPECT_TRUE(QuickClicksReplace("Three", TabPoint(L"One"), Button::kRight));
}

TEST_F(TabsTest, KeepsTheLastTabOfTheNewStripOnQuickRightClicks) {
  StartWithUrls(L"[tabs]\r\nright_click_close=1\r\n",
                {Page(L"One"), Page(L"Two"), Page(L"Three")}, kNewTabStrip);
  EXPECT_TRUE(QuickClicksReplace("Three", TabPoint(L"One"), Button::kRight));
}

TEST_F(TabsTest, KeepsTheLastTabOnQuickClicksOnCloseButtons) {
  Start(L"", {L"One", L"Two"});
  DoubleClick(CloseButtonPoint(L"One"));
  // The second click lands on the button of the tab that slides out, which
  // closes the next tab, or beside it when Chrome has drawn a frame since.
  EXPECT_TRUE(IsReplaced("One"));
}

// Chrome++ once took the second of two quick presses for one on the last tab
// and closed the third tab too.
TEST_F(TabsTest, QuickCtrlWClosesATabEach) {
  SetAnimations(false);
  Start(L"", {L"One", L"Two", L"Three"});
  Press({VK_CONTROL}, 'W');
  Press({VK_CONTROL}, 'W');
  EXPECT_TRUE(PagesBecome({"One"}));
  EXPECT_TRUE(PagesStay({"One"}));
}

TEST_F(TabsTest, CtrlWOnATabThatStayedKeepsTheOthers) {
  ASSERT_NO_FATAL_FAILURE(StartWithAPageThatAsks());
  for (int i = 0; i < 2; ++i) {
    Press({VK_CONTROL}, 'W');
    ASSERT_TRUE(Asks());
    Press(VK_ESCAPE);
    ASSERT_TRUE(StopsAsking());
  }
  EXPECT_TRUE(PagesStay({"Other", "Stay"}));
  Press({VK_CONTROL}, 'W');
  ASSERT_TRUE(Asks());
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"Other"}));
}

// A background tab whose page asked the person to stay once passed for closed
// for 2 s, and Chrome++ replaced the other one as the last tab. On a slow
// computer these take longer than that, and pass without the fix too.
TEST_F(TabsTest, MiddleClickFromABackgroundTabThatStayedClosesNone) {
  ASSERT_NO_FATAL_FAILURE(StartWithAPageThatAsks());
  const POINT stay = TabPoint(L"Stay");
  const POINT other = TabPoint(L"Other");
  Press({VK_CONTROL}, '1');
  ASSERT_TRUE(SelectedBecomes(L"Other"));
  Click(stay, Button::kMiddle);
  ASSERT_TRUE(Asks());
  Press(VK_ESCAPE);
  ASSERT_TRUE(StopsAsking());
  Press({VK_CONTROL}, '1');
  ASSERT_TRUE(SelectedBecomes(L"Other"));
  ButtonDown(stay, Button::kMiddle);
  ButtonUp(other, Button::kMiddle);
  EXPECT_TRUE(PagesStay({"Other", "Stay"}));
  EXPECT_TRUE(LeaveOrCancel().empty());
  StopAsking();
}

TEST_F(TabsTest, CtrlWClosesTheTabBesideABackgroundOneThatStayed) {
  ASSERT_NO_FATAL_FAILURE(StartWithAPageThatAsks());
  const POINT stay = TabPoint(L"Stay");
  Press({VK_CONTROL}, '1');
  ASSERT_TRUE(SelectedBecomes(L"Other"));
  Click(stay, Button::kMiddle);
  ASSERT_TRUE(Asks());
  // A new dialog ignores clicks for so long (`InputEventActivationProtector`
  // in ui/views/input_event_activation_protector.cc).
  std::this_thread::sleep_for(
      std::chrono::milliseconds(::GetDoubleClickTime() + 100));
  Click(Center(LeaveOrCancel().back()));
  ASSERT_TRUE(StopsAsking());
  Press({VK_CONTROL}, '1');
  ASSERT_TRUE(SelectedBecomes(L"Other"));
  Press({VK_CONTROL}, 'W');
  EXPECT_TRUE(PagesBecome({"Stay"}));
  EXPECT_TRUE(PagesStay({"Stay"}));
  EXPECT_TRUE(LeaveOrCancel().empty());
  StopAsking();
}

// Regression: d96ffd0 fix: directly return false for 'IsNeedKeep' when
// 'keep_last_tab=0'
TEST_F(TabsTest, ClosesTheLastTabWithKeepLastTabOff) {
  Start(L"[tabs]\r\nkeep_last_tab=0\r\n", {L"Only"});
  Press({VK_CONTROL}, 'W');
  EXPECT_TRUE(WaitUntil([&] { return chrome_->Browsers().empty(); }));
}

// Regression: 3b1a555 fix: prevent new tab creation when a tab group is
// collapsed
// Regression: 8c7c34a fix: count tabs in collapsed groups via trusted raw-view
// scan
TEST_F(TabsTest, TabsInACollapsedGroupCount) {
  Start(L"", {L"Visible", L"Grouped"});
  Command(kGroupTab);
  // The new group asks for its name in a bubble that takes the keyboard.
  const auto in_front = [&] { return ::GetForegroundWindow() == window_; };
  ASSERT_TRUE(WaitUntil([&] { return !in_front(); }));
  ASSERT_TRUE(WaitUntil([&] {
    Press(VK_ESCAPE);
    return WaitUntil(in_front, 2s);
  }));
  // Until Chrome has laid out the group, its header is elsewhere.
  TabPoint(L"Grouped");
  std::vector<RECT> headers = ui_.FindByClass(window_, L"TabGroupHeader");
  if (headers.empty()) {
    headers = ui_.FindByClass(window_, L"TabGroupHeaderView");
  }
  ASSERT_EQ(headers.size(), 1u);
  Click(Center(headers.front()));
  ASSERT_TRUE(SelectedBecomes(L"Visible"));
  ASSERT_TRUE(WaitUntil([&] { return ui_.Tabs(window_).size() == 1; }));
  DoubleClick(TabPoint(L"Visible"));
  EXPECT_TRUE(PagesBecome({"Grouped"}));
}

// Regression: #216
TEST_F(TabsTest, MuteButtonKeepsTheLastTab) {
  StartWithUrls(L"", {SoundPage()}, kAllowSound);
  std::vector<RECT> buttons;
  ASSERT_TRUE(WaitUntil([&] {
    buttons = ui_.FindByClass(window_, L"AlertIndicatorButton");
    return buttons.size() == 1;
  }));
  Click(Center(buttons.front()));
  EXPECT_TRUE(PagesStay({"Sound"}));
}

// Regression: cc055d3 fix: invalidate tab UI cache on layout toggle
// Regression: 58d19d2 fix: fix `wheel_tab` on vertical tabs
// Regression: #220
// Regression: #275
TEST_F(TabsTest, GesturesFollowTheTabsToTheSideAndBack) {
  Start(L"[tabs]\r\nright_click_close=1\r\n",
        {L"One", L"Two", L"Three", L"Four", L"Five"});
  DoubleClick(TabPoint(L"One"));
  ASSERT_TRUE(PagesBecome({"Five", "Four", "Three", "Two"}));

  const auto vertical = [&] {
    const std::optional<Tab> two = ui_.FindTab(window_, L"Two");
    const std::optional<Tab> three = ui_.FindTab(window_, L"Three");
    return two && three && two->rect.left == three->rect.left &&
           two->rect.top != three->rect.top;
  };
  Command(kToggleVerticalTabs);
  ASSERT_TRUE(WaitUntil(vertical));
  std::this_thread::sleep_for(1s);
  Wheel(TabPoint(L"Five"), -1);
  EXPECT_TRUE(SelectedBecomes(L"Three"));
  DoubleClick(TabPoint(L"Two"));
  EXPECT_TRUE(PagesBecome({"Five", "Four", "Three"}));
  Click(TabPoint(L"Three"), Button::kRight);
  EXPECT_TRUE(PagesBecome({"Five", "Four"}));

  Command(kToggleVerticalTabs);
  ASSERT_TRUE(
      WaitUntil([&] { return !vertical() && ui_.Tabs(window_).size() == 2; }));
  std::this_thread::sleep_for(1s);
  DoubleClick(TabPoint(L"Four"));
  EXPECT_TRUE(PagesBecome({"Five"}));
}

TEST_F(TabsTest, GesturesWorkInTheNewStrip) {
  StartWithUrls(L"[tabs]\r\nright_click_close=1\r\n",
                {Page(L"One"), Page(L"Two"), Page(L"Three"), Page(L"Four")},
                kNewTabStrip);
  ASSERT_EQ(ui_.FindByClass(window_, L"HorizontalTabStripRegionViewNew").size(),
            1u);
  Wheel(TabPoint(L"One"), 1);
  EXPECT_TRUE(SelectedBecomes(L"Three"));
  DoubleClick(TabPoint(L"Two"));
  EXPECT_TRUE(PagesBecome({"Four", "One", "Three"}));
  Click(TabPoint(L"One"), Button::kRight);
  EXPECT_TRUE(PagesBecome({"Four", "Three"}));
  Press({VK_CONTROL}, 'W');
  ASSERT_TRUE(PagesBecome({"Four"}));
  Press({VK_CONTROL}, 'W');
  EXPECT_TRUE(IsReplaced("Four"));
}

// To UI Automation, a tab scrolled out of the new strip is under the button.
TEST_F(TabsTest, RightClickOnTheNewTabButtonOpensItsMenu) {
  std::vector<std::wstring> urls;
  for (int i = 0; i < 30; ++i) {
    urls.push_back(Page(std::format(L"Tab{:02}", i)));
  }
  StartWithUrls(L"[tabs]\r\nright_click_close=1\r\n", urls, kNewTabStrip);
  ::ShowWindow(window_, SW_RESTORE);
  ::SetWindowPos(window_, nullptr, 0, 0, 600, 600, SWP_NOZORDER);
  Press({VK_CONTROL}, '1');
  ASSERT_TRUE(SelectedBecomes(L"Tab00"));
  std::this_thread::sleep_for(1s);
  const std::vector<RECT> buttons = ui_.FindByClass(window_, L"NewTabButton");
  ASSERT_EQ(buttons.size(), 1u);
  const POINT button = Center(buttons.front());
  ASSERT_TRUE(std::ranges::any_of(ui_.Tabs(window_), [&](const Tab& tab) {
    return ::PtInRect(&tab.rect, button);
  }));
  Click(button, Button::kRight);
  EXPECT_TRUE(WaitUntil([&] { return ui_.MenuOpen(pid_, window_); }));
}

// Chrome++ once didn't see pinned vertical tabs, and Ctrl+W on one closed the
// tab beside it.
TEST_F(TabsTest, PinnedVerticalTabsCount) {
  Start(L"[tabs]\r\nright_click_close=1\r\n", {L"One", L"Two", L"Three"});
  Command(kPinTab);
  Command(kToggleVerticalTabs);
  std::this_thread::sleep_for(1s);
  // The pinned tab is the first.
  Press({VK_CONTROL}, '2');
  ASSERT_TRUE(SelectedBecomes(L"One"));
  Press({VK_CONTROL}, 'W');
  ASSERT_TRUE(PagesBecome({"Three", "Two"}));
  Click(PinnedTabPoint(L"Three"));
  ASSERT_TRUE(SelectedBecomes(L"Three"));
  // Chrome wants the keys twice for a pinned tab.
  Press({VK_CONTROL}, 'W');
  EXPECT_TRUE(PagesStay({"Three", "Two"}));
  Click(PinnedTabPoint(L"Three"), Button::kRight);
  EXPECT_TRUE(PagesBecome({"Two"}));
}

// Regression: #157
// Regression: #187
// Regression: 499809b fix: fix cold tab UI lookup while find-in-page bar is
// open
TEST_F(TabsTest, FindBarKeepsTabGestures) {
  Start(L"[tabs]\r\nright_click_close=1\r\n", {L"One", L"Two", L"Three"});
  // UI Automation sees no tabs while the find bar has focus, and the find bar
  // doesn't move them.
  const POINT one = TabPoint(L"One");
  const POINT two = TabPoint(L"Two");
  const std::optional<RECT> find = OpenFindBar(L"Three");
  ASSERT_TRUE(find);
  // Selecting the text in the find bar is not a tab gesture.
  DoubleClick(Center(*find));
  EXPECT_TRUE(PagesStay({"One", "Three", "Two"}));
  DoubleClick(two);
  EXPECT_TRUE(PagesBecome({"One", "Three"}));
  Click(one, Button::kRight);
  EXPECT_TRUE(PagesBecome({"Three"}));
  // Chrome++ first looked for the tabs with the find bar open.
  EXPECT_TRUE(chrome_->DebugLog().contains("found with the find bar open"));
}

}  // namespace
