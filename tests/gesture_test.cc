#include "gesture.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace {

TEST(GestureRecognizerTest, ActivatesAfterTheDistanceThreshold) {
  GestureRecognizer recognizer;
  recognizer.Start(0, 0);
  EXPECT_FALSE(recognizer.Move(20, 0).activated);
  EXPECT_FALSE(recognizer.IsActive());

  const GestureMove move = recognizer.Move(21, 0);
  EXPECT_TRUE(move.activated);
  EXPECT_TRUE(recognizer.IsActive());
  EXPECT_TRUE(move.direction_changed);
  EXPECT_EQ(move.direction, 'R');
  EXPECT_EQ(move.pattern, "R");
  EXPECT_DOUBLE_EQ(move.total_distance, 21.0);
}

TEST(GestureRecognizerTest, ReplaysTheTrailBeforeActivation) {
  GestureRecognizer recognizer;
  recognizer.Start(0, 0);
  EXPECT_FALSE(recognizer.Move(15, 0).activated);

  const GestureMove move = recognizer.Move(15, 21);
  ASSERT_TRUE(move.activated);
  // Replaying with 0.7 * 20 = 14 px sees the right move and then the down
  // move; the displacement from the start alone would only have given "D".
  EXPECT_EQ(move.pattern, "RD");
}

TEST(GestureRecognizerTest, RequiresALongerTurnAfterALongSegment) {
  GestureRecognizer recognizer;
  recognizer.Start(0, 0);
  ASSERT_TRUE(recognizer.Move(25, 0).activated);

  // The turn threshold is 20 + 25 * 0.10 = 22.5 px.
  const GestureMove early = recognizer.Move(25, -21);
  EXPECT_FALSE(early.direction_changed);
  EXPECT_EQ(early.pattern, "R");

  const GestureMove turn = recognizer.Move(25, -23);
  EXPECT_TRUE(turn.direction_changed);
  EXPECT_EQ(turn.direction, 'U');
  EXPECT_EQ(turn.pattern, "RU");
}

TEST(GestureRecognizerTest, CapsTheAdaptiveTurnThreshold) {
  GestureRecognizer recognizer;
  recognizer.Start(0, 0);
  ASSERT_TRUE(recognizer.Move(1201, 0).activated);
  // 20 + 1201 * 0.10 would be 140.1 px, capped at 120 px.
  EXPECT_FALSE(recognizer.Move(1201, -110).direction_changed);

  const GestureMove turn = recognizer.Move(1201, -121);
  ASSERT_TRUE(turn.direction_changed);
  EXPECT_EQ(turn.pattern, "RU");
}

TEST(GestureRecognizerTest, FollowsSeveralTurns) {
  GestureRecognizer recognizer;
  recognizer.Start(0, 0);
  ASSERT_TRUE(recognizer.Move(50, 0).activated);
  ASSERT_TRUE(recognizer.Move(50, -50).direction_changed);
  ASSERT_TRUE(recognizer.Move(100, -50).direction_changed);
  ASSERT_TRUE(recognizer.Move(100, 0).direction_changed);
  EXPECT_EQ(recognizer.Pattern(), "RURD");
}

TEST(GestureRecognizerTest, EqualAxisDeltaCountsAsVertical) {
  GestureRecognizer down;
  down.Start(0, 0);
  const GestureMove down_move = down.Move(20, 20);
  ASSERT_TRUE(down_move.activated);
  EXPECT_EQ(down_move.pattern, "D");

  GestureRecognizer up;
  up.Start(0, 0);
  const GestureMove up_move = up.Move(20, -20);
  ASSERT_TRUE(up_move.activated);
  EXPECT_EQ(up_move.pattern, "U");
}

TEST(GestureRecognizerTest, ResetStartsOver) {
  GestureRecognizer recognizer;
  recognizer.Start(0, 0);
  ASSERT_TRUE(recognizer.Move(40, 0).activated);

  recognizer.Reset();
  EXPECT_FALSE(recognizer.IsActive());
  EXPECT_EQ(recognizer.Pattern(), "");

  recognizer.Start(100, 100);
  EXPECT_FALSE(recognizer.IsActive());
  const GestureMove move = recognizer.Move(100, 121);
  ASSERT_TRUE(move.activated);
  EXPECT_EQ(move.pattern, "D");
}

TEST(GestureBindingTest, DefaultsAreTheSixteenBuiltInGestures) {
  const std::vector<GestureBinding> bindings = DefaultGestureBindings();
  ASSERT_EQ(bindings.size(), 16u);
  const std::pair<std::string_view, GestureAction> expected[] = {
      {"L", GestureAction::kBack},
      {"R", GestureAction::kForward},
      {"U", GestureAction::kScrollUp},
      {"D", GestureAction::kScrollDown},
      {"UL", GestureAction::kSwitchLeftTab},
      {"UR", GestureAction::kSwitchRightTab},
      {"RU", GestureAction::kNewTab},
      {"RD", GestureAction::kRefresh},
      {"DL", GestureAction::kRestoreTab},
      {"DR", GestureAction::kCloseTab},
      {"LU", GestureAction::kCloseAllTabs},
      {"LD", GestureAction::kStopLoading},
      {"UD", GestureAction::kScrollToBottom},
      {"DU", GestureAction::kScrollToTop},
      {"LR", GestureAction::kCloseTab},
      {"RL", GestureAction::kRestoreTab},
  };
  for (const auto& [pattern, action] : expected) {
    const GestureBinding* binding = FindGestureBinding(bindings, pattern);
    ASSERT_NE(binding, nullptr) << std::string(pattern);
    EXPECT_EQ(binding->action, action);
  }
  EXPECT_EQ(FindGestureBinding(bindings, "L")->command_id, 33000);
  EXPECT_EQ(FindGestureBinding(bindings, "DR")->command_id, 34015);
  EXPECT_EQ(FindGestureBinding(bindings, "RD")->command_id, 33002);
  EXPECT_EQ(FindGestureBinding(bindings, "RU")->command_id, 34014);
  EXPECT_EQ(FindGestureBinding(bindings, "DL")->command_id, 34028);
  EXPECT_EQ(FindGestureBinding(bindings, "LD")->command_id, 33006);
  EXPECT_EQ(FindGestureBinding(bindings, "LU")->command_id, 0);
}

