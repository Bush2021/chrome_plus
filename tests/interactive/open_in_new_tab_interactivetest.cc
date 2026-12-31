#include <windows.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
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

using AddressBarTest = InteractiveTest;

class BookmarksTest : public InteractiveTest {
 protected:
  void SetUp() override {
    InteractiveTest::SetUp();
    if (IsSkipped() || HasFatalFailure()) {
      return;
    }
    const std::filesystem::path profile = chrome_->data() / L"Default";
    std::filesystem::create_directories(profile);
    std::ofstream(profile / L"Bookmarks") << R"json({"roots":{
      "bookmark_bar":{"id":"1","name":"","type":"folder","children":[
        {"id":"4","name":"Mark","type":"url",
         "url":"data:text/html,<title>Marked</title>Marked"},
        {"id":"5","name":"Spot","type":"url",
         "url":"data:text/html,<title>Spotted</title>Spotted"},
        {"id":"6","name":"Script","type":"url",
         "url":"javascript:void(document.title='Scripted')"},
        {"id":"7","name":"Folder","type":"folder","children":[
          {"id":"8","name":"Inside","type":"url",
           "url":"data:text/html,<title>In</title>In"},
          {"id":"9","name":"Beside","type":"url",
           "url":"data:text/html,<title>By</title>By"}]},
        {"id":"10","name":"Below the suggestions","type":"url",
         "url":"data:text/html,<title>Below</title>Below"}]},
      "other":{"id":"2","name":"","type":"folder","children":[]},
      "synced":{"id":"3","name":"","type":"folder","children":[]}},
      "version":1})json";
  }

  // Shows the bookmark bar and returns where `name` is on it.
  std::optional<RECT> ShowBookmark(std::wstring_view name = L"Mark") const {
    Press({VK_CONTROL, VK_SHIFT}, 'B');
    return WaitFor(UIA_ButtonControlTypeId, name);
  }

  static constexpr wchar_t kNewTab[] = L"[tabs]\r\nopen_bookmark_new_tab=1\r\n";
};

TEST_F(AddressBarTest, OpensInANewTab) {
  Start(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"One"});
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"One", "Typed"}));
  EXPECT_TRUE(SelectedBecomes(L"Typed"));
}

TEST_F(AddressBarTest, OpensInABackgroundTab) {
  LoadTwoKeyboardLayouts();
  Start(L"[tabs]\r\nopen_url_new_tab=2\r\n", {L"One"});
  const HKL layout = KeyboardLayout();
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"One", "Typed"}));
  EXPECT_TRUE(Selected().starts_with(L"One"));
  // Chrome++ once let go of Shift and Alt before Enter, which switched the
  // input language.
  EXPECT_EQ(KeyboardLayout(), layout);
}

// Chrome++ once turned Shift+Enter into Shift+Alt+Enter, a background tab.
TEST_F(AddressBarTest, ShiftEnterOpensAWindow) {
  Start(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"One"});
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press({VK_SHIFT}, VK_RETURN);
  ASSERT_TRUE(PagesBecome({"One", "Typed"}));
  EXPECT_TRUE(WaitUntil([&] { return ui_.Tabs(window_).size() == 1; }));
}

// With Alt, Chrome doesn't add `www.` and `.com`.
TEST_F(AddressBarTest, CtrlEnterCompletesTheAddress) {
  Start(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"One"});
  TypeAddress(L"example");
  Press({VK_CONTROL}, VK_RETURN);
  EXPECT_TRUE(WaitUntil([&] {
    return devtools_->Call("Target.getTargets")
        .contains("https://www.example.com");
  }));
  // UI Automation can miss the tabs while a page loads.
  EXPECT_TRUE(WaitUntil([&] { return ui_.Tabs(window_).size() == 1; }));
}

// The address bar keeps the keyboard when the tab opens in the background.
TEST_F(AddressBarTest, HeldEnterOpensOneBackgroundTab) {
  Start(L"[tabs]\r\nopen_url_new_tab=2\r\n", {L"One"});
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  KeyDown(VK_RETURN);
  // Windows waits up to a second before a held key repeats, and Chrome can be
  // busy for longer.
  std::this_thread::sleep_for(1500ms);
  for (int i = 0; i < 5; ++i) {
    KeyDown(VK_RETURN);
  }
  KeyUp(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"One", "Typed"}));
  EXPECT_TRUE(PagesStay({"One", "Typed"}));
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"One", "Typed", "Typed"}));
}

