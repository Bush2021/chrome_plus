#include "trailsmooth.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <numeric>
#include <limits>
#include <vector>

#include "gtest/gtest.h"

namespace {

double Distance(double x1, double y1, double x2, double y2) {
  return std::sqrt((x1 - x2) * (x1 - x2) + (y1 - y2) * (y1 - y2));
}

std::vector<TrailPoint> StraightLine(int count, double dx, double dy) {
  std::vector<TrailPoint> points;
  points.reserve(count);
  for (int i = 0; i < count; ++i) {
    points.push_back({dx * i, dy * i});
  }
  return points;
}

// Mean squared distance of sampled points along a curve from its ideal line,
// measured by sampling each Bezier segment densely.
double MeanSquareDeviationFromLine(const SmoothCurve& curve, double nx,
                                   double ny, double offset) {
  double sum = 0.0;
  int samples = 0;
  auto check = [&](double x, double y) {
    // Signed perpendicular distance to line with normal (nx, ny).
    const double d = x * nx + y * ny - offset;
    sum += d * d;
    ++samples;
  };
  for (const CubicSegment& seg : curve.segments) {
    for (int step = 0; step <= 10; ++step) {
      const double t = step / 10.0;
      const double u = 1.0 - t;
      const double x =
          u * u * u * seg.x1 + 3 * u * u * t * seg.c1x + 3 * u * t * t * seg.c2x +
          t * t * t * seg.x;
      const double y =
          u * u * u * seg.y1 + 3 * u * u * t * seg.c1y + 3 * u * t * t * seg.c2y +
          t * t * t * seg.y;
      check(x, y);
    }
  }
  return samples ? sum / samples : 0.0;
}

TEST(OneEuroFilterTest, ReducesSlowJitterWhileTrackingSlowDrift) {
  OneEuroFilter filter;
  filter.Configure(TrailPath::kMinCutoffHz, TrailPath::kBeta,
                   TrailPath::kDCutoffHz);
  TrailPoint last{};
  double raw_energy = 0.0;
  double filtered_energy = 0.0;
  for (int i = 0; i < 400; ++i) {
    // Slow horizontal drift (0.4 px per 8 ms tick) plus +-3 px vertical jitter.
    const double y = 100.0 + (i % 2 ? 3.0 : -3.0);
    last = filter.Filter(i * 0.4, y, i * 8.0);
    const double expected_y = 100.0;
    raw_energy += (y - expected_y) * (y - expected_y);
    filtered_energy += (last.y - expected_y) * (last.y - expected_y);
  }
  EXPECT_LT(filtered_energy, raw_energy * 0.25);
  // After settling, it stays inside the jitter envelope and tracks the line.
  EXPECT_NEAR(last.y, 100.0, 2.0);
  EXPECT_GT(last.x, 100.0);
}

TEST(OneEuroFilterTest, HandlesDuplicateAndBackwardsTimestampsSafely) {
  OneEuroFilter filter;
  filter.Reset();
  auto p0 = filter.Filter(10.0, 10.0, 100.0);
  EXPECT_DOUBLE_EQ(p0.x, 10.0);
  for (int i = 0; i < 20; ++i) {
    // Same timestamp repeatedly must not divide by zero or produce NaN.
    auto p = filter.Filter(10.0 + i, 20.0, 100.0);
    EXPECT_TRUE(std::isfinite(p.x));
    EXPECT_TRUE(std::isfinite(p.y));
  }
  auto p_back = filter.Filter(40.0, 20.0, 50.0);
  EXPECT_TRUE(std::isfinite(p_back.x));
  EXPECT_TRUE(std::isfinite(p_back.y));
}

TEST(OneEuroFilterTest, KeepsUpWithFastMovement) {
  OneEuroFilter filter;
  filter.Configure(TrailPath::kMinCutoffHz, TrailPath::kBeta,
                   TrailPath::kDCutoffHz);
  TrailPoint p{};
  for (int i = 0; i < 100; ++i) {
    p = filter.Filter(i * 20.0, i * 5.0, i * 8.0);
  }
  // Moving at 20 px per 8 ms, the filtered tip stays close to the raw cursor
  // rather than lagging far behind.
  EXPECT_LT(Distance(p.x, p.y, 99 * 20.0, 99 * 5.0), 80.0);
}

TEST(TrailPathTest, BoundsStoredPointsAndCurveSegmentsForLongGestures) {
  TrailPath path;
  path.Reset(0, 0, 5.0);
  constexpr int kSamples = 100000;
  // Dense oscillating motion with some long sweeps: worst case for point growth.
  for (int i = 1; i <= kSamples; ++i) {
    const double x = (i % 1000) * 2.0;
    const double y = std::sin(i * 0.37) * 80.0 + (i % 50) * 1.5;
    path.Add(x, y, i * 4.0);
    ASSERT_LE(path.StoredPointCount(), TrailPath::kMaxStoredPoints);
  }
  auto curve = TrailPath::BuildCurve(path.CurvePoints());
  EXPECT_LE(curve.segments.size(), TrailPath::kMaxStoredPoints);
}

TEST(TrailPathTest, HandlesTinyThresholdAndDuplicatePointsWithoutBlowup) {
  TrailPath path;
  // stroke_width 0 gives minimum spacing >= 1.5.
  path.Reset(10, 10, 0.0);
  for (int i = 0; i < 1000; ++i) {
    path.Add(10.0, 10.0, i);  // stationary input: filter and tip must not diverge
  }
  EXPECT_LE(path.StoredPointCount(), 2u);
  EXPECT_NEAR(path.CurvePoints().back().x, 10.0, 1e-6);
  EXPECT_NEAR(path.CurvePoints().back().y, 10.0, 1e-6);

  // Non-finite inputs are ignored rather than poisoning the curve.
  EXPECT_FALSE(path.Add(std::numeric_limits<double>::quiet_NaN(), 0.0, 2000));
  EXPECT_FALSE(path.Add(std::numeric_limits<double>::infinity(), 0.0, 2001));
  for (const auto& pt : path.CurvePoints()) {
    EXPECT_TRUE(std::isfinite(pt.x));
    EXPECT_TRUE(std::isfinite(pt.y));
  }
}

TEST(TrailPathTest, CatchUpConvergesToLastRawPointAndStops) {
  TrailPath path;
  path.Reset(0, 0, 5.0);
  // A fast flick away from the origin leaves the filter behind the cursor.
  path.Add(100, 0, 10.0);
  path.Add(200, 0, 18.0);
  path.Add(300, 0, 26.0);
  ASSERT_TRUE(path.NeedsCatchUp());
  double before = std::abs(path.CurvePoints().back().x - 300.0);

  bool done = false;
  double t = 26.0 + TrailPath::kCatchUpDelayMs;
  int steps = 0;
  while (!done) {
    path.CatchUp(t, &done);
    t += 16.0;
    ASSERT_LT(++steps, 30);  // must terminate on its own
  }
  EXPECT_FALSE(path.NeedsCatchUp());
  const TrailPoint tip = path.CurvePoints().back();
  EXPECT_NEAR(tip.x, 300.0, TrailPath::kCatchUpTolerancePx + 1e-6);
  EXPECT_NEAR(tip.y, 0.0, TrailPath::kCatchUpTolerancePx + 1e-6);
  double after = std::abs(tip.x - 300.0);
  EXPECT_LT(after, before);
  // Once converged, further CatchUp calls are no-ops.
  EXPECT_FALSE(path.CatchUp(t + 20.0, &done));
}

TEST(TrailCurveTest, BuildsExpectedSegmentCountsAndEndpoints) {
  EXPECT_TRUE(TrailPath::BuildCurve({}).segments.empty());

  auto single = TrailPath::BuildCurve({{5, 6}});
  EXPECT_TRUE(single.segments.empty());
  EXPECT_DOUBLE_EQ(single.start.x, 5.0);

  auto pair = TrailPath::BuildCurve({{0, 0}, {90, 30}});
  ASSERT_EQ(pair.segments.size(), 1u);
  EXPECT_DOUBLE_EQ(pair.segments[0].x1, 0.0);
  EXPECT_DOUBLE_EQ(pair.segments[0].x, 90.0);
  EXPECT_DOUBLE_EQ(pair.segments[0].y, 30.0);

  std::vector<TrailPoint> points = StraightLine(50, 3.0, -2.0);
  auto curve = TrailPath::BuildCurve(points);
  // Midpoint chain for n >= 3 has n - 3 midpoint segments plus the final segment.
  ASSERT_EQ(curve.segments.size(), points.size() - 2);
  EXPECT_DOUBLE_EQ(curve.segments.back().x, points.back().x);
  EXPECT_DOUBLE_EQ(curve.segments.back().y, points.back().y);
}

TEST(TrailCurveTest, CurveJoinsAreC1Continuous) {
  // Deliberately uneven spacing: C1 continuity must hold independent of spacing.
  const std::vector<TrailPoint> pts = {{0, 0}, {3, 40}, {15, 90}, {120, 140},
                                       {130, 10}, {200, -20}, {210, 150}};
  auto curve = TrailPath::BuildCurve(pts);
  ASSERT_GE(curve.segments.size(), 2u);
  for (size_t i = 0; i + 1 < curve.segments.size(); ++i) {
    const CubicSegment& a = curve.segments[i];
    const CubicSegment& b = curve.segments[i + 1];
    EXPECT_DOUBLE_EQ(a.x, b.x1);
    EXPECT_DOUBLE_EQ(a.y, b.y1);
    // End derivative of a: 3*(a.end - a.c2). Start derivative of b: 3*(b.c1 - b.x1).
    // (The constant factor 3 is common to both derivatives, so comparing the
    // unscaled vectors directly is exact.)
    EXPECT_NEAR(a.x - a.c2x, b.c1x - b.x1, 1e-9);
    EXPECT_NEAR(a.y - a.c2y, b.c1y - b.y1, 1e-9);
  }
}

TEST(TrailCurveTest, NeverOvershootsInputBoundingBoxAndStaysInsidePoints) {
  // Sharp zigzag where unsmoothed spline interpolation overshoots corners.
  std::vector<TrailPoint> pts;
  for (int i = 0; i < 40; ++i) {
    pts.push_back({(i % 2 ? 400.0 : 0.0), i * 10.0});
  }
  double min_x = 1e9, max_x = -1e9, min_y = 1e9, max_y = -1e9;
  for (const auto& p : pts) {
    min_x = (std::min)(min_x, p.x);
    max_x = (std::max)(max_x, p.x);
    min_y = (std::min)(min_y, p.y);
    max_y = (std::max)(max_y, p.y);
  }
  auto curve = TrailPath::BuildCurve(pts);
  for (const auto& seg : curve.segments) {
    for (int k = 0; k <= 50; ++k) {
      const double t = k / 50.0;
      const double u = 1.0 - t;
      const double x = u * u * u * seg.x1 + 3 * u * u * t * seg.c1x +
                       3 * u * t * t * seg.c2x + t * t * t * seg.x;
      const double y = u * u * u * seg.y1 + 3 * u * u * t * seg.c1y +
                       3 * u * t * t * seg.c2y + t * t * t * seg.y;
      EXPECT_GE(x, min_x - 1e-6);
      EXPECT_LE(x, max_x + 1e-6);
      EXPECT_GE(y, min_y - 1e-6);
      EXPECT_LE(y, max_y + 1e-6);
    }
  }
}

// Simulated hand-drawn horizontal gesture with sinusoidal tremor.
std::vector<TrailPoint> JitteryGesture(int count) {
  std::vector<TrailPoint> raw;
  raw.reserve(count);
  for (int i = 0; i < count; ++i) {
    const double x = i * 4.0;
    const double y = 300.0 + 2.6 * std::sin(i * 1.9) + 1.8 * std::cos(i * 3.7);
    raw.push_back({x, y});
  }
  return raw;
}

TEST(TrailSmoothnessComparison, NewCurveIsSmootherAndBoundedThanBaseline) {
  const std::vector<TrailPoint> raw = JitteryGesture(600);

  // Baseline: raw points directly into the curve builder (old DrawTrail input).
  auto baseline_curve = TrailPath::BuildCurve(raw);

  // Optimized: 1-euro filtered + spacing-bounded TrailPath.
  TrailPath path;
  path.Reset(raw.front().x, raw.front().y, 5.0);
  double t = 0.0;
  for (const auto& pt : raw) {
    path.Add(pt.x, pt.y, t);
    t += 8.0;
  }
  bool done = false;
  for (int i = 0; !done && i < 20; ++i) {
    t += 16.0;
    path.CatchUp(t, &done);
  }
  const auto curve_pts = path.CurvePoints();
  auto optimized_curve = TrailPath::BuildCurve(curve_pts);

  // Midpoint chain for n >= 3: n - 3 interior joins plus the closing segment.
  ASSERT_EQ(baseline_curve.segments.size(), raw.size() - 2);
  EXPECT_LT(optimized_curve.segments.size(), baseline_curve.segments.size());
  EXPECT_LE(optimized_curve.segments.size(), TrailPath::kMaxStoredPoints);

  const double baseline_dev =
      MeanSquareDeviationFromLine(baseline_curve, 0.0, 1.0, 300.0);
  const double optimized_dev =
      MeanSquareDeviationFromLine(optimized_curve, 0.0, 1.0, 300.0);
  std::cout << "[trail-smoothness] baseline_mse=" << baseline_dev
            << " optimized_mse=" << optimized_dev
            << " baseline_segments=" << baseline_curve.segments.size()
            << " optimized_segments=" << optimized_curve.segments.size()
            << std::endl;
  EXPECT_LT(optimized_dev, baseline_dev * 0.5);

  const auto& last_seg = optimized_curve.segments.back();
  EXPECT_NEAR(last_seg.x, raw.back().x, 8.0);
}

TEST(TrailPerformanceBenchmark, MeasuresTrailThroughputAndBoundedCost) {
  constexpr double kStepMs = 2.0;  // 500 Hz mouse

  std::vector<TrailPoint> raw;
  raw.reserve(12500);
  for (int i = 0; i < 12500; ++i) {
    raw.push_back({i * 0.5, 200.0 + 20.0 * std::sin(i * 0.03)});
  }

  auto t0 = std::chrono::steady_clock::now();
  std::vector<TrailPoint> baseline_points;
  size_t baseline_segments = 0;
  for (int rep = 0; rep < 30; ++rep) {
    baseline_points.clear();
    baseline_points.reserve(raw.size());
    for (const auto& p : raw) {
      if (baseline_points.empty() || baseline_points.back().x != p.x ||
          baseline_points.back().y != p.y) {
        baseline_points.push_back(p);
      }
    }
    baseline_segments += TrailPath::BuildCurve(baseline_points).segments.size();
  }
  auto t1 = std::chrono::steady_clock::now();

  size_t optimized_total_points = 0;
  size_t optimized_total_segments = 0;
  auto t2 = std::chrono::steady_clock::now();
  for (int rep = 0; rep < 30; ++rep) {
    TrailPath path;
    path.Reset(raw.front().x, raw.front().y, 5.0);
    double time_ms = 0.0;
    for (const auto& p : raw) {
      path.Add(p.x, p.y, time_ms);
      time_ms += kStepMs;
    }
    auto curve = TrailPath::BuildCurve(path.CurvePoints());
    optimized_total_points += path.StoredPointCount();
    optimized_total_segments += curve.segments.size();
  }
  auto t3 = std::chrono::steady_clock::now();

  const double baseline_ms =
      std::chrono::duration<double, std::milli>(t1 - t0).count();
  const double optimized_ms =
      std::chrono::duration<double, std::milli>(t3 - t2).count();
  std::cout << "[trail-bench] 30x12500 samples baseline_ms=" << baseline_ms
            << " optimized_ms=" << optimized_ms
            << " baseline_avg_segments=" << baseline_segments / 30.0
            << " optimized_avg_segments=" << optimized_total_segments / 30.0
            << " optimized_avg_points=" << optimized_total_points / 30.0
            << std::endl;

  EXPECT_LE(optimized_total_segments / 30,
            static_cast<size_t>(TrailPath::kMaxStoredPoints));
  EXPECT_LT(optimized_total_segments, baseline_segments / 2);
  EXPECT_LT(optimized_ms, 20000.0);
}

}  // namespace
