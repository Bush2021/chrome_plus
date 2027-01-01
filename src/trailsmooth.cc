#include "trailsmooth.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr double kTwoPi = 6.28318530717958647692;
constexpr double kEpsilon = 1e-6;

double Distance(TrailPoint a, TrailPoint b) {
  const double dx = a.x - b.x;
  const double dy = a.y - b.y;
  return std::sqrt(dx * dx + dy * dy);
}

CubicSegment QuadraticToCubic(TrailPoint start, TrailPoint control,
                              TrailPoint end) {
  constexpr double kTwoThirds = 2.0 / 3.0;
  CubicSegment seg;
  seg.x1 = start.x;
  seg.y1 = start.y;
  seg.c1x = start.x + (control.x - start.x) * kTwoThirds;
  seg.c1y = start.y + (control.y - start.y) * kTwoThirds;
  seg.c2x = end.x + (control.x - end.x) * kTwoThirds;
  seg.c2y = end.y + (control.y - end.y) * kTwoThirds;
  seg.x = end.x;
  seg.y = end.y;
  return seg;
}

}  // namespace

void OneEuroFilter::Configure(double min_cutoff_hz, double beta,
                              double dcutoff_hz) {
  min_cutoff_hz_ = min_cutoff_hz > 0.0 ? min_cutoff_hz : 1.0;
  beta_ = beta > 0.0 ? beta : 0.0;
  dcutoff_hz_ = dcutoff_hz > 0.0 ? dcutoff_hz : 1.0;
}

void OneEuroFilter::Reset() {
  initialized_ = false;
  last_time_ms_ = 0.0;
  raw_x_ = filt_x_ = deriv_x_ = 0.0;
  raw_y_ = filt_y_ = deriv_y_ = 0.0;
}

double OneEuroFilter::Alpha(double cutoff_hz, double dt_seconds) {
  const double tau = 1.0 / (kTwoPi * cutoff_hz);
  return 1.0 / (1.0 + tau / dt_seconds);
}

TrailPoint OneEuroFilter::Filter(double x, double y, double time_ms) {
  if (!initialized_) {
    initialized_ = true;
    last_time_ms_ = time_ms;
    raw_x_ = filt_x_ = x;
    raw_y_ = filt_y_ = y;
    deriv_x_ = deriv_y_ = 0.0;
    return {x, y};
  }

  double dt = (time_ms - last_time_ms_) * 0.001;
  if (time_ms > last_time_ms_) {
    last_time_ms_ = time_ms;
  }
  // Coarse timers or batched mouse packets can share a timestamp. A small floor
  // avoids divide-by-zero and extreme derivative spikes without lagging normal
  // 1000 Hz mice (1 ms per packet).
  if (dt < 0.0005) {
    dt = 0.0005;
  } else if (dt > 1.0) {
    dt = 1.0;
  }

  const double dx = (x - raw_x_) / dt;
  const double dy = (y - raw_y_) / dt;
  const double a_d = Alpha(dcutoff_hz_, dt);
  const double dx_hat = a_d * dx + (1.0 - a_d) * deriv_x_;
  const double dy_hat = a_d * dy + (1.0 - a_d) * deriv_y_;

  const double cutoff_x = min_cutoff_hz_ + beta_ * std::abs(dx_hat);
  const double cutoff_y = min_cutoff_hz_ + beta_ * std::abs(dy_hat);
  const double a_x = Alpha(cutoff_x, dt);
  const double a_y = Alpha(cutoff_y, dt);
  const double fx = a_x * x + (1.0 - a_x) * filt_x_;
  const double fy = a_y * y + (1.0 - a_y) * filt_y_;

  raw_x_ = x;
  raw_y_ = y;
  deriv_x_ = dx_hat;
  deriv_y_ = dy_hat;
  filt_x_ = fx;
  filt_y_ = fy;
  return {fx, fy};
}

void TrailPath::Reset(double start_x, double start_y, double stroke_width_px) {
  if (points_.capacity() < kMaxStoredPoints) {
    points_.reserve(kMaxStoredPoints);
  }
  points_.clear();
  origin_ = {start_x, start_y};
  tip_ = origin_;
  points_.push_back(origin_);
  filter_.Configure(kMinCutoffHz, kBeta, kDCutoffHz);
  filter_.Reset();
  min_spacing_px_ = std::max(1.5, stroke_width_px * 0.45);
  raw_x_ = start_x;
  raw_y_ = start_y;
  last_input_ms_ = 0.0;
  has_input_ = false;
  needs_catchup_ = false;
  catchup_steps_ = 0;
}

