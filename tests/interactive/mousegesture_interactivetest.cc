#include <windows.h>

#include <chrono>
#include <initializer_list>

#include "chrome_ui.h"
#include "gtest/gtest.h"
#include "interactive_test.h"

using namespace std::chrono_literals;

namespace {

using MouseGestureTest = InteractiveTest;

constexpr int kStep = 80;

// Draws a right-button gesture over the page, moving to each waypoint in turn
// so the recognizer sees every direction.
void DragRightButton(POINT start, std::initializer_list<POINT> waypoints) {
  ButtonDown(start, Button::kRight);
  POINT at = start;
  for (const POINT waypoint : waypoints) {
    at = waypoint;
    MoveTo(at);
  }
  ButtonUp(at, Button::kRight);
}

TEST_F(MouseGestureTest, RightDragDownRightClosesTheTab) {
  Start(L"mouse_gesture=1\r\n", {L"One", L"Two"});
  const POINT page = PagePoint();
  const POINT down{page.x, page.y + kStep};
  const POINT right{page.x + kStep, page.y + kStep};
  DragRightButton(page, {down, right});
  EXPECT_TRUE(PagesBecome({"One"}));
}

TEST_F(MouseGestureTest, RightDragDownRightKeepsTheLastTab) {
  Start(L"mouse_gesture=1\r\n", {L"Only"});
  const POINT page = PagePoint();
  const POINT down{page.x, page.y + kStep};
  const POINT right{page.x + kStep, page.y + kStep};
  DragRightButton(page, {down, right});
  EXPECT_TRUE(WaitUntil([&] {
    const Titles pages = Pages();
    return pages.size() == 1 && pages.front() != "Only";
  }));
}

TEST_F(MouseGestureTest, PlainRightClickStillOpensThePageMenu) {
  StartWithUrls(
      L"mouse_gesture=1\r\n",
      {Page(L"One", L"<script>addEventListener('mousedown', () "
                      L"=> document.title = 'Pressed')</script>")});
  const POINT page = PagePoint();
  // On a CI runner, a page now and then gets no mouse events in its first
  // seconds.
  ASSERT_TRUE(WaitUntil([&] {
    Click(page);
    return WaitUntil([&] { return Selected().starts_with(L"Pressed"); }, 2s);
  }));
  Click(page, Button::kRight);
  EXPECT_TRUE(WaitUntil([&] { return ui_.MenuOpen(pid_, window_); }));
  Press(VK_ESCAPE);
}

TEST_F(MouseGestureTest, EscCancelsAnActiveGesture) {
  Start(L"mouse_gesture=1\r\n", {L"One", L"Two"});
  const POINT page = PagePoint();
  const POINT down{page.x, page.y + kStep};
  const POINT right{page.x + kStep, page.y + kStep};
  ButtonDown(page, Button::kRight);
  MoveTo(down);
  MoveTo(right);
  Press(VK_ESCAPE);
  ButtonUp(right, Button::kRight);
  EXPECT_TRUE(PagesStay({"One", "Two"}));
}

}  // namespace
