#include "tabstrip.h"

#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"

namespace {

const TabId kOne{42, 1};
const TabId kTwo{42, 2};
const TabId kThree{42, 3};

TabStrip Strip(std::initializer_list<TabId> ids, const TabId& selected) {
  TabStrip strip;
  for (const TabId& id : ids) {
    strip.tabs.push_back({id, id == selected});
  }
  return strip;
}

std::vector<TabId> Ids(const std::vector<Tab>& tabs) {
  std::vector<TabId> ids;
  for (const Tab& tab : tabs) {
    ids.push_back(tab.id);
  }
  return ids;
}

using TabIds = std::vector<TabId>;

TabId Closed(const TabClose& close) {
  return close.tab ? close.tab->id : TabId();
}

TEST(ClosingTabsTest, ATabThatSlidesOutIsNotOpen) {
  ClosingTabs closing;
  closing.Add({kOne}, 0);
  EXPECT_EQ(Ids(closing.Open(Strip({kOne, kTwo}, kTwo), 100)), TabIds{kTwo});
}

TEST(ClosingTabsTest, ATabStillThereMuchLaterStayed) {
  ClosingTabs closing;
  closing.Add({kOne}, 0);
  EXPECT_EQ(closing.Open(Strip({kOne, kTwo}, kTwo), 2001).size(), 2u);
}

// Chrome hasn't got to it yet, or its page asked the person to stay.
TEST(ClosingTabsTest, TheOnlySelectedTabIsOpen) {
  ClosingTabs closing;
  closing.Add({kTwo, true}, 0);
  const TabStrip strip = Strip({kOne, kTwo}, kTwo);
  EXPECT_EQ(closing.Open(strip, 100).size(), 2u);
  EXPECT_EQ(Closed(closing.WhatCloses(strip, kTwo, kTwo, 100)), kTwo);
}

// It is pinned and got Ctrl+W once. Chrome++ once closed the other tab when a
// middle press on the pinned one ended there.
TEST(ClosingTabsTest, ATabThatChromeDeselectedStayed) {
  ClosingTabs closing;
  closing.Add({kOne, true}, 0);
  const TabStrip strip = Strip({kOne, kTwo}, kTwo);
  EXPECT_FALSE(closing.WhatCloses(strip, kOne, kTwo, 100).tab);
  EXPECT_FALSE(closing.IsClosing(kOne));
  EXPECT_EQ(closing.WhatCloses(strip, kTwo, kTwo, 100).open_tabs, 2);
}

// The page of a background tab asked the person to stay, for which Chrome
// selected it. Chrome++ once replaced the other tab as the last one.
TEST(ClosingTabsTest, ABackgroundTabThatAskedStayed) {
  ClosingTabs closing;
  closing.Add({kTwo, false}, 0);
  EXPECT_FALSE(closing.AllSelected());
  closing.NoteSelected(Strip({kOne, kTwo}, kTwo), 100);
  EXPECT_TRUE(closing.AllSelected());
  const TabStrip strip = Strip({kOne, kTwo}, kOne);
  EXPECT_FALSE(closing.WhatCloses(strip, kTwo, kOne, 200).tab);
  EXPECT_EQ(closing.WhatCloses(strip, kOne, kOne, 200).open_tabs, 2);
}

// The person left the page after all.
TEST(ClosingTabsTest, ABackgroundTabThatAskedAndClosesIsNotOpen) {
  ClosingTabs closing;
  closing.Add({kTwo, false}, 0);
  closing.NoteSelected(Strip({kOne, kTwo}, kTwo), 100);
  TabStrip strip = Strip({kOne, kTwo}, kOne);
  strip.tabs[1].selected = true;
  EXPECT_EQ(Ids(closing.Open(strip, 200)), TabIds{kOne});
}

// Else every key would search the strip.
TEST(ClosingTabsTest, NothingIsLeftToNoteAboutOldTabs) {
  ClosingTabs closing;
  closing.Add({kTwo, false}, 0);
  closing.NoteSelected(Strip({kOne}, kOne), 2001);
  EXPECT_TRUE(closing.AllSelected());
}

// Chrome++ opens the new tab first, which deselects the last one.
TEST(ClosingTabsTest, AReplacedTabIsNotOpen) {
  ClosingTabs closing;
  closing.Add({kOne, false}, 0);
  EXPECT_EQ(Ids(closing.Open(Strip({kOne, kTwo}, kTwo), 100)), TabIds{kTwo});
}

TEST(ClosingTabsTest, AClosingTabThatLooksSelectedIsNotOpen) {
  ClosingTabs closing;
  closing.Add({kOne, true}, 0);
  TabStrip strip = Strip({kOne, kTwo}, kTwo);
  strip.tabs[0].selected = true;
  EXPECT_EQ(Ids(closing.Open(strip, 100)), TabIds{kTwo});
}

// Each quick Ctrl+W leaves a tab that looks selected.
TEST(ClosingTabsTest, OnlyTheLastOfSeveralSelectedTabsIsOpen) {
  ClosingTabs closing;
  closing.Add({kThree, true}, 0);
  closing.Add({kTwo, true}, 50);
  TabStrip strip = Strip({kOne, kTwo, kThree}, kTwo);
  strip.tabs[2].selected = true;
  EXPECT_EQ(Ids(closing.Open(strip, 100)), (TabIds{kOne, kTwo}));
}

TEST(ClosingTabsTest, AClosingTabOfAnotherWindowIsNoneOfThisOne) {
  ClosingTabs closing;
  closing.Add({kThree}, 0);
  EXPECT_EQ(closing.Open(Strip({kOne, kTwo}, kTwo), 100).size(), 2u);
  // It is still closing in its own window.
  EXPECT_EQ(Ids(closing.Open(Strip({kOne, kThree}, kOne), 100)), TabIds{kOne});
}

TEST(ClosingTabsTest, AClosingTabOfTheOldStripPassesTheClickOn) {
  ClosingTabs closing;
  closing.Add({kOne}, 0);
  const TabStrip strip = Strip({kOne, kTwo}, kTwo);
  const TabClose close = closing.WhatCloses(strip, kOne, kOne, 100);
  EXPECT_EQ(close.open_tabs, 1);
  EXPECT_EQ(Closed(close), kTwo);
}

// Chrome once closed the last tab this way, on quick middle clicks.
TEST(ClosingTabsTest, AClosingTabThatSlidAwayGivesTheClickToTheNext) {
  ClosingTabs closing;
  closing.Add({kOne}, 0);
  TabStrip strip = Strip({kOne, kTwo}, kTwo);
  const TabClose close = closing.WhatCloses(strip, kOne, kTwo, 100);
  EXPECT_EQ(close.open_tabs, 1);
  EXPECT_EQ(Closed(close), kTwo);
  // It is gone, and the press with it.
  EXPECT_FALSE(closing.WhatCloses(Strip({kTwo}, kTwo), kOne, kTwo, 100).tab);
  strip.unified = true;
  EXPECT_FALSE(closing.WhatCloses(strip, kOne, kTwo, 100).tab);
}

TEST(ClosingTabsTest, AnOpenTabKeepsItsPress) {
  ClosingTabs closing;
  const TabStrip strip = Strip({kOne, kTwo}, kTwo);
  EXPECT_FALSE(closing.WhatCloses(strip, kOne, kTwo, 100).tab);
  EXPECT_FALSE(closing.WhatCloses(strip, {}, kTwo, 100).tab);
}

TEST(ClosingTabsTest, TheLastTabHasNoneToPassTheClickOnTo) {
  ClosingTabs closing;
  closing.Add({kTwo}, 0);
  EXPECT_FALSE(
      closing.WhatCloses(Strip({kOne, kTwo}, kOne), kTwo, kTwo, 100).tab);
}

TEST(ClosingTabsTest, AClosingTabOfTheNewStripIgnoresTheClick) {
  ClosingTabs closing;
  closing.Add({kOne}, 0);
  TabStrip strip = Strip({kOne, kTwo}, kTwo);
  strip.unified = true;
  EXPECT_FALSE(closing.WhatCloses(strip, kOne, kOne, 100).tab);
  EXPECT_EQ(Closed(closing.WhatCloses(strip, kTwo, kTwo, 100)), kTwo);
}

// Such a tab must still count, or the last tab is taken for the only one.
TEST(ClosingTabsTest, TabsWithoutAnIdStayOpen) {
  ClosingTabs closing;
  closing.Add({}, 0);
  EXPECT_EQ(closing.Open(Strip({kOne, {}, {}}, kOne), 100).size(), 3u);
}

// What Chrome shows for a page titled `title` that has a tab to itself.
bool IsNewTabPageTitled(std::wstring_view title, std::wstring_view button) {
  return IsNewTabPage(title, std::wstring(title) + L" - Google Chrome", button);
}

TEST(IsNewTabPageTest, TheOldStripNamesItsButtonLikeThePage) {
  EXPECT_TRUE(IsNewTabPageTitled(L"New Tab", L"New Tab"));
  EXPECT_FALSE(IsNewTabPageTitled(L"Example", L"New Tab"));
}

// Regression: `new_tab_disable` with vertical tabs
TEST(IsNewTabPageTest, TheNewStripNamesItsButtonLikeTheMenuItem) {
  EXPECT_TRUE(IsNewTabPageTitled(L"New Tab", L"New tab"));
  EXPECT_TRUE(
      IsNewTabPageTitled(L"\u65b0\u6807\u7b7e\u9875",
                         L"\u6253\u5f00\u65b0\u7684\u6807\u7b7e\u9875"));
  EXPECT_TRUE(
      IsNewTabPageTitled(L"\u65b0\u5206\u9801", L"\u65b0\u589e\u5206\u9801"));
  // British English
  EXPECT_TRUE(IsNewTabPageTitled(L"New tab", L"New tab"));
}

// Chrome adds what else is to know about a tab to its name.
TEST(IsNewTabPageTest, TheTitleIsAPartOfTheTabsName) {
  EXPECT_TRUE(IsNewTabPage(L"New Tab - Pinned", L"New Tab - Google Chrome",
                           L"New Tab"));
  // Spanish: "Memory usage of New tab: 65 MB"
  EXPECT_TRUE(IsNewTabPage(L"Uso de memoria de Nueva pesta\u00f1a: 65 MB",
                           L"Nueva pesta\u00f1a - Google Chrome",
                           L"Nueva pesta\u00f1a"));
  // Lithuanian: no space before the dash of the window's title
  EXPECT_TRUE(IsNewTabPage(L"\u201eNaujas skirtukas\u201c \u2013 65 MB",
                           L"Naujas skirtukas\u2013 \u201eGoogle Chrome\u201c",
                           L"Naujas skirtukas"));
}

TEST(IsNewTabPageTest, AWindowThatThePersonNamedHidesThePagesTitle) {
  EXPECT_TRUE(IsNewTabPage(L"New Tab", L"Work", L"New Tab"));
  EXPECT_TRUE(
      IsNewTabPage(L"New Tab - Memory usage - 65 MB", L"Work", L"New Tab"));
  EXPECT_TRUE(IsNewTabPage(L"Uso de memoria de Nueva pesta\u00f1a: 65 MB",
                           L"Work - 2", L"Nueva pesta\u00f1a"));
  EXPECT_FALSE(IsNewTabPage(L"Example", L"Work", L"New Tab"));
}

TEST(IsNewTabPageTest, DirectionMarksDontCount) {
  // Hebrew
  constexpr wchar_t kButton[] =
      L"\u202b\u05db\u05e8\u05d8\u05d9\u05e1\u05d9\u05d9\u05d4 "
      L"\u05d7\u05d3\u05e9\u05d4\u202c";
  constexpr wchar_t kPage[] =
      L"\u05db\u05e8\u05d8\u05d9\u05e1\u05d9\u05d9\u05d4 "
      L"\u05d7\u05d3\u05e9\u05d4";
  EXPECT_TRUE(IsNewTabPage(
      kPage, L"\u202b" + std::wstring(kPage) + L" - Google Chrome\u202c",
      kButton));
}

// WeTab takes the place of the New Tab page.
TEST(IsNewTabPageTest, AnExtensionPutsItsNameBeforeTheTitle) {
  EXPECT_TRUE(IsNewTabPageTitled(L"WeTab \u65b0\u6807\u7b7e\u9875",
                                 L"\u65b0\u6807\u7b7e\u9875"));
}

// Chrome++ once took any title with the words in it for the New Tab page's, and
// opened addresses and bookmarks over such pages.
TEST(IsNewTabPageTest, APageAboutNewTabsIsNotTheNewTabPage) {
  for (const wchar_t* title :
       {L"How to Open a New Tab in Chrome",
        L"How do I open a link in a New Tab? - Stack Overflow",
        L"New Tab Redirect - Chrome Web Store",
        L"How to open links in a new tab"}) {
    EXPECT_FALSE(IsNewTabPageTitled(title, L"New Tab"));
    EXPECT_FALSE(IsNewTabPageTitled(title, L"New tab"));
  }
  // "How to open the New Tab page - Zhihu"
  EXPECT_FALSE(IsNewTabPageTitled(
      L"\u5982\u4f55\u6253\u5f00\u65b0\u6807\u7b7e\u9875 - \u77e5\u4e4e",
      L"\u65b0\u6807\u7b7e\u9875"));
}

TEST(IsNewTabPageTest, NoButtonNameMatchesNothing) {
  EXPECT_FALSE(IsNewTabPageTitled(L"New Tab", L""));
}

}  // namespace