// Regression: #20
TEST_F(AddressBarTest, NewTabPageOpensInItsTab) {
  StartWithUrls(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"chrome://newtab/"});
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"Typed"}));
}

// With these the toolbar is a page (chrome/browser/ui/ui_features.cc).
constexpr wchar_t kWebToolbar[] =
    L"--enable-features=InitialWebUI,WebUIReloadButton,WebUIBackForwardButton,"
    L"WebUIHomeButton,WebUISplitTabsButton,WebUILocationBar";

TEST_F(AddressBarTest, OpensInANewTabFromAWebToolbar) {
  StartWithUrls(L"[tabs]\r\nopen_url_new_tab=1\r\n", {Page(L"One")},
                kWebToolbar);
  // Before anything else reads the toolbar. Just started, Chrome can ignore
  // the key.
  EXPECT_TRUE(WaitUntil([&] {
    Press({VK_CONTROL}, 'L');
    std::this_thread::sleep_for(1s);
    Press(VK_RETURN);
    return WaitUntil([&] { return Pages().size() > 1; }, 20s);
  }));
  EXPECT_TRUE(PagesBecome({"One", "One"}));
  ASSERT_FALSE(ui_.FindByClass(window_, L"WebUIToolbarWebView").empty());
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"One", "One", "Typed"}));
  EXPECT_TRUE(SelectedBecomes(L"Typed"));
  // An arrow key moves the focus that UI Automation shows off the text field.
  TypeAddress(L"chrome://");
  std::this_thread::sleep_for(1s);
  Press(VK_DOWN);
  std::this_thread::sleep_for(500ms);
  Press(VK_RETURN);
  EXPECT_TRUE(WaitUntil([&] { return Pages().size() == 4; }));
}

// The toolbar's page still names its text field when asked for its focus.
TEST_F(AddressBarTest, EnterInThePageStaysThereWithAWebToolbar) {
  StartWithUrls(L"[tabs]\r\nopen_url_new_tab=1\r\n",
                {Page(L"Keys",
                      L"<script>addEventListener('keydown', e => "
                      L"document.title = e.key + e.altKey)</script>")},
                kWebToolbar);
  Press({VK_CONTROL}, 'L');
  std::this_thread::sleep_for(1s);
  Click(PagePoint());
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"Enterfalse"}));
}

// Chrome++ once didn't know the New Tab button of vertical tabs, whose name
// tells it the page's.
TEST_F(AddressBarTest, NewTabPageOpensInItsTabWithVerticalTabs) {
  StartWithUrls(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"chrome://newtab/"});
  Command(kToggleVerticalTabs);
  std::this_thread::sleep_for(1s);
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"Typed"}));
}

// In Russian, what Chrome adds to the name of a pinned tab goes around the
// page's title.
TEST_F(AddressBarTest, PinnedNewTabPageOpensInItsTabInRussian) {
  StartWithUrls(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"chrome://newtab/"},
                L"--lang=ru");
  Command(kToggleVerticalTabs);
  Command(kPinTab);
  std::this_thread::sleep_for(1s);
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"Typed"}));
}

class LanguageProbe : public InteractiveTest {
 protected:
  void Check(std::wstring_view lang) {
    StartWithUrls(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"chrome://newtab/"},
                  std::format(L"--lang={}", lang));
    Command(kToggleVerticalTabs);
    Command(kPinTab);
    std::this_thread::sleep_for(1s);
    TypeAddress(L"data:text/html,<title>Typed</title>Typed");
    wchar_t title[512] = {};
    ::GetWindowTextW(window_, title, 512);
    const auto dump = [](std::wstring_view text) {
      std::string out;
      for (wchar_t c : text) {
        out += c < 128 ? std::string(1, static_cast<char>(c))
                       : std::format("\\u{:04x}", static_cast<unsigned>(c));
      }
      return out;
    };
    std::cout << "PROBE window: " << dump(title) << "\nPROBE tab: "
              << dump(Selected()) << '\n';
    Press(VK_RETURN);
    EXPECT_TRUE(PagesBecome({"Typed"}));
  }
};
TEST_F(LanguageProbe, ar) { Check(L"ar"); }
TEST_F(LanguageProbe, he) { Check(L"he"); }
TEST_F(LanguageProbe, es) { Check(L"es"); }
TEST_F(LanguageProbe, lt) { Check(L"lt"); }
TEST_F(LanguageProbe, fa) { Check(L"fa"); }
TEST_F(LanguageProbe, zhCN) { Check(L"zh-CN"); }
TEST_F(LanguageProbe, ta) { Check(L"ta"); }
TEST_F(LanguageProbe, te) { Check(L"te"); }

