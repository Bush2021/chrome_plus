#include "interactive_test.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <optional>
#include <thread>

using namespace std::chrono_literals;

namespace {

// Tabs share the strip evenly, down to a leftover pixel.
bool SameSize(const RECT& a, const RECT& b) {
  return std::abs((a.right - a.left) - (b.right - b.left)) <= 1 &&
         std::abs((a.bottom - a.top) - (b.bottom - b.top)) <= 1;
}

// A point in the lower half of `window`, where its page is, that no other
// window covers.
std::optional<POINT> UncoveredPagePoint(HWND window) {
  RECT rect;
  ::GetWindowRect(window, &rect);
  constexpr int kSteps = 20;
  for (int row = kSteps / 2; row < kSteps; ++row) {
    for (int column = 1; column < kSteps; ++column) {
      const POINT point{rect.left + (rect.right - rect.left) * column / kSteps,
                        rect.top + (rect.bottom - rect.top) * row / kSteps};
      if (::GetAncestor(::WindowFromPoint(point), GA_ROOT) == window) {
        return point;
      }
    }
  }
  return std::nullopt;
}

// Switches for every Chrome that the tests start, to try a feature that Chrome
// hasn't turned on yet.
std::wstring ExtraSwitches() {
  std::wstring value(32767, L'\0');
  value.resize(::GetEnvironmentVariableW(L"CHROME_PLUS_TEST_SWITCHES",
                                         value.data(),
                                         static_cast<DWORD>(value.size())));
  return value;
}

}  // namespace

std::string Narrow(std::wstring_view text) {
  return std::string(text.begin(), text.end());
}

std::wstring Page(std::wstring_view title, std::wstring_view html) {
  std::wstring url =
      std::format(L"data:text/html,<title>{0}</title>{0}{1}", title, html);
  for (size_t at = url.find(L' '); at != std::wstring::npos;
       at = url.find(L' ', at)) {
    url.replace(at, 1, L"%20");
  }
  return url;
}

std::wstring KeyLogPage() {
  return Page(L"Keys:",
              L"<script>addEventListener('keydown', e => { if (e.key.length "
              L"== 1 || e.key[0] == 'F' && e.key.length < 4) document.title "
              L"+= e.key + ','; });</script>");
}

std::wstring SoundPage() {
  return Page(L"Sound",
              L"<script>c = new AudioContext; o = c.createOscillator(); "
              L"o.frequency.value = 30; g = c.createGain(); g.gain.value = "
              L".01; o.connect(g).connect(c.destination); o.start()</script>");
}

void InteractiveTest::SetUp() {
  char value[2] = {};
  if (::GetEnvironmentVariableA("CHROME_PLUS_INTERACTIVE", value, 2) != 1 ||
      value[0] != '1') {
    GTEST_SKIP() << "These tests move the mouse and type. Set "
                    "CHROME_PLUS_INTERACTIVE=1 only on a desktop nobody uses, "
                    "or run tests/sandbox.ps1.";
  }
  // UI Automation and SendInput then agree on physical pixels.
  ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  // Windows Sandbox turns this off, and then a closing tab is gone at once.
  SetAnimations(true);
  ChromeTest::SetUp();
}

void InteractiveTest::SetAnimations(bool on) {
  ::SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0,
                          reinterpret_cast<void*>(static_cast<INT_PTR>(on)), 0);
}

void InteractiveTest::LoadTwoKeyboardLayouts() {
  ::LoadKeyboardLayoutW(L"00000409", KLF_NOTELLSHELL);
  ::LoadKeyboardLayoutW(L"0000040c", KLF_NOTELLSHELL);
}

HKL InteractiveTest::KeyboardLayout() const {
  return ::GetKeyboardLayout(::GetWindowThreadProcessId(window_, nullptr));
}

void InteractiveTest::UseKeyboardLayout(const wchar_t* id) const {
  const HKL layout = ::LoadKeyboardLayoutW(id, KLF_NOTELLSHELL);
  ::PostMessageW(window_, WM_INPUTLANGCHANGEREQUEST, 0,
                 reinterpret_cast<LPARAM>(layout));
  EXPECT_TRUE(WaitUntil([&] { return KeyboardLayout() == layout; }));
}

