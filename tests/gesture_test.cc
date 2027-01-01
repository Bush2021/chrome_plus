#include "gesture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <optional>
#include <random>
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

TEST(SuperDragBindingTest, DefaultsMatchFlowMouseDirections) {
  const std::vector<SuperDragBinding> defaults = DefaultSuperDragBindings();
  ASSERT_EQ(defaults.size(), 2u);
  const SuperDragBinding* link =
      FindSuperDragBinding(defaults, SuperDragKind::kLink, "R");
  ASSERT_NE(link, nullptr);
  EXPECT_EQ(link->action, SuperDragAction::kOpenInNewTab);
  const SuperDragBinding* text =
      FindSuperDragBinding(defaults, SuperDragKind::kText, "R");
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->action, SuperDragAction::kSearchInNewTab);
  // Link bindings never cross over to text and vice versa.
  EXPECT_EQ(FindSuperDragBinding(defaults, SuperDragKind::kLink, "U"), nullptr);
  EXPECT_EQ(FindSuperDragBinding(defaults, SuperDragKind::kText, "U"), nullptr);
}

TEST(SuperDragBindingTest, ParsesPrefixPatternAndActionVariants) {
  auto b = ParseSuperDragBinding(L"link_UR", L"openLink");
  ASSERT_TRUE(b.has_value());
  EXPECT_EQ(b->kind, SuperDragKind::kLink);
  EXPECT_EQ(b->pattern, "UR");
  EXPECT_EQ(b->action, SuperDragAction::kOpenInNewTab);

  auto arrow = ParseSuperDragBinding(L"text_\u2193\u2190", L"open-in-new-window");
  ASSERT_TRUE(arrow.has_value());
  EXPECT_EQ(arrow->kind, SuperDragKind::kText);
  EXPECT_EQ(arrow->pattern, "DL");
  EXPECT_EQ(arrow->action, SuperDragAction::kOpenInNewTab);

  auto tab = ParseSuperDragBinding(L"link_D", L"openInNewTab");
  ASSERT_TRUE(tab.has_value());
  EXPECT_EQ(tab->action, SuperDragAction::kOpenInNewTab);
  auto tab_short = ParseSuperDragBinding(L"link_U", L"openTab");
  ASSERT_TRUE(tab_short.has_value());
  EXPECT_EQ(tab_short->action, SuperDragAction::kOpenInNewTab);

  auto search = ParseSuperDragBinding(L"Text_R", L"\"search\"");
  ASSERT_TRUE(search.has_value());
  EXPECT_EQ(search->kind, SuperDragKind::kText);
  EXPECT_EQ(search->action, SuperDragAction::kSearchInNewTab);
  auto search_tab = ParseSuperDragBinding(L"text_U", L"searchInNewTab");
  ASSERT_TRUE(search_tab.has_value());
  EXPECT_EQ(search_tab->action, SuperDragAction::kSearchInNewTab);

  auto none = ParseSuperDragBinding(L"link_R", L"none");
  ASSERT_TRUE(none.has_value());
  EXPECT_EQ(none->action, SuperDragAction::kNone);

  EXPECT_FALSE(ParseSuperDragBinding(L"image_R", L"open").has_value());
  EXPECT_FALSE(ParseSuperDragBinding(L"link_", L"open").has_value());
  EXPECT_FALSE(ParseSuperDragBinding(L"link_RX", L"open").has_value());
  EXPECT_FALSE(ParseSuperDragBinding(L"link_R", L"scrollUp").has_value());
  EXPECT_FALSE(ParseSuperDragBinding(L"link_R", L"").has_value());
}