// Chrome++ once took a page for the New Tab page if its title had these words.
TEST_F(AddressBarTest, OpensInANewTabFromAPageAboutNewTabs) {
  constexpr wchar_t kTitle[] = L"How to Open a New Tab in Chrome";
  Start(L"[tabs]\r\nopen_url_new_tab=1\r\n", {kTitle});
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({Narrow(kTitle), "Typed"}));
  ASSERT_TRUE(SelectedBecomes(L"Typed"));
  Press({VK_CONTROL}, '1');
  ASSERT_TRUE(SelectedBecomes(L"How to"));
  Command(kToggleVerticalTabs);
  std::this_thread::sleep_for(1s);
  TypeAddress(L"data:text/html,<title>Again</title>Again");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"Again", Narrow(kTitle), "Typed"}));
}

TEST_F(AddressBarTest, OpensInANewTabWithTheFindBarOpen) {
  Start(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"One"});
  ASSERT_TRUE(OpenFindBar(L"One"));
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"One", "Typed"}));
}

TEST_F(AddressBarTest, OpensInANewTabWithVerticalTabs) {
  Start(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"One"});
  Command(kToggleVerticalTabs);
  std::this_thread::sleep_for(1s);
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"One", "Typed"}));
}

// Chrome++ remembers where the address bar is.
TEST_F(AddressBarTest, OpensInANewTabAfterTheLayoutChanges) {
  Start(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"One"});
  const auto open = [&](std::wstring_view title) {
    TypeAddress(std::format(L"data:text/html,<title>{0}</title>{0}", title));
    Press(VK_RETURN);
  };
  open(L"Two");
  ASSERT_TRUE(PagesBecome({"One", "Two"}));
  Command(kToggleVerticalTabs);
  std::this_thread::sleep_for(1s);
  open(L"Three");
  ASSERT_TRUE(PagesBecome({"One", "Three", "Two"}));
  Press(VK_F11);
  std::this_thread::sleep_for(2s);
  Press(VK_F11);
  std::this_thread::sleep_for(2s);
  open(L"Four");
  EXPECT_TRUE(PagesBecome({"Four", "One", "Three", "Two"}));
}

TEST_F(AddressBarTest, EnterInThePageStaysThereAfterTheAddressBar) {
  Start(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"One"});
  TypeAddress(Page(L"Keys",
                   L"<script>addEventListener('keydown', e => "
                   L"document.title = e.key + e.altKey)</script>"));
  Press(VK_RETURN);
  ASSERT_TRUE(PagesBecome({"Keys", "One"}));
  Click(PagePoint());
  Press(VK_RETURN);
  EXPECT_TRUE(PagesBecome({"Enterfalse", "One"}));
}

// Regression: #236
TEST_F(AddressBarTest, OpensAnArrowSelectedSuggestionInANewTab) {
  Start(L"[tabs]\r\nopen_url_new_tab=1\r\n", {L"One"});
  TypeAddress(L"chrome://");
  std::this_thread::sleep_for(1s);
  Press(VK_DOWN);
  Press(VK_RETURN);
  EXPECT_TRUE(WaitUntil([&] {
    const Titles pages = Pages();
    return pages.size() == 2 && std::ranges::contains(pages, "One");
  }));
}

TEST_F(BookmarksTest, OpensInANewTab) {
  Start(kNewTab, {L"One"});
  const std::optional<RECT> mark = ShowBookmark();
  ASSERT_TRUE(mark);
  Click(Center(*mark));
  EXPECT_TRUE(PagesBecome({"Marked", "One"}));
  EXPECT_TRUE(SelectedBecomes(L"Marked"));
  // Regression: #73
  EXPECT_FALSE(::GetAsyncKeyState(VK_SHIFT) & 0x8000);
}

