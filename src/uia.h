#ifndef CHROME_PLUS_SRC_UIA_H_
#define CHROME_PLUS_SRC_UIA_H_

#include <uiautomation.h>
#include <wrl/client.h>

#include <optional>
#include <string>
#include <vector>

struct TabHitResult {
  Microsoft::WRL::ComPtr<IUIAutomationElement> tab;
  int tab_count = 0;
  bool on_close_button = false;
};

[[nodiscard]] std::optional<TabHitResult>
FindTabHitResult(POINT pt, bool need_count, bool need_close_button);
// Returns whether it switched to the tab: false when the tab was already
// selected or the switch failed, which is logged where it fails.
bool SelectTab(const TabHitResult& hit_result);
[[nodiscard]] bool IsWindowFullScreen(HWND hwnd);
[[nodiscard]] std::optional<int> FindTabCount(HWND hwnd);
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