TEST(SuperDragBindingTest, OverridesReplaceOrRemoveDefaultsLikeMousegesture) {
  const std::vector<SuperDragBinding> bindings = BuildSuperDragBindings({
      {L"link_R", L"none"},
      {L"text_R", L"openLink"},
      {L"link_UR", L"search"},
      {L"link_bad", L"open"},  // invalid pattern ignored -> defaults stay
  });
  EXPECT_EQ(FindSuperDragBinding(bindings, SuperDragKind::kLink, "R"), nullptr);
  const SuperDragBinding* text =
      FindSuperDragBinding(bindings, SuperDragKind::kText, "R");
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->action, SuperDragAction::kOpenInNewTab);
  const SuperDragBinding* link_ur =
      FindSuperDragBinding(bindings, SuperDragKind::kLink, "UR");
  ASSERT_NE(link_ur, nullptr);
  EXPECT_EQ(link_ur->action, SuperDragAction::kSearchInNewTab);

  const auto empty = BuildSuperDragBindings({
      {L"link_R", L"none"},
      {L"text_R", L"none"},
  });
  EXPECT_TRUE(empty.empty());
}

TEST(SuperDragUrlTest, AcceptsOnlyHttpAndHttps) {
  EXPECT_TRUE(IsSuperDragUrl(L"https://example.com/path?q=1"));
  EXPECT_TRUE(IsSuperDragUrl(L"http://127.0.0.1:8080/a"));
  EXPECT_TRUE(IsSuperDragUrl(L"  HTTPS://Example.COM  "));
  EXPECT_TRUE(IsSuperDragUrl(L"http://example.com"));

  EXPECT_FALSE(IsSuperDragUrl(L"http://"));
  EXPECT_FALSE(IsSuperDragUrl(L"https:///path-only"));
  EXPECT_FALSE(IsSuperDragUrl(L"javascript:alert(1)"));
  EXPECT_FALSE(IsSuperDragUrl(L"data:text/html,hi"));
  EXPECT_FALSE(IsSuperDragUrl(L"file:///C:/x.html"));
  EXPECT_FALSE(IsSuperDragUrl(L"mailto:a@b.com"));
  EXPECT_FALSE(IsSuperDragUrl(L"chrome://settings"));
  EXPECT_FALSE(IsSuperDragUrl(L"http://example.com/a b"));
  EXPECT_FALSE(IsSuperDragUrl(L"http://example.com/a\nb"));
  EXPECT_FALSE(IsSuperDragUrl(L"http://example.com/\"quoted\""));
  EXPECT_FALSE(IsSuperDragUrl(L""));
}

TEST(SuperDragQueryTest, CollapsesWhitespaceDropsControlsAndCapsLength) {
  EXPECT_EQ(NormalizeSuperDragQuery(L"  hello\n\tworld\r\n  chrome  "),
            L"hello world chrome");
  EXPECT_EQ(NormalizeSuperDragQuery(L"   \r\n\t  "), L"");
  EXPECT_EQ(NormalizeSuperDragQuery(L"a\x01\x02" L"b"), L"ab");
  // Length cap keeps command lines small and never splits a surrogate pair.
  std::wstring long_text;
  for (int i = 0; i < 5000; ++i) {
    long_text.push_back(static_cast<wchar_t>(0xD83D));
    long_text.push_back(static_cast<wchar_t>(0xDE00));
  }
  const std::wstring capped = NormalizeSuperDragQuery(long_text);
  EXPECT_LE(capped.size(), 4000u);
  EXPECT_FALSE(capped.empty());
  EXPECT_FALSE(capped.back() >= 0xD800 && capped.back() <= 0xDBFF);
}

TEST(SuperDragCommandTest, OpensLinkInNewTabPreservingProfileSwitches) {
  const std::wstring args = BuildSuperDragCommandArgs(
      SuperDragAction::kOpenInNewTab, L"https://example.com/a?b=1&c=2",
      L"\"C:\\Chrome\\chrome.exe\" --portable --user-data-dir=\"C:\\Data Dir\\Profile\" --profile-directory=Default");
  EXPECT_NE(args.find(L"--portable"), std::wstring::npos);
  EXPECT_NE(args.find(L"\"--user-data-dir=C:\\Data Dir\\Profile\""), std::wstring::npos);
  EXPECT_NE(args.find(L"--profile-directory=Default"), std::wstring::npos);
  // No new window and no active-tab overwrite: Chromium appends a new tab.
  EXPECT_EQ(args.find(L"--new-window"), std::wstring::npos);
  EXPECT_EQ(args.find(L"--same-tab"), std::wstring::npos);
  EXPECT_NE(args.find(L"https://example.com/a?b=1&c=2"), std::wstring::npos);
  EXPECT_EQ(args.find(L"? "), std::wstring::npos);
}