TEST_F(BookmarksTest, OpensInABackgroundTab) {
  Start(L"[tabs]\r\nopen_bookmark_new_tab=2\r\n", {L"One"});
  const std::optional<RECT> mark = ShowBookmark();
  ASSERT_TRUE(mark);
  Click(Center(*mark));
  EXPECT_TRUE(PagesBecome({"Marked", "One"}));
  EXPECT_TRUE(Selected().starts_with(L"One"));
}

TEST_F(BookmarksTest, BookmarkletRunsInItsTab) {
  Start(kNewTab, {L"One"});
  const std::optional<RECT> script = ShowBookmark(L"Script");
  ASSERT_TRUE(script);
  Click(Center(*script));
  EXPECT_TRUE(PagesBecome({"Scripted"}));
}

// Regression: 6a1b366 fix: anchor bookmark new-tab click to the validated point
TEST_F(BookmarksTest, OpensTheMenuItemTheClickBeganOn) {
  Start(kNewTab, {L"One"});
  const std::optional<RECT> folder = ShowBookmark(L"Folder");
  ASSERT_TRUE(folder);
  Click(Center(*folder));
  const std::optional<RECT> inside =
      WaitFor(UIA_MenuItemControlTypeId, L"Inside");
  const std::optional<RECT> beside =
      WaitFor(UIA_MenuItemControlTypeId, L"Beside");
  ASSERT_TRUE(inside && beside);
  ClickMovingTo(Center(*inside), Center(*beside));
  EXPECT_TRUE(PagesBecome({"In", "One"}));
}

// Regression: #226
TEST_F(BookmarksTest, OpensInANewTabAfterASlip) {
  Start(kNewTab, {L"One"});
  const std::optional<RECT> mark = ShowBookmark();
  ASSERT_TRUE(mark);
  const POINT point = Center(*mark);
  // Short of Chrome's drag threshold of 8 DIPs, but more than 8 pixels when
  // the display is scaled.
  const int slip =
      ::MulDiv(7, ::GetDpiForWindow(window_), USER_DEFAULT_SCREEN_DPI);
  ButtonDown(point);
  ButtonUp({point.x + slip, point.y});
  EXPECT_TRUE(PagesBecome({"Marked", "One"}));
}

// Regression: #152
TEST_F(BookmarksTest, DraggingDoesNotOpenIt) {
  Start(kNewTab, {L"One"});
  const std::optional<RECT> mark = ShowBookmark();
  const std::optional<RECT> spot =
      ui_.Find(window_, UIA_ButtonControlTypeId, L"Spot");
  ASSERT_TRUE(mark && spot);
  const POINT from = Center(*mark);
  const POINT to = Center(*spot);
  ButtonDown(from);
  for (int step = 1; step <= 10; ++step) {
    MoveTo({from.x + (to.x - from.x) * step / 10, from.y});
  }
  ButtonUp(to);
  EXPECT_TRUE(PagesStay({"One"}));
}

// Regression: 98f6f2a fix: fix `open_bookmark_new_tab` when find-in-page bar is
// on
TEST_F(BookmarksTest, OpensInANewTabWithTheFindBarOpen) {
  Start(kNewTab, {L"One"});
  const std::optional<RECT> mark = ShowBookmark();
  ASSERT_TRUE(mark);
  ASSERT_TRUE(OpenFindBar(L"One"));
  Click(Center(*mark));
  EXPECT_TRUE(PagesBecome({"Marked", "One"}));
}

// Regression: #238
// Chrome 162 passes this without the fix too, so it only guards against the
// bug coming back.
TEST_F(BookmarksTest, OpensInANewTabInASecondWindow) {
  Start(L"[tabs]\r\nopen_bookmark_new_tab=1\r\nnew_tab_disable=0\r\n",
        {L"One"});
  ASSERT_TRUE(ShowBookmark());
  Press({VK_CONTROL}, 'N');
  HWND second = nullptr;
  ASSERT_TRUE(WaitUntil([&] {
    second = ::GetForegroundWindow();
    DWORD pid = 0;
    ::GetWindowThreadProcessId(second, &pid);
    return pid == pid_ && second != window_ && ui_.Tabs(second).size() == 1;
  }));
  std::optional<RECT> mark;
  ASSERT_TRUE(WaitUntil([&] {
    mark = ui_.Find(second, UIA_ButtonControlTypeId, L"Mark");
    return mark.has_value();
  }));
  Click(Center(*mark));
  EXPECT_TRUE(WaitUntil([&] { return ui_.Tabs(second).size() == 2; }));
  EXPECT_TRUE(
      WaitUntil([&] { return std::ranges::contains(Pages(), "Marked"); }));
}

