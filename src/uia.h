#ifndef CHROME_PLUS_SRC_UIA_H_
#define CHROME_PLUS_SRC_UIA_H_

#include <uiautomation.h>
#include <wrl/client.h>

#include <optional>
#include <string>
#include <vector>

struct TabHitResult {
  Microsoft::WRL::ComPtr<IUIAutomationElement> tab;
  // Set with `need_count`: how many tabs are open, without those that
  // `NoteClosingTab` got and that are on their way out.
  int tab_count = 0;
  // Set with `need_count`: what a click to close `tab` closes. That is the next
  // open tab or nothing when `tab` is closing already.
  Microsoft::WRL::ComPtr<IUIAutomationElement> tab_to_close;
  bool on_close_button = false;
};

struct OpenTabs {
  // Without the tabs on their way out.
  int count = 0;
  // Null when several tabs are selected. Then Ctrl+W closes all of them, or in
  // a split view only the active one, and UI Automation doesn't show which.
  Microsoft::WRL::ComPtr<IUIAutomationElement> selected;
};

[[nodiscard]] std::optional<TabHitResult>
FindTabHitResult(POINT pt, bool need_count, bool need_close_button);
// Returns whether it switched to the tab: false when the tab was already
// selected or the switch failed, which is logged where it fails.
bool SelectTab(const TabHitResult& hit_result);
[[nodiscard]] bool IsWindowFullScreen(HWND hwnd);
[[nodiscard]] std::optional<OpenTabs> FindOpenTabs(HWND hwnd);
// Call it when `tab` is about to close, so that later counts leave it out.
void NoteClosingTab(const Microsoft::WRL::ComPtr<IUIAutomationElement>& tab);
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