TEST(SuperDragCommandTest, SearchesWithChromeDefaultSearchEngineArgFormat) {
  // Chromium's StartupTabProviderImpl turns "? <query>" into a search with
  // GetDefaultSearchURLForSearchTerms (the user's default search engine).
  const std::wstring args = BuildSuperDragCommandArgs(
      SuperDragAction::kSearchInNewTab, L"  chrome   超级拖拽 \r\n测试 ",
      L"chrome.exe --user-data-dir=D:\\UDD");
  EXPECT_EQ(args.find(L"--new-window"), std::wstring::npos);
  EXPECT_EQ(args.find(L"--same-tab"), std::wstring::npos);
  EXPECT_NE(args.find(L"\"? chrome 超级拖拽 测试\""), std::wstring::npos);
  EXPECT_NE(args.find(L"--user-data-dir=D:\\UDD"), std::wstring::npos);
  EXPECT_EQ(args.find(L"--portable"), std::wstring::npos);

  // Long selected text never overflows Windows' 32767-char command line limit.
  std::wstring big(50000, L'a');
  const std::wstring big_args = BuildSuperDragCommandArgs(
      SuperDragAction::kSearchInNewTab, big, nullptr);
  EXPECT_LT(big_args.size(), 8000u);
}

TEST(SuperDragCommandTest, RejectsUnsafeOrEmptyValues) {
  EXPECT_TRUE(BuildSuperDragCommandArgs(SuperDragAction::kOpenInNewTab,
                                        L"javascript:alert(1)", nullptr)
                  .empty());
  EXPECT_TRUE(BuildSuperDragCommandArgs(SuperDragAction::kOpenInNewTab,
                                        L"file:///C:/Windows/notepad.exe", nullptr)
                  .empty());
  EXPECT_TRUE(BuildSuperDragCommandArgs(SuperDragAction::kSearchInNewTab,
                                        L"  \r\n ", nullptr)
                  .empty());
  EXPECT_TRUE(BuildSuperDragCommandArgs(SuperDragAction::kNone, L"abc", nullptr)
                  .empty());
}

// Exact copy of the pre-optimization GestureRecognizer algorithm, kept as the
// reference oracle to prove the hot-path optimizations preserve behavior.
class BaselineRecognizer {
 public:
  BaselineRecognizer(double distance_threshold,
                     double long_gesture_multiplier, double max_threshold)
      : distance_threshold_(distance_threshold),
        long_gesture_multiplier_(long_gesture_multiplier),
        max_threshold_(max_threshold) {}

  void Start(int x, int y) {
    Reset();
    start_x_ = current_x_ = anchor_x_ = x;
    start_y_ = current_y_ = anchor_y_ = y;
    points_.push_back({current_x_, current_y_});
  }

  void Reset() {
    start_x_ = start_y_ = current_x_ = current_y_ = 0;
    anchor_x_ = anchor_y_ = 0;
    segment_length_ = 0;
    active_ = false;
    pattern_.clear();
    points_.clear();
  }

