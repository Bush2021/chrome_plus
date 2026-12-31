#ifndef CHROME_PLUS_SRC_TABSTRIP_H_
#define CHROME_PLUS_SRC_TABSTRIP_H_

#include <windows.h>

#include <optional>
#include <string_view>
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
  // Chrome's new strip, vertical or horizontal, rather than the old horizontal
  // one.
  bool unified = false;
};

// What a click to close a tab does.
struct TabClose {
  // How many tabs are open before it.
  int open_tabs = 0;
  // Null when the click closes nothing.
  std::optional<Tab> tab;
};

// The tabs closed by gestures that Chrome++ saw. Chrome keeps each in the strip
// while it slides out, 200 ms or more, and a page with an unload handler keeps
// its tab for longer. UI Automation shows no difference from an open tab: even
// `selected` stays as it was.
// (`TabContainer::RemoveTab` in chrome/browser/ui/views/tabs/tab_container.cc)
class ClosingTabs {
 public:
  // Call it when `tab` is about to close. Once it is selected, Chrome deselects
  // it only when it stays.
  void Add(const Tab& tab, ULONGLONG now);
  // Call it before input that can end the question whether to leave a page,
  // unless `AllSelected`: Chrome selects the tab to ask that.
  void NoteSelected(const TabStrip& strip, ULONGLONG now);
  [[nodiscard]] bool AllSelected() const;
  // The tabs that stay in the window.
  [[nodiscard]] std::vector<Tab> Open(const TabStrip& strip, ULONGLONG now);
  [[nodiscard]] TabClose WhatCloses(const TabStrip& strip,
                                    const TabId& pressed,
                                    const TabId& released,
                                    ULONGLONG now);
  // As of the last call with `now`.
  [[nodiscard]] bool IsClosing(const TabId& tab) const;

 private:
  struct ClosingTab {
    // `selected` is whether it ever was.
    Tab tab;
    ULONGLONG since = 0;
  };

  void ForgetOld(ULONGLONG now);

  std::vector<ClosingTab> tabs_;
};

// Whether the selected tab, whose name is `tab_name`, shows the New Tab page or
// the page of an extension that takes its place. No part of the tree says what
// that page is called in Chrome's language but the New Tab button.
[[nodiscard]] bool IsNewTabPage(std::wstring_view tab_name,
                                std::wstring_view window_title,
                                std::wstring_view button_name);

#endif  // CHROME_PLUS_SRC_TABSTRIP_H_
