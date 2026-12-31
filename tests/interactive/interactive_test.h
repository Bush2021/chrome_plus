#ifndef CHROME_PLUS_TESTS_INTERACTIVE_INTERACTIVE_TEST_H_
#define CHROME_PLUS_TESTS_INTERACTIVE_INTERACTIVE_TEST_H_

#include <windows.h>

#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "chrome_test.h"
#include "chrome_ui.h"
#include "devtools.h"

using Titles = std::vector<std::string>;

// chrome/app/chrome_command_ids.h
inline constexpr int kToggleVerticalTabs = 34058;
inline constexpr int kPinTab = 35013;
inline constexpr int kGroupTab = 35014;

std::string Narrow(std::wstring_view text);

// A page titled `title`, as one argument: a space would split it on the command
// line.
std::wstring Page(std::wstring_view title, std::wstring_view html = L"");
// A page that records the keys it receives in its title.
std::wstring KeyLogPage();
// A page titled "Sound" that plays a tone too low to hear, given
// `kAllowSound`.
std::wstring SoundPage();
inline constexpr wchar_t kAllowSound[] =
    L"--autoplay-policy=no-user-gesture-required";

// A test that uses the mouse and the keyboard on a Chrome window in front.
class InteractiveTest : public ChromeTest {
 protected:
  void SetUp() override;
  void TearDown() override;

  // Sets what "Animation effects" in Windows Settings does, until the person
  // signs out.
  static void SetAnimations(bool on);

  // Loads the layouts of two languages, between which Windows switches when Alt
  // and Shift go up without another key.
  static void LoadTwoKeyboardLayouts();
  // The layout that Chrome's window uses.
  HKL KeyboardLayout() const;
  // Makes Chrome's window use the layout `id`, as the input switcher does.
  void UseKeyboardLayout(const wchar_t* id) const;

  // Starts Chrome with `ini` and a tab for each of `urls`, the last one
  // selected, and puts its window in front.
  void StartWithUrls(std::wstring_view ini,
                     const std::vector<std::wstring>& urls,
                     std::wstring_view switches = L"");
  // The same with a page for each of `titles`.
  void Start(std::wstring_view ini,
             std::initializer_list<std::wstring_view> titles);

  // Runs a menu command in the window.
  void Command(int id) const;

  POINT PagePoint() const;
  POINT TabPoint(std::wstring_view title) const;
  POINT CloseButtonPoint(std::wstring_view title) const;
  // `TabPoint` in a strip with a pinned tab, which is smaller than the others.
  POINT PinnedTabPoint(std::wstring_view title) const;

  // The titles of the open tabs, sorted.
  Titles Pages();
  bool PagesBecome(const Titles& titles);
  // Whether the tabs are still `titles` after the time a stray gesture takes.
  bool PagesStay(const Titles& titles);
  std::wstring Selected() const;
  bool SelectedBecomes(std::wstring_view title) const;

  // Waits for an element in the window or in a menu.
  std::optional<RECT> WaitFor(CONTROLTYPEID type, std::wstring_view name) const;

  // Types `address` into the address bar.
  void TypeAddress(std::wstring_view address) const;

  // Waits for the find bar to take the keyboard and returns where it is.
  std::optional<RECT> OpenFindBar(std::wstring_view text) const;

  Launched launcher_;
  std::optional<DevToolsPipe> devtools_;
  ChromeUi ui_;
  DWORD pid_ = 0;
  HWND window_ = nullptr;

 private:
  // Waits for the tab to keep still, and with `same_size` for all of them to
  // have their full size.
  POINT StillTabPoint(std::wstring_view title, bool same_size) const;
};

#endif  // CHROME_PLUS_TESTS_INTERACTIVE_INTERACTIVE_TEST_H_