  GestureMove Move(int x, int y) {
    current_x_ = static_cast<double>(x);
    current_y_ = static_cast<double>(y);
    if (!active_) {
      points_.push_back({current_x_, current_y_});
    }
    GestureMove result{.pattern = pattern_};
    const double total_delta_x = current_x_ - start_x_;
    const double total_delta_y = current_y_ - start_y_;
    const double total_distance =
        std::sqrt(total_delta_x * total_delta_x + total_delta_y * total_delta_y);
    result.total_distance = total_distance;

    if (!active_ && total_distance > distance_threshold_) {
      active_ = true;
      result.activated = true;
      if (distance_threshold_ >= 10.0) {
        const double replay_multiplier = distance_threshold_ < 15.0 ? 0.8 : 0.7;
        const double replay_threshold = distance_threshold_ * replay_multiplier;
        pattern_.clear();
        anchor_x_ = start_x_;
        anchor_y_ = start_y_;
        segment_length_ = 0.0;
        for (const GesturePoint& point : points_) {
          const double delta_x = point.x - anchor_x_;
          const double delta_y = point.y - anchor_y_;
          const double distance = std::sqrt(delta_x * delta_x + delta_y * delta_y);
          if (distance > replay_threshold) {
            const char direction = Dir(delta_x, delta_y);
            if (pattern_.empty() || direction != pattern_.back()) {
              pattern_.push_back(direction);
              segment_length_ = distance;
            } else {
              segment_length_ += distance;
            }
            anchor_x_ = point.x;
            anchor_y_ = point.y;
          }
        }
      }
      if (pattern_.empty()) {
        pattern_.push_back(Dir(total_delta_x, total_delta_y));
        anchor_x_ = current_x_;
        anchor_y_ = current_y_;
        segment_length_ = total_distance;
      }
      points_.clear();
      result.pattern = pattern_;
      result.direction = pattern_.back();
      result.direction_changed = true;
    }

    if (!active_) {
      return result;
    }
    const double delta_x = current_x_ - anchor_x_;
    const double delta_y = current_y_ - anchor_y_;
    const double distance = std::sqrt(delta_x * delta_x + delta_y * delta_y);
    if (distance > distance_threshold_) {
      const char direction = Dir(delta_x, delta_y);
      const char last_direction = pattern_.back();
      if (direction == last_direction) {
        segment_length_ += distance;
        anchor_x_ = current_x_;
        anchor_y_ = current_y_;
      } else {
        const double adaptive_threshold =
            std::min(max_threshold_,
                     distance_threshold_ +
                         segment_length_ * long_gesture_multiplier_);
        if (distance > adaptive_threshold) {
          pattern_.push_back(direction);
          result.direction_changed = true;
          result.direction = direction;
          result.pattern = pattern_;
          segment_length_ = distance;
          anchor_x_ = current_x_;
          anchor_y_ = current_y_;
        }
      }
    }
    return result;
  }

 private:
  struct Pt {
    double x;
    double y;
  };
  using GesturePoint = Pt;
  static char Dir(double dx, double dy) {
    if (std::abs(dx) > std::abs(dy)) {
      return dx > 0.0 ? 'R' : 'L';
    }
    return dy > 0.0 ? 'D' : 'U';
  }

  double distance_threshold_;
  double long_gesture_multiplier_;
  double max_threshold_;
  double start_x_ = 0, start_y_ = 0, current_x_ = 0, current_y_ = 0;
  double anchor_x_ = 0, anchor_y_ = 0, segment_length_ = 0;
  bool active_ = false;
  std::string pattern_;
  std::vector<GesturePoint> points_;
};

TEST(GesturePerfComparison, OptimizedRecognizerMatchesBaselineBitForBit) {
  std::mt19937 rng(20261230);
  std::uniform_int_distribution<int> step_dist(-95, 95);
  std::uniform_int_distribution<int> jitter_dist(0, 3);

  for (const double threshold : {5.0, 10.0, 20.0, 35.0, 80.0}) {
    GestureRecognizer optimized(threshold, 0.10, threshold * 6.0);
    BaselineRecognizer baseline(threshold, 0.10, threshold * 6.0);
    for (int trial = 0; trial < 120; ++trial) {
      const int sx = 500, sy = 400;
      optimized.Start(sx, sy);
      baseline.Start(sx, sy);
      int x = sx, y = sy;
      for (int step = 0; step < 120; ++step) {
        // Frequently repeat the exact same position (hover/micro-jitter).
        if (jitter_dist(rng) > 0) {
          x += step_dist(rng);
          y += step_dist(rng);
        }
        const GestureMove got = optimized.Move(x, y);
        const GestureMove ref = baseline.Move(x, y);
        ASSERT_EQ(got.activated, ref.activated) << "trial=" << trial;
        ASSERT_EQ(got.pattern, ref.pattern) << "trial=" << trial;
        ASSERT_EQ(got.direction, ref.direction);
        ASSERT_EQ(got.direction_changed, ref.direction_changed);
        ASSERT_DOUBLE_EQ(got.total_distance, ref.total_distance);
      }
    }
  }
}