bool TrailPath::PushFiltered(double fx, double fy) {
  const double from_last = Distance(points_.back(), {fx, fy});
  if (from_last >= min_spacing_px_) {
    points_.push_back({fx, fy});
    KeepBounded();
    tip_ = {fx, fy};
    return true;
  }
  if (Distance(tip_, {fx, fy}) < 0.01) {
    return false;
  }
  tip_ = {fx, fy};
  return true;
}

void TrailPath::KeepBounded() {
  // Halve interior density in place when full; origin is always kept and `tip_`
  // is not stored here, so the curve never loses where it currently ends.
  if (points_.size() <= kMaxStoredPoints) {
    return;
  }
  size_t write = 1;
  for (size_t read = 2; read + 1 < points_.size(); read += 2) {
    if (write != read) {
      points_[write] = points_[read];
    }
    ++write;
  }
  points_.resize(write);
}

bool TrailPath::Add(double raw_x, double raw_y, double time_ms) {
  if (!std::isfinite(raw_x) || !std::isfinite(raw_y) ||
      !std::isfinite(time_ms)) {
    return false;
  }
  raw_x_ = raw_x;
  raw_y_ = raw_y;
  last_input_ms_ = time_ms;
  has_input_ = true;
  needs_catchup_ = true;
  catchup_steps_ = 0;

  const TrailPoint filtered = filter_.Filter(raw_x, raw_y, time_ms);
  return PushFiltered(filtered.x, filtered.y);
}

bool TrailPath::CatchUp(double time_ms, bool* done) {
  bool local_done = true;
  if (!done) {
    done = &local_done;
  }
  *done = true;
  if (!has_input_ || !needs_catchup_) {
    return false;
  }
  const TrailPoint filtered = filter_.Filter(raw_x_, raw_y_, time_ms);
  const double moved = Distance(tip_, filtered);
  tip_ = filtered;
  // Only promote into interior points if the cursor genuinely travelled far
  // from the last stored point during this pause.
  if (Distance(points_.back(), filtered) >= min_spacing_px_ * 2.0) {
    points_.push_back(filtered);
    KeepBounded();
  }

  ++catchup_steps_;
  const double remaining = Distance(tip_, {raw_x_, raw_y_});
  if (remaining <= kCatchUpTolerancePx || catchup_steps_ >= kMaxCatchUpSteps) {
    needs_catchup_ = false;
    *done = true;
  } else {
    *done = false;
  }
  return moved >= 0.01;
}

std::vector<TrailPoint> TrailPath::CurvePoints() const {
  std::vector<TrailPoint> result;
  result.reserve(points_.size() + 1);
  result.insert(result.end(), points_.begin(), points_.end());
  if (Distance(result.back(), tip_) > kEpsilon) {
    result.push_back(tip_);
  }
  return result;
}

SmoothCurve TrailPath::BuildCurve(const std::vector<TrailPoint>& points) {
  SmoothCurve curve;
  if (points.empty()) {
    return curve;
  }
  curve.start = points.front();
  const size_t count = points.size();
  if (count < 2) {
    return curve;
  }
  curve.segments.reserve(count - 1);

  if (count == 2) {
    const TrailPoint p0 = points[0];
    const TrailPoint p1 = points[1];
    curve.segments.push_back(
        {p0.x, p0.y, p0.x + (p1.x - p0.x) / 3.0, p0.y + (p1.y - p0.y) / 3.0,
         p0.x + (p1.x - p0.x) * (2.0 / 3.0), p0.y + (p1.y - p0.y) * (2.0 / 3.0),
         p1.x, p1.y});
    return curve;
  }

  TrailPoint current = points[0];
  for (size_t i = 1; i + 2 < count; ++i) {
    const TrailPoint control = points[i];
    const TrailPoint next = points[i + 1];
    const TrailPoint end{(control.x + next.x) * 0.5,
                         (control.y + next.y) * 0.5};
    curve.segments.push_back(QuadraticToCubic(current, control, end));
    current = end;
  }
  curve.segments.push_back(QuadraticToCubic(
      current, points[count - 2], points[count - 1]));
  return curve;
}
