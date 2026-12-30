#ifndef CHROME_PLUS_SRC_CHROMEWINDOW_H_
#define CHROME_PLUS_SRC_CHROMEWINDOW_H_

#include <windows.h>

// Chrome command IDs
// https://source.chromium.org/chromium/chromium/src/+/main:chrome/app/chrome_command_ids.h?q=chrome_command_ids.h&ss=chromium%2Fchromium%2Fsrc
inline constexpr int IDC_NEW_TAB = 34014;
inline constexpr int IDC_CLOSE_TAB = 34015;
inline constexpr int IDC_SELECT_NEXT_TAB = 34016;
inline constexpr int IDC_SELECT_PREVIOUS_TAB = 34017;
inline constexpr int IDC_MOVE_TAB_NEXT = 34032;
inline constexpr int IDC_MOVE_TAB_PREVIOUS = 34033;
inline constexpr int IDC_CYCLE_TO_NEXT_TAB = 34062;
inline constexpr int IDC_CYCLE_TO_PREV_TAB = 34063;
inline constexpr int IDC_SHOW_TRANSLATE = 35009;
inline constexpr int IDC_WINDOW_CLOSE_OTHER_TABS = 35023;
inline constexpr int IDC_FIND_NEXT = 37001;
inline constexpr int IDC_FIND_PREVIOUS = 37002;
inline constexpr int IDC_FOCUS_NEXT_PANE = 39004;
inline constexpr int IDC_FOCUS_PREVIOUS_PANE = 39005;

HWND GetTopWnd(HWND hwnd);
[[nodiscard]] bool IsChromeWindow(HWND hwnd);
// Returns nullptr when the window under `pt` is not part of Chrome.
[[nodiscard]] HWND GetChromeRootWindowAt(POINT pt);
[[nodiscard]] bool IsWindowFullScreen(HWND hwnd);
// Runs the Chrome command `id` in the browser window that `hwnd` belongs to, or
// in the one in front.
void ExecuteCommand(int id, HWND hwnd = nullptr);

#endif  // CHROME_PLUS_SRC_CHROMEWINDOW_H_
