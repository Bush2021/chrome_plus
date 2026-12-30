#ifndef CHROME_PLUS_TESTS_INTERACTIVE_CHROME_UI_H_
#define CHROME_PLUS_TESTS_INTERACTIVE_CHROME_UI_H_

#include <windows.h>

#include <uiautomation.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct Tab {
  std::wstring name;
  RECT rect;
  bool selected;
};

// Chrome's own UI as UI Automation shows it to screen readers.
class ChromeUi {
 public:
  ChromeUi();
  ChromeUi(const ChromeUi&) = delete;
  ChromeUi& operator=(const ChromeUi&) = delete;
  ~ChromeUi();

  // The largest visible window of `pid` that no other window owns.
  static HWND MainWindow(DWORD pid);

  std::vector<Tab> Tabs(HWND window) const;
  std::optional<Tab> FindTab(HWND window, std::wstring_view name) const;
  // The first element of `type` named `name` in `window`.
  std::optional<RECT> Find(HWND window,
                           CONTROLTYPEID type,
                           std::wstring_view name) const;
  // The elements of `window` whose class is `class_name`, left to right.
  std::vector<RECT> FindByClass(HWND window,
                                std::wstring_view class_name) const;
  // The first element of `window` whose automation ID is `id`.
  std::optional<RECT> FindById(HWND window, std::wstring_view id) const;
  // The text in the first field of `window` whose class is `class_name`.
  std::wstring FieldText(HWND window, std::wstring_view class_name) const;
  // The text in the field that has the keyboard, and the name of what has it.
  std::wstring FocusedText() const;
  std::wstring FocusedName() const;
  // Whether a window of `pid` other than `main` shows a menu.
  bool MenuOpen(DWORD pid, HWND main) const;
  std::optional<RECT> FocusedRect() const;

 private:
  IUIAutomation* automation_ = nullptr;
};

POINT Center(const RECT& rect);

// Saves the whole screen as a BMP file.
void SaveScreenshot(const std::filesystem::path& path);
// The class and process of the window in front, for failure messages.
std::string ForegroundWindowText();
std::string WindowStateText(HWND window);

// Input goes through SendInput, as a mouse and keyboard send it, so Chrome++'s
// hooks see what they see from a person.
enum class Button : DWORD {
  kLeft = MOUSEEVENTF_LEFTDOWN,
  kRight = MOUSEEVENTF_RIGHTDOWN,
  kMiddle = MOUSEEVENTF_MIDDLEDOWN,
};
void MoveTo(POINT point);
void ButtonDown(POINT point, Button button = Button::kLeft);
void ButtonUp(POINT point, Button button = Button::kLeft);
void Click(POINT point, Button button = Button::kLeft);
void DoubleClick(POINT point);
// Leaves the middle button down after a middle click at `point`.
void MiddleClickAndHold(POINT point);
// Clicks at `point` with a hand that is on its way to `next`: the cursor is
// there before Chrome handles the release.
void ClickMovingTo(POINT point, POINT next);
// Positive notches turn the wheel away from the user.
void Wheel(POINT point, int notches);
// The same in units of a `WHEEL_DELTA`th of a notch.
void TurnWheel(POINT point, int delta);
void KeyDown(WORD vk);
void KeyUp(WORD vk);
void Press(WORD vk);
// Holds `modifiers` while pressing `vk`.
void Press(std::initializer_list<WORD> modifiers, WORD vk);
void Type(std::wstring_view text);

#endif  // CHROME_PLUS_TESTS_INTERACTIVE_CHROME_UI_H_