void InteractiveTest::TearDown() {
  if (HasFailure() && chrome_) {
    if (const std::optional<std::filesystem::path> artifacts = ArtifactsDir()) {
      const std::string name =
          testing::UnitTest::GetInstance()->current_test_info()->name();
      SaveScreenshot(*artifacts / (name + ".bmp"));
    }
    std::cout << "Tabs:";
    for (const Tab& tab : ui_.Tabs(window_)) {
      std::cout << " [" << Narrow(tab.name) << (tab.selected ? "*" : "") << "]";
    }
    std::cout << '\n';
  }
  ChromeTest::TearDown();
}

void InteractiveTest::StartWithUrls(std::wstring_view ini,
                                    const std::vector<std::wstring>& urls,
                                    std::wstring_view switches) {
  // Where the last test left the cursor, a tab may be about to appear.
  MoveTo({::GetSystemMetrics(SM_CXSCREEN) / 2,
          ::GetSystemMetrics(SM_CYSCREEN) / 2});
  chrome_->WriteIni(ini);
  launcher_ = chrome_->Launch(
      // Maximized, the window fits the screen at any scale.
      std::format(L"--remote-debugging-pipe --start-maximized {} {} {}",
                  ExtraSwitches(), switches, urls.front()),
      Client::kCrtPipes);
  devtools_.emplace(launcher_.to_chrome.get(), launcher_.from_chrome.get());
  ASSERT_FALSE(devtools_->Call("Browser.getVersion").empty());
  for (size_t i = 1; i < urls.size(); ++i) {
    devtools_->Call("Target.createTarget",
                    std::format(R"({{"url":"{}"}})", Narrow(urls[i])));
  }
  // Not through UI Automation: the first look at a page through it makes Chrome
  // keep the page's accessibility tree from then on.
  ASSERT_TRUE(WaitUntil([&] {
    const std::vector<ChromeProcess> browsers = chrome_->Browsers();
    if (browsers.empty()) {
      return false;
    }
    pid_ = browsers.front().pid;
    window_ = ChromeUi::MainWindow(pid_);
    return window_ && Pages().size() == urls.size();
  }));
  // Keys and, depending on a setting, the wheel go to the window in front.
  // Windows lets the process that sent the last input bring a window to the
  // front. A click would also do, but it makes Chrome++ look up the tab strip,
  // which some tests need it to do later for the first time.
  MoveTo(PagePoint());
  ::SetForegroundWindow(window_);
  ASSERT_TRUE(WaitUntil([&] {
    if (WaitUntil([&] { return ::GetForegroundWindow() == window_; }, 2s)) {
      return true;
    }
    std::cout << "In front of Chrome: " << ForegroundWindowText() << '\n';
    // Windows opens the Start menu by itself after a first sign-in.
    Press(VK_ESCAPE);
    if (const std::optional<POINT> point = UncoveredPagePoint(window_)) {
      Click(*point);
    }
    return false;
  })) << "In front: "
      << ForegroundWindowText() << "; Chrome: " << WindowStateText(window_);
  // In its first second in front, Chrome now and then loses a key: the keyboard
  // hook sees Windows peek at it, but never take it from the queue.
  std::this_thread::sleep_for(1500ms);
}

void InteractiveTest::Start(std::wstring_view ini,
                            std::initializer_list<std::wstring_view> titles) {
  std::vector<std::wstring> urls;
  for (std::wstring_view title : titles) {
    urls.push_back(Page(title));
  }
  StartWithUrls(ini, urls);
}

void InteractiveTest::Command(int id) const {
  ::PostMessageW(window_, WM_SYSCOMMAND, id, 0);
}

POINT InteractiveTest::PagePoint() const {
  RECT rect;
  ::GetWindowRect(window_, &rect);
  return Center(rect);
}

// A tab is named after its URL until its page sets the title. A new tab grows
// to its size, and tabs slide to their places when another one opens or closes.
// Chrome pauses that while another window covers it, so tabs that keep still
// can be on their way.
POINT InteractiveTest::StillTabPoint(std::wstring_view title,
                                     bool same_size) const {
  std::optional<Tab> tab;
  RECT last{};
  int still = 0;
  EXPECT_TRUE(WaitUntil([&] {
    const std::vector<Tab> tabs = ui_.Tabs(window_);
    const auto found = std::ranges::find_if(
        tabs, [&](const Tab& t) { return t.name.starts_with(title); });
    if (found == tabs.end()) {
      tab.reset();
      still = 0;
      return false;
    }
    tab = *found;
    const bool full_size =
        !same_size || std::ranges::all_of(tabs, [&](const Tab& t) {
          return SameSize(t.rect, tab->rect);
        });
    still = full_size && ::EqualRect(&tab->rect, &last) ? still + 1 : 0;
    last = tab->rect;
    // On a CI runner, the frames of a slide can be 150 ms apart.
    return still == 10;
  })) << Narrow(title);
  return tab ? Center(tab->rect) : POINT{};
}