// Chrome++ remembers what is above the page.
TEST_F(BookmarksTest, OpensInANewTabAfterTheLayoutChanges) {
  Start(kNewTab, {L"One"});
  const auto open = [&](std::wstring_view name) {
    const std::optional<RECT> mark = WaitFor(UIA_ButtonControlTypeId, name);
    ASSERT_TRUE(mark);
    Click(Center(*mark));
  };
  // Before the bookmark bar is there.
  Click(PagePoint());
  ASSERT_TRUE(ShowBookmark());
  open(L"Mark");
  ASSERT_TRUE(PagesBecome({"Marked", "One"}));
  Command(kToggleVerticalTabs);
  std::this_thread::sleep_for(1s);
  open(L"Spot");
  ASSERT_TRUE(PagesBecome({"Marked", "One", "Spotted"}));
  Press(VK_F11);
  std::this_thread::sleep_for(2s);
  Click(PagePoint());
  Press(VK_F11);
  std::this_thread::sleep_for(2s);
  open(L"Mark");
  EXPECT_TRUE(PagesBecome({"Marked", "Marked", "One", "Spotted"}));
}

// Regression: #162
TEST_F(BookmarksTest, SuggestionOverABookmarkOpensInItsTab) {
  Start(kNewTab, {L"One"});
  const std::optional<RECT> below = ShowBookmark(L"Below the suggestions");
  ASSERT_TRUE(below);
  TypeAddress(L"data:text/html,<title>Typed</title>Typed");
  std::this_thread::sleep_for(1s);
  Click(Center(*below));
  ASSERT_TRUE(PagesBecome({"Typed"}));
  // The bookmark works again once the suggestions are gone.
  TypeAddress(L"data:");
  std::this_thread::sleep_for(1s);
  Press(VK_ESCAPE);
  std::this_thread::sleep_for(500ms);
  Click(Center(*below));
  EXPECT_TRUE(PagesBecome({"Below", "Typed"}));
}

// Regression: #299
TEST_F(BookmarksTest, NewTabPageOpensInItsTabInFullscreen) {
  StartWithUrls(L"[tabs]\r\nopen_bookmark_new_tab=1\r\nnew_tab_disable=1\r\n",
                {L"chrome://newtab/"});
  ASSERT_TRUE(ShowBookmark());
  Press(VK_F11);
  ASSERT_TRUE(WaitUntil([&] {
    RECT window;
    MONITORINFO monitor{.cbSize = sizeof(monitor)};
    ::GetWindowRect(window_, &window);
    ::GetMonitorInfoW(::MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST),
                      &monitor);
    return ::EqualRect(&window, &monitor.rcMonitor);
  }));
  // The New Tab page keeps its bookmark bar in fullscreen.
  std::optional<RECT> mark;
  ASSERT_TRUE(WaitUntil([&] {
    mark = ui_.Find(window_, UIA_ButtonControlTypeId, L"Mark");
    return mark && mark->top >= 0;
  }));
  std::this_thread::sleep_for(1s);
  mark = ui_.Find(window_, UIA_ButtonControlTypeId, L"Mark");
  ASSERT_TRUE(mark);
  Click(Center(*mark));
  EXPECT_TRUE(PagesBecome({"Marked"}));
}

// Regression: #51
// Regression: 7a407ef fix: support identifying about:blank as a new tab
TEST_F(BookmarksTest, NamedPagesOpenInTheirTab) {
  Start(
      L"[tabs]\r\nopen_bookmark_new_tab=1\r\nnew_tab_disable_name=\"Other\", "
      L"\"Home\"\r\n",
      {L"Home"});
  const std::optional<RECT> mark = ShowBookmark();
  ASSERT_TRUE(mark);
  Click(Center(*mark));
  EXPECT_TRUE(PagesBecome({"Marked"}));
}

}  // namespace