TEST(GestureBindingTest, ReadsPatternLettersAndArrows) {
  const std::optional<std::string> letters = ParseGesturePattern(L"lu");
  ASSERT_TRUE(letters.has_value());
  EXPECT_EQ(*letters, "LU");

  const std::optional<std::string> arrows =
      ParseGesturePattern(L" \u2190\u2191 ");
  ASSERT_TRUE(arrows.has_value());
  EXPECT_EQ(*arrows, "LU");

  EXPECT_FALSE(ParseGesturePattern(L"").has_value());
  EXPECT_FALSE(ParseGesturePattern(L"LX").has_value());
  EXPECT_FALSE(ParseGesturePattern(L"L U").has_value());
}

TEST(GestureBindingTest, ParsesActions) {
  const std::optional<GestureBinding> back =
      ParseGestureBinding(L"DR", L"back");
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ(back->pattern, "DR");
  EXPECT_EQ(back->action, GestureAction::kBack);
  EXPECT_EQ(back->command_id, 33000);

  const std::optional<GestureBinding> kebab =
      ParseGestureBinding(L"LUR", L"zoom-in");
  ASSERT_TRUE(kebab.has_value());
  EXPECT_EQ(kebab->action, GestureAction::kZoomIn);
  EXPECT_EQ(kebab->command_id, 38001);

  const std::optional<GestureBinding> command =
      ParseGestureBinding(L"LUR", L"command:35023");
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(command->action, GestureAction::kCommand);
  EXPECT_EQ(command->command_id, 35023);

  const std::optional<GestureBinding> none =
      ParseGestureBinding(L"L", L"none");
  ASSERT_TRUE(none.has_value());
  EXPECT_EQ(none->action, GestureAction::kNone);

  EXPECT_FALSE(ParseGestureBinding(L"LX", L"back").has_value());
  EXPECT_FALSE(ParseGestureBinding(L"L", L"not-an-action").has_value());
  EXPECT_FALSE(ParseGestureBinding(L"L", L"command:0").has_value());
  EXPECT_FALSE(ParseGestureBinding(L"L", L"command:65536").has_value());
}

TEST(GestureBindingTest, AppliesOverridesAndAddsGestures) {
  const std::vector<IniEntry> overrides = {
      {L"RD", L"scrollDown"},
      {L"\u2190", L"none"},
      {L"LUR", L"command:35023"},
      {L"XYZ", L"back"},
      {L"R", L"not-an-action"},
      {L"RUL", L"zoom-in"},
  };
  const std::vector<GestureBinding> bindings = BuildGestureBindings(overrides);
  EXPECT_EQ(bindings.size(), 17u);

  const GestureBinding* rd = FindGestureBinding(bindings, "RD");
  ASSERT_NE(rd, nullptr);
  EXPECT_EQ(rd->action, GestureAction::kScrollDown);
  EXPECT_EQ(rd->command_id, 0);

  EXPECT_TRUE(FindGestureBinding(bindings, "L") == nullptr);

  const GestureBinding* lur = FindGestureBinding(bindings, "LUR");
  ASSERT_NE(lur, nullptr);
  EXPECT_EQ(lur->action, GestureAction::kCommand);
  EXPECT_EQ(lur->command_id, 35023);

  // An invalid action leaves the default binding alone.
  const GestureBinding* r = FindGestureBinding(bindings, "R");
  ASSERT_NE(r, nullptr);
  EXPECT_EQ(r->action, GestureAction::kForward);
  EXPECT_EQ(r->command_id, 33001);

  const GestureBinding* zoom = FindGestureBinding(bindings, "RUL");
  ASSERT_NE(zoom, nullptr);
  EXPECT_EQ(zoom->action, GestureAction::kZoomIn);
  EXPECT_EQ(zoom->command_id, 38001);
}

TEST(GestureBindingTest, NamesBindingsForLogs) {
  const std::optional<GestureBinding> close_tab =
      ParseGestureBinding(L"DR", L"closeTab");
  ASSERT_TRUE(close_tab.has_value());
  EXPECT_EQ(GestureActionName(*close_tab), L"closeTab");

  const std::optional<GestureBinding> command =
      ParseGestureBinding(L"LUR", L"command:35023");
  ASSERT_TRUE(command.has_value());
  EXPECT_EQ(GestureActionName(*command), L"command:35023");

  EXPECT_EQ(GesturePatternText("DR"), L"\u2193\u2192");
}

}  // namespace