POINT InteractiveTest::TabPoint(std::wstring_view title) const {
  return StillTabPoint(title, /*same_size=*/true);
}

POINT InteractiveTest::PinnedTabPoint(std::wstring_view title) const {
  return StillTabPoint(title, /*same_size=*/false);
}

POINT InteractiveTest::CloseButtonPoint(std::wstring_view title) const {
  const POINT tab = TabPoint(title);
  const std::optional<Tab> found = ui_.FindTab(window_, title);
  if (found) {
    for (const RECT& button : ui_.FindByClass(window_, L"TabCloseButton")) {
      const POINT point = Center(button);
      if (::PtInRect(&found->rect, point)) {
        return point;
      }
    }
  }
  ADD_FAILURE() << "No close button on " << Narrow(title);
  return tab;
}

Titles InteractiveTest::Pages() {
  const std::string targets = devtools_->Call("Target.getTargets");
  Titles titles;
  for (size_t at = targets.find(R"("targetId")"); at != std::string::npos;
       at = targets.find(R"("targetId")", at + 1)) {
    const size_t end = targets.find('}', at);
    const std::string_view target =
        std::string_view(targets).substr(at, end - at);
    if (target.contains(R"("type":"page")") &&
        !target.contains(R"("url":"devtools://)") &&
        // Parts of Chrome's own UI, such as a toolbar that is a page.
        !target.contains(".top-chrome/")) {
      titles.push_back(JsonString(target, "title"));
    }
  }
  std::ranges::sort(titles);
  return titles;
}

bool InteractiveTest::PagesBecome(const Titles& titles) {
  return WaitUntil([&] { return Pages() == titles; });
}

bool InteractiveTest::PagesStay(const Titles& titles) {
  std::this_thread::sleep_for(1s);
  // On a CI runner, a page can still be named after its URL then.
  if (PagesBecome(titles)) {
    return true;
  }
  std::cout << "Pages: " << devtools_->Call("Target.getTargets") << '\n';
  return false;
}

std::wstring InteractiveTest::Selected() const {
  for (const Tab& tab : ui_.Tabs(window_)) {
    if (tab.selected) {
      return tab.name;
    }
  }
  return {};
}

bool InteractiveTest::SelectedBecomes(std::wstring_view title) const {
  return WaitUntil([&] { return Selected().starts_with(title); });
}

std::optional<RECT> InteractiveTest::WaitFor(CONTROLTYPEID type,
                                             std::wstring_view name) const {
  std::optional<RECT> rect;
  WaitUntil([&] {
    for (HWND window : chrome_->Windows(pid_)) {
      rect = ui_.Find(window, type, name);
      if (rect) {
        return true;
      }
    }
    return false;
  });
  return rect;
}

void InteractiveTest::TypeAddress(std::wstring_view address) const {
  // The address bar can drop what is typed right after it takes the keyboard.
  EXPECT_TRUE(WaitUntil([&] {
    // With a web toolbar the address bar is part of a page and has no class.
    const bool web = ui_.FindByClass(window_, L"OmniboxViewViews").empty();
    Press({VK_CONTROL}, 'L');
    if (web) {
      std::this_thread::sleep_for(500ms);
    }
    Type(address);
    return WaitUntil(
        [&] {
          return (web ? ui_.FocusedText()
                      : ui_.FieldText(window_, L"OmniboxViewViews"))
              .starts_with(address);
        },
        2s);
  }));
}

std::optional<RECT> InteractiveTest::OpenFindBar(std::wstring_view text) const {
  Press({VK_CONTROL}, 'F');
  Type(text);
  std::optional<RECT> find;
  WaitUntil([&] {
    find = ui_.FocusedRect();
    return find.has_value();
  });
  return find;
}
