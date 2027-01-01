#ifndef CHROME_PLUS_SRC_TRAILSMOOTH_H_
#define CHROME_PLUS_SRC_TRAILSMOOTH_H_

#include <cstddef>
#include <vector>

// Pure trajectory smoothing and curve geometry for gesture trails. Has no Win32
// or GDI+ dependencies so the unit tests can exercise it directly.

struct TrailPoint {
  double x = 0.0;
  double y = 0.0;
};

// One cubic Bezier segment from (x1, y1) to (x, y) with controls c1 and c2.
struct CubicSegment {
  double x1 = 0.0;
  double y1 = 0.0;
  double c1x = 0.0;
  double c1y = 0.0;
  double c2x = 0.0;
  double c2y = 0.0;
  double x = 0.0;
  double y = 0.0;
};

struct SmoothCurve {
  TrailPoint start{};
  std::vector<CubicSegment> segments;
};

// The 1-euro filter (Casiez, Roussel, Vogel, 2012) in two dimensions, matching
// the low-pass filter FlowMouse uses on its gesture trails. Slow motion gets a
// low cutoff to remove hand jitter; fast motion raises the cutoff with `beta`
// so the curve keeps up with the pointer.
class OneEuroFilter {
 public:
  void Configure(double min_cutoff_hz, double beta, double dcutoff_hz);
  // Forgets previous samples; the next Filter() starts from its input.
  void Reset();

  TrailPoint Filter(double x, double y, double time_ms);

 private:
  static double Alpha(double cutoff_hz, double dt_seconds);

  double min_cutoff_hz_ = 5.0;
  double beta_ = 0.01;
  double dcutoff_hz_ = 1.0;
  bool initialized_ = false;
  double last_time_ms_ = 0.0;
  double raw_x_ = 0.0;
  double raw_y_ = 0.0;
  double filt_x_ = 0.0;
  double filt_y_ = 0.0;
  double deriv_x_ = 0.0;
  double deriv_y_ = 0.0;
};

// Turns raw pointer samples into a bounded set of curve points. A `tip` tracks
// the latest filtered position separately from stored interior points, so the
// drawn curve always reaches the cursor without storing near-duplicate samples.
class TrailPath {
 public:
  // FlowMouse's gesture-mode filter defaults.
  static constexpr double kMinCutoffHz = 5.0;
  static constexpr double kBeta = 0.01;
  static constexpr double kDCutoffHz = 1.0;

  static constexpr double kCatchUpDelayMs = 25.0;
  static constexpr double kCatchUpTolerancePx = 0.5;
  static constexpr int kMaxCatchUpSteps = 16;
  static constexpr size_t kMaxStoredPoints = 512;

  // `stroke_width_px` scales the minimum spacing between stored points.
  void Reset(double start_x, double start_y, double stroke_width_px);

  // Feeds one raw sample at monotonic `time_ms`. Returns whether the curve
  // moved by a visible amount.
  bool Add(double raw_x, double raw_y, double time_ms);

  // Advances the filter with the last raw sample to settle the tip onto the
  // cursor after a pause. Sets *done when settled (or after bounded steps).
  bool CatchUp(double time_ms, bool* done);

  [[nodiscard]] bool NeedsCatchUp() const { return needs_catchup_; }
  [[nodiscard]] double LastInputTime() const { return last_input_ms_; }
  [[nodiscard]] TrailPoint Origin() const { return origin_; }
  [[nodiscard]] size_t StoredPointCount() const { return points_.size(); }

  // Curve control points: origin, interior samples and the current tip.
  std::vector<TrailPoint> CurvePoints() const;

  // FlowMouse's midpoint quadratic curves converted to cubic Bezier segments.
  // Consecutive segments share the exact same tangent vector at every interior
  // midpoint join, and no segment leaves the control polygon's convex hull.
  static SmoothCurve BuildCurve(const std::vector<TrailPoint>& points);

 private:
  bool PushFiltered(double fx, double fy);
  void KeepBounded();

  OneEuroFilter filter_;
  std::vector<TrailPoint> points_;
  TrailPoint origin_{};
  TrailPoint tip_{};
  double raw_x_ = 0.0;
  double raw_y_ = 0.0;
  double last_input_ms_ = 0.0;
  double min_spacing_px_ = 2.0;
  bool has_input_ = false;
  bool needs_catchup_ = false;
  int catchup_steps_ = 0;
};

#endif  // CHROME_PLUS_SRC_TRAILSMOOTH_H_
