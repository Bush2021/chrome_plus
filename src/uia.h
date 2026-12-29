#ifndef CHROME_PLUS_SRC_UIA_H_
#define CHROME_PLUS_SRC_UIA_H_

#include <uiautomation.h>
#include <wrl/client.h>

#include <optional>
#include <string>
#include <vector>

#include "tabstrip.h"

struct TabHit {
  Microsoft::WRL::ComPtr<IUIAutomationElement> element;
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
[[nodiscard]] bool IsWindowFullScreen(HWND hwnd);
[[nodiscard]] std::optional<OpenTabs> FindOpenTabs(HWND hwnd);
// What a click to close a tab of `hwnd` closes, when the button went down on
// `pressed` and up on `released`.
[[nodiscard]] TabClose WhatCloses(HWND hwnd,
                                  const TabId& pressed,
                                  const TabId& released);
// Call it when `tab` is about to close, so that later counts leave it out.
void NoteClosingTab(const TabId& tab);
[[nodiscard]] bool IsOnTabBar(POINT pt);
[[nodiscard]] bool IsOnBookmark(POINT pt);
[[nodiscard]] bool IsOmniboxFocused();
[[nodiscard]] bool IsOnNewTab(HWND hwnd,
                              const std::vector<std::wstring>& extra_tab_names);

// For the debug log: the element at `pt` and its ancestors, by class, or the
// window there when it isn't Chrome's UI. Empty over web content, which the log
// leaves out. Call it only when the log is on: it walks the UIA tree.
[[nodiscard]] std::wstring DescribeElementAt(POINT pt);

#endif  // CHROME_PLUS_SRC_UIA_H_
