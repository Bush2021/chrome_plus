#include "tabstrip.h"

#include <initializer_list>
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

TEST(ClosingTabsTest, ATabThatSlidesOutIsNotOpen) {
  ClosingTabs closing;
  closing.Add(kOne, 0);
  EXPECT_EQ(Ids(closing.Open(Strip({kOne, kTwo}, kTwo), 100)), TabIds{kTwo});
}

TEST(ClosingTabsTest, ATabStillThereMuchLaterStayed) {
  ClosingTabs closing;
  closing.Add(kOne, 0);
  EXPECT_EQ(closing.Open(Strip({kOne, kTwo}, kTwo), 2001).size(), 2u);
}

// Chrome hasn't got to it yet, or its page asked the person to stay.
TEST(ClosingTabsTest, TheOnlySelectedTabIsOpen) {
  ClosingTabs closing;
  closing.Add(kTwo, 0);
  const TabStrip strip = Strip({kOne, kTwo}, kTwo);
  EXPECT_EQ(closing.Open(strip, 100).size(), 2u);
  EXPECT_EQ(closing.WhatCloses(strip, kTwo, kTwo, 100).tab, kTwo);
}

// Each quick Ctrl+W leaves a tab that looks selected.
TEST(ClosingTabsTest, OnlyTheLastOfSeveralSelectedTabsIsOpen) {
  ClosingTabs closing;
  closing.Add(kThree, 0);
  closing.Add(kTwo, 50);
  TabStrip strip = Strip({kOne, kTwo, kThree}, kTwo);
  strip.tabs[2].selected = true;
  EXPECT_EQ(Ids(closing.Open(strip, 100)), (TabIds{kOne, kTwo}));
}

TEST(ClosingTabsTest, AClosingTabOfAnotherWindowIsNoneOfThisOne) {
  ClosingTabs closing;
  closing.Add(kThree, 0);
  EXPECT_EQ(closing.Open(Strip({kOne, kTwo}, kTwo), 100).size(), 2u);
  // It is still closing in its own window.
  EXPECT_EQ(Ids(closing.Open(Strip({kOne, kThree}, kOne), 100)), TabIds{kOne});
}

TEST(ClosingTabsTest, AClosingTabOfTheOldStripPassesTheClickOn) {
  ClosingTabs closing;
  closing.Add(kOne, 0);
  const TabStrip strip = Strip({kOne, kTwo}, kTwo);
  const TabClose close = closing.WhatCloses(strip, kOne, kOne, 100);
  EXPECT_EQ(close.open_tabs, 1);
  EXPECT_EQ(close.tab, kTwo);
}

// Chrome once closed the last tab this way, on quick middle clicks.
TEST(ClosingTabsTest, AClosingTabThatSlidAwayGivesTheClickToTheNext) {
  ClosingTabs closing;
  closing.Add(kOne, 0);
  TabStrip strip = Strip({kOne, kTwo}, kTwo);
  const TabClose close = closing.WhatCloses(strip, kOne, kTwo, 100);
  EXPECT_EQ(close.open_tabs, 1);
  EXPECT_EQ(close.tab, kTwo);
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
  closing.Add(kTwo, 0);
  EXPECT_FALSE(
      closing.WhatCloses(Strip({kOne, kTwo}, kOne), kTwo, kTwo, 100).tab);
}

TEST(ClosingTabsTest, AClosingTabOfTheNewStripIgnoresTheClick) {
  ClosingTabs closing;
  closing.Add(kOne, 0);
  TabStrip strip = Strip({kOne, kTwo}, kTwo);
  strip.unified = true;
  EXPECT_FALSE(closing.WhatCloses(strip, kOne, kOne, 100).tab);
  EXPECT_EQ(closing.WhatCloses(strip, kTwo, kTwo, 100).tab, kTwo);
}

// Such a tab must still count, or the last tab is taken for the only one.
TEST(ClosingTabsTest, TabsWithoutAnIdStayOpen) {
  ClosingTabs closing;
  closing.Add({}, 0);
  EXPECT_EQ(closing.Open(Strip({kOne, {}, {}}, kOne), 100).size(), 3u);
}

}  // namespace