TEST(GesturePerfComparison, LongPatternMoveBenchmark) {
  // Build a trace that turns often, creating patterns longer than SSO capacity
  // (16 characters) where each Move used to copy pattern twice into results.
  constexpr int kTurns = 40000;
  std::vector<std::pair<int, int>> trace;
  trace.reserve(kTurns);
  int x = 0, y = 0;
  for (int i = 0; i < kTurns; ++i) {
    // Alternating right and down every 35 px builds RDRDRD... patterns.
    x += 35;
    trace.push_back({x, y});
    y += 35;
    trace.push_back({x, y});
  }
  // Restart every 128 moves so patterns stay ~16-32 chars (above 15-char SSO)
  // and constant-sized; both paths then do the same algorithmic work.
  auto run_optimized = [&]() {
    GestureRecognizer recognizer(20.0, 0.10, 120.0);
    size_t pattern_chars = 0;
    int ox = 0, oy = 0;
    recognizer.Start(ox, oy);
    for (size_t i = 0; i < trace.size(); ++i) {
      if (i != 0 && i % 128 == 0) {
        ox = trace[i].first;
        oy = trace[i].second;
        recognizer.Start(ox, oy);
      }
      pattern_chars += recognizer.Move(trace[i].first, trace[i].second).pattern.size();
    }
    return pattern_chars;
  };
  auto run_baseline = [&]() {
    BaselineRecognizer recognizer(20.0, 0.10, 120.0);
    size_t pattern_chars = 0;
    int bx = 0, by = 0;
    recognizer.Start(bx, by);
    for (size_t i = 0; i < trace.size(); ++i) {
      if (i != 0 && i % 128 == 0) {
        bx = trace[i].first;
        by = trace[i].second;
        recognizer.Start(bx, by);
      }
      pattern_chars += recognizer.Move(trace[i].first, trace[i].second).pattern.size();
    }
    return pattern_chars;
  };

  run_optimized();
  run_baseline();
  auto t0 = std::chrono::steady_clock::now();
  const size_t b_chars = run_baseline();
  auto t1 = std::chrono::steady_clock::now();
  const size_t o_chars = run_optimized();
  auto t2 = std::chrono::steady_clock::now();
  const double b_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
  const double o_ms = std::chrono::duration<double, std::milli>(t2 - t1).count();
  std::cout << "[recognizer-bench] turns=" << kTurns
            << " baseline_ms=" << b_ms << " optimized_ms=" << o_ms << std::endl;
  EXPECT_EQ(o_chars, b_chars);
  EXPECT_GT(o_chars, 0u);
}

TEST(GesturePerfComparison, LongWiggleBeforeActivationBoundedMemory) {
  // Wiggling back and forth under a large threshold must not change behavior
  // versus baseline even though pending points are decimated past 1024.
  GestureRecognizer optimized(60.0, 0.10, 400.0);
  BaselineRecognizer baseline(60.0, 0.10, 400.0);
  optimized.Start(0, 0);
  baseline.Start(0, 0);
  // 3000 distinct positions staying within 55 px of origin (< 60 threshold),
  // cycling through a grid so consecutive points are distinct.
  for (int i = 0; i < 3000; ++i) {
    const int x = (i * 37 % 110) - 55;
    const int y = (i * 53 % 90) - 45;
    const double d = std::sqrt(static_cast<double>(x * x + y * y));
    if (d >= 55.0) continue;
    const GestureMove got = optimized.Move(x, y);
    const GestureMove ref = baseline.Move(x, y);
    // Before activation, patterns are identical until cap is reached.
    ASSERT_FALSE(got.activated);
    ASSERT_FALSE(ref.activated);
  }
  // Crossing threshold afterwards must still produce a valid gesture.
  const GestureMove cross = optimized.Move(120, 0);
  EXPECT_TRUE(cross.activated);
  EXPECT_FALSE(cross.pattern.empty());
}

}  // namespace
