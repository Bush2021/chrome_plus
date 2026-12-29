#ifndef CHROME_PLUS_SRC_TABSTRIP_H_
#define CHROME_PLUS_SRC_TABSTRIP_H_

#include <windows.h>

#include <optional>
#include <vector>

// Tells the tabs apart, wherever they move. Empty when it couldn't be read.
using TabId = std::vector<int>;

struct Tab {
  TabId id;
  bool selected = false;
};

// The tabs of one window in order, with those hidden in a collapsed group.
struct TabStrip {
  std::vector<Tab> tabs;
  bool vertical = false;
};

// What a click to close a tab does.
struct TabClose {
  // How many tabs are open before it.
  int open_tabs = 0;
  // Null when the click closes nothing.
  std::optional<TabId> tab;
};

// The tabs closed by gestures that Chrome++ saw. Chrome keeps each in the strip
// while it slides out, 200 ms or more, and a page with an unload handler keeps
// its tab for longer. UI Automation shows no difference from an open tab: even
// `selected` stays as it was.
// (`TabContainer::RemoveTab` in chrome/browser/ui/views/tabs/tab_container.cc)
class ClosingTabs {
 public:
  // Call it when `tab` is about to close.
  void Add(const TabId& tab, ULONGLONG now);
  // The tabs that stay in the window.
  [[nodiscard]] std::vector<Tab> Open(const TabStrip& strip, ULONGLONG now);
  [[nodiscard]] TabClose WhatCloses(const TabStrip& strip,
                                    const TabId& pressed,
                                    const TabId& released,
                                    ULONGLONG now);

 private:
  struct ClosingTab {
    TabId id;
    ULONGLONG since = 0;
  };

  [[nodiscard]] bool IsClosing(const Tab& tab) const;

  std::vector<ClosingTab> tabs_;
};

#endif  // CHROME_PLUS_SRC_TABSTRIP_H_
