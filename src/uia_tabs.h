#ifndef CHROME_PLUS_SRC_UIA_TABS_H_
#define CHROME_PLUS_SRC_UIA_TABS_H_

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "tabstrip.h"
#include "uia_tree.h"

struct TabHit {
  UiaElement element;
  TabId id;
  bool on_close_button = false;
};

struct OpenTabs {
  // Without the tabs on their way out.
  int count = 0;
  // Empty when several tabs are selected. Then Ctrl+W closes all of them, or in
  // a split view only the active one, and UI Automation doesn't show which.
  TabId selected;
};

[[nodiscard]] std::optional<TabHit> FindTabAt(POINT pt);
// Returns whether it switched to the tab: false when the tab was already
// selected or the switch failed, which is logged where it fails.
bool SelectTab(const TabHit& hit);
[[nodiscard]] std::optional<OpenTabs> FindOpenTabs(HWND hwnd);
// What a click to close a tab of `hwnd` closes, when the button went down on
// `pressed` and up on `released`.
[[nodiscard]] TabClose WhatCloses(HWND hwnd,
                                  const TabId& pressed,
                                  const TabId& released);
// Call it when `tab` is about to close, so that later counts leave it out.
void NoteClosingTab(const Tab& tab);
// Call it before input that can answer a page's question whether to leave it.
void NoteSelectedTabs(HWND hwnd);
[[nodiscard]] bool IsOnTabBar(POINT pt);
[[nodiscard]] bool IsOnNewTab(HWND hwnd,
                              const std::vector<std::wstring>& extra_tab_names);

#endif  // CHROME_PLUS_SRC_UIA_TABS_H_
