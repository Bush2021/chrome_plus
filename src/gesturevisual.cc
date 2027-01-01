#include "gesturevisual.h"

#include <windows.h>

#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>

#include "debuglog.h"
#include "trailsmooth.h"

namespace {

// FlowMouse's accent #4285f4, 5 logical pixels wide, and a dot at the origin.
// The stroke adds a soft halo, a gentle blue gradient and a small live tip dot.
constexpr BYTE kTrailRed = 0x42;
constexpr BYTE kTrailGreen = 0x85;
constexpr BYTE kTrailBlue = 0xf4;
constexpr BYTE kTipRed = 0x2b;
constexpr BYTE kTipGreen = 0x6c;
constexpr BYTE kTipBlue = 0xe0;
constexpr BYTE kOriginBlueRed = 0x5b;
constexpr BYTE kOriginBlueGreen = 0x9b;
constexpr BYTE kOriginBlueLight = 0xf8;
constexpr double kTrailWidth = 5.0;
constexpr double kOriginRadiusFactor = 1.2;
constexpr double kOriginRadiusMinimum = 4.0;
constexpr int kStrokePadding = 4;
// Initial slack around the stroke, doubled each time a gesture outgrows the
// surface, so long gestures do not recreate bitmaps on every mouse move.
constexpr double kSurfaceMarginLogical = 192.0;
// Cap drawing at roughly 70 frames a second while a frame timer guarantees the
// last throttled point is still painted even when the pointer stops moving.
constexpr double kMinDrawIntervalMs = 14.0;
constexpr UINT_PTR kFrameTimerId = 0x43504652;  // 'CPFR'
constexpr UINT kFramePollMs = 8;
// A topmost overlay must not outlive Chrome losing the foreground (Alt+Tab, the
// Windows key, etc.), or it would float above another program.
constexpr UINT_PTR kForegroundTimerId = 0x43505452;  // 'CPTR'
constexpr UINT kForegroundPollMs = 100;

constexpr wchar_t kOverlayClassName[] = L"ChromePlusGestureTrail";

struct TrailState {
  bool recording = false;
  bool visible = false;
  bool failed = false;
  bool dirty = false;
  HWND root = nullptr;
  RECT content_rect{};

  double stroke_width = kTrailWidth;
  double origin_radius = kOriginRadiusMinimum;
  int padding = kStrokePadding;
  int margin = static_cast<int>(kSurfaceMarginLogical);

  TrailPath path;

  RECT surface_rect{};
  int surface_width = 0;
  int surface_height = 0;
  HDC dc = nullptr;
  HBITMAP bitmap = nullptr;
  HGDIOBJ old_bitmap = nullptr;
  BYTE* bits = nullptr;

  HWND window = nullptr;
  double last_draw_ms = 0.0;
  RECT drawn_bounds{};
  bool has_drawn_bounds = false;
};

TrailState trail;
ULONG_PTR gdiplus_token = 0;
bool gdiplus_tried = false;
bool gdiplus_ready = false;

double MonotonicNowMs() {
  static const double frequency = [] {
    LARGE_INTEGER value{};
    ::QueryPerformanceFrequency(&value);
    return value.QuadPart ? static_cast<double>(value.QuadPart) : 1.0;
  }();
  LARGE_INTEGER counter{};
  ::QueryPerformanceCounter(&counter);
  return static_cast<double>(counter.QuadPart) * 1000.0 / frequency;
}

bool EnsureGdiplus() {
  if (gdiplus_tried) {
    return gdiplus_ready;
  }
  gdiplus_tried = true;
  Gdiplus::GdiplusStartupInput input;
  gdiplus_ready =
      Gdiplus::GdiplusStartup(&gdiplus_token, &input, nullptr) == Gdiplus::Ok;
  if (!gdiplus_ready) {
    DebugLog("Gesture trail: GDI+ could not start");
  }
  return gdiplus_ready;
}

LRESULT CALLBACK OverlayWndProc(HWND window, UINT message, WPARAM wParam,
                                LPARAM lParam);

bool RegisterOverlayClass() {
  static const bool registered = [] {
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = OverlayWndProc;
    window_class.hInstance =
        reinterpret_cast<HINSTANCE>(::GetModuleHandleW(nullptr));
    window_class.lpszClassName = kOverlayClassName;
    if (::RegisterClassExW(&window_class)) {
      return true;
    }
    return ::GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  }();
  return registered;
}

void DestroySurface() {
  if (trail.dc && trail.old_bitmap) {
    ::SelectObject(trail.dc, trail.old_bitmap);
  }
  if (trail.bitmap) {
    ::DeleteObject(trail.bitmap);
  }
  if (trail.dc) {
    ::DeleteDC(trail.dc);
  }
  trail.surface_rect = {};
  trail.surface_width = 0;
  trail.surface_height = 0;
  trail.dc = nullptr;
  trail.bitmap = nullptr;
  trail.old_bitmap = nullptr;
  trail.bits = nullptr;
}

void DestroyOverlay() {
  HWND window = trail.window;
  trail.window = nullptr;
  if (window && ::IsWindow(window)) {
    ::KillTimer(window, kFrameTimerId);
    ::KillTimer(window, kForegroundTimerId);
    ::DestroyWindow(window);
  }
  DestroySurface();
}

bool PaintAndPresent();

POINT ClampToContent(POINT pt) {
  if (pt.x < trail.content_rect.left) {
    pt.x = trail.content_rect.left;
  }
  if (pt.y < trail.content_rect.top) {
    pt.y = trail.content_rect.top;
  }
  if (pt.x > trail.content_rect.right - 1) {
    pt.x = trail.content_rect.right - 1;
  }
  if (pt.y > trail.content_rect.bottom - 1) {
    pt.y = trail.content_rect.bottom - 1;
  }
  return pt;
}

RECT RequiredRectFor(const std::vector<TrailPoint>& points) {
  if (points.empty()) {
    return trail.content_rect;
  }
  double min_x = points[0].x;
  double min_y = points[0].y;
  double max_x = min_x;
  double max_y = min_y;
  for (const TrailPoint& p : points) {
    min_x = (std::min)(min_x, p.x);
    min_y = (std::min)(min_y, p.y);
    max_x = (std::max)(max_x, p.x);
    max_y = (std::max)(max_y, p.y);
  }
  RECT rect{static_cast<LONG>(std::floor(min_x)) - trail.padding,
            static_cast<LONG>(std::floor(min_y)) - trail.padding,
            static_cast<LONG>(std::ceil(max_x)) + trail.padding + 1,
            static_cast<LONG>(std::ceil(max_y)) + trail.padding + 1};
  // Include the origin dot radius even if the curve has wandered far away.
  const POINT origin = ClampToContent({static_cast<LONG>(trail.path.Origin().x),
                                       static_cast<LONG>(trail.path.Origin().y)});
  const int origin_pad =
      static_cast<int>(std::ceil(trail.origin_radius)) + kStrokePadding;
  const int origin_left = origin.x - origin_pad;
  const int origin_top = origin.y - origin_pad;
  const int origin_right = origin.x + origin_pad + 1;
  const int origin_bottom = origin.y + origin_pad + 1;
  rect.left = (std::min)(rect.left, static_cast<LONG>(origin_left));
  rect.top = (std::min)(rect.top, static_cast<LONG>(origin_top));
  rect.right = (std::max)(rect.right, static_cast<LONG>(origin_right));
  rect.bottom = (std::max)(rect.bottom, static_cast<LONG>(origin_bottom));

  if (rect.left < trail.content_rect.left) rect.left = trail.content_rect.left;
  if (rect.top < trail.content_rect.top) rect.top = trail.content_rect.top;
  if (rect.right > trail.content_rect.right) rect.right = trail.content_rect.right;
  if (rect.bottom > trail.content_rect.bottom) rect.bottom = trail.content_rect.bottom;
  return rect;
}

RECT CoverRect() {
  const std::vector<TrailPoint> points = trail.path.CurvePoints();
  if (points.empty()) {
    return {};
  }
  RECT rect = RequiredRectFor(points);
  rect.left -= trail.margin;
  rect.top -= trail.margin;
  rect.right += trail.margin;
  rect.bottom += trail.margin;
  if (rect.left < trail.content_rect.left) rect.left = trail.content_rect.left;
  if (rect.top < trail.content_rect.top) rect.top = trail.content_rect.top;
  if (rect.right > trail.content_rect.right) rect.right = trail.content_rect.right;
  if (rect.bottom > trail.content_rect.bottom) rect.bottom = trail.content_rect.bottom;
  return rect;
}

bool RectInside(const RECT& outer, const RECT& inner) {
  return outer.left <= inner.left && outer.top <= inner.top &&
         outer.right >= inner.right && outer.bottom >= inner.bottom;
}

bool SameRect(const RECT& a, const RECT& b) {
  return a.left == b.left && a.top == b.top && a.right == b.right &&
         a.bottom == b.bottom;
}

RECT UnionNonEmpty(const RECT& a, bool has_a, const RECT& b) {
  if (!has_a) {
    return b;
  }
  RECT result{(std::min)(a.left, b.left), (std::min)(a.top, b.top),
              (std::max)(a.right, b.right), (std::max)(a.bottom, b.bottom)};
  return result;
}

Gdiplus::PointF ToSurface(double x, double y) {
  return Gdiplus::PointF(
      static_cast<Gdiplus::REAL>(x - trail.surface_rect.left),
      static_cast<Gdiplus::REAL>(y - trail.surface_rect.top));
}

bool DrawTrail(Gdiplus::Graphics& graphics, const SmoothCurve& curve) {
  if (curve.segments.empty()) {
    return true;
  }
  Gdiplus::GraphicsPath path;
  std::vector<Gdiplus::PointF> beziers;
  beziers.reserve(curve.segments.size() * 3 + 1);
  beziers.push_back(ToSurface(curve.start.x, curve.start.y));
  for (const CubicSegment& seg : curve.segments) {
    beziers.push_back(ToSurface(seg.c1x, seg.c1y));
    beziers.push_back(ToSurface(seg.c2x, seg.c2y));
    beziers.push_back(ToSurface(seg.x, seg.y));
  }
  if (path.AddBeziers(beziers.data(), static_cast<INT>(beziers.size())) !=
      Gdiplus::Ok) {
    return false;
  }

  const Gdiplus::REAL stroke = static_cast<Gdiplus::REAL>(trail.stroke_width);

  // Soft outer halo under the main stroke for a smooth, slightly glowing look.
  Gdiplus::Pen halo(Gdiplus::Color(38, kTrailRed, kTrailGreen, kTrailBlue),
                    static_cast<Gdiplus::REAL>(trail.stroke_width * 2.2));
  halo.SetStartCap(Gdiplus::LineCapRound);
  halo.SetEndCap(Gdiplus::LineCapRound);
  halo.SetLineJoin(Gdiplus::LineJoinRound);
  if (graphics.DrawPath(&halo, &path) != Gdiplus::Ok) {
    return false;
  }

  // Gentle blue gradient along the stroke's bounding box (clamped so points
  // outside never wrap into a repeating pattern).
  const double origin_x = curve.start.x - trail.surface_rect.left;
  const double origin_y = curve.start.y - trail.surface_rect.top;
  const double end_x = curve.segments.back().x - trail.surface_rect.left;
  const double end_y = curve.segments.back().y - trail.surface_rect.top;
  const double span = std::max(8.0, std::max(std::abs(end_x - origin_x),
                                             std::abs(end_y - origin_y)));
  const Gdiplus::RectF brush_rect(
      static_cast<Gdiplus::REAL>((std::min)(origin_x, end_x) - span * 0.25),
      static_cast<Gdiplus::REAL>((std::min)(origin_y, end_y) - span * 0.25),
      static_cast<Gdiplus::REAL>(span * 1.5), static_cast<Gdiplus::REAL>(span * 1.5));
  Gdiplus::LinearGradientBrush brush(
      brush_rect, Gdiplus::Color(235, kOriginBlueRed, kOriginBlueGreen,
                                 kOriginBlueLight),
      Gdiplus::Color(255, kTipRed, kTipGreen, kTipBlue),
      Gdiplus::LinearGradientModeForwardDiagonal);
  brush.SetWrapMode(Gdiplus::WrapModeClamp);

  Gdiplus::Pen pen(&brush, stroke);
  pen.SetStartCap(Gdiplus::LineCapRound);
  pen.SetEndCap(Gdiplus::LineCapRound);
  pen.SetLineJoin(Gdiplus::LineJoinRound);
  if (graphics.DrawPath(&pen, &path) != Gdiplus::Ok) {
    return false;
  }

  // Origin dot (FlowMouse's #4285f4 dot).
  const Gdiplus::REAL origin_r = static_cast<Gdiplus::REAL>(trail.origin_radius);
  Gdiplus::SolidBrush origin_brush(
      Gdiplus::Color(255, kTrailRed, kTrailGreen, kTrailBlue));
  graphics.FillEllipse(&origin_brush, static_cast<Gdiplus::REAL>(origin_x) - origin_r,
                       static_cast<Gdiplus::REAL>(origin_y) - origin_r,
                       origin_r * 2.0f, origin_r * 2.0f);

  // Live tip dot where the curve ends.
  const Gdiplus::REAL tip_r = static_cast<Gdiplus::REAL>(trail.stroke_width * 0.75);
  Gdiplus::SolidBrush tip_halo(Gdiplus::Color(60, kTrailRed, kTrailGreen, kTrailBlue));
  graphics.FillEllipse(&tip_halo, static_cast<Gdiplus::REAL>(end_x) - tip_r * 1.8f,
                       static_cast<Gdiplus::REAL>(end_y) - tip_r * 1.8f,
                       tip_r * 3.6f, tip_r * 3.6f);
  Gdiplus::SolidBrush tip_brush(
      Gdiplus::Color(255, kTipRed, kTipGreen, kTipBlue));
  graphics.FillEllipse(&tip_brush, static_cast<Gdiplus::REAL>(end_x) - tip_r,
                       static_cast<Gdiplus::REAL>(end_y) - tip_r, tip_r * 2.0f,
                       tip_r * 2.0f);
  return graphics.GetLastStatus() == Gdiplus::Ok;
}

bool PresentLayer() {
  if (!trail.window || !trail.dc) {
    return false;
  }
  POINT destination{trail.surface_rect.left, trail.surface_rect.top};
  SIZE size{trail.surface_width, trail.surface_height};
  POINT source{0, 0};
  BLENDFUNCTION blend{};
  blend.BlendOp = AC_SRC_OVER;
  blend.BlendFlags = 0;
  blend.SourceConstantAlpha = 255;
  blend.AlphaFormat = AC_SRC_ALPHA;

  const HDC screen = ::GetDC(nullptr);
  const BOOL ok = ::UpdateLayeredWindow(
      trail.window, screen, &destination, &size, trail.dc, &source, 0, &blend,
      ULW_ALPHA);
  if (screen) {
    ::ReleaseDC(nullptr, screen);
  }
  return ok != FALSE;
}

bool PaintAndPresent() {
  if (!trail.bits || !trail.dc || trail.surface_width <= 0 ||
      trail.surface_height <= 0) {
    return false;
  }
  const SmoothCurve curve =
      TrailPath::BuildCurve(trail.path.CurvePoints());
  if (curve.segments.empty()) {
    return true;
  }

  // Bounds of all control points (origin, interior points and tip) cover every
  // Bezier segment's convex hull; union with last frame's drawn bounds covers
  // every pixel drawn so far, so nothing is left behind when cleared.
  const std::vector<TrailPoint> points = trail.path.CurvePoints();
  const RECT current_bounds = RequiredRectFor(points);
  const RECT clear_bounds =
      UnionNonEmpty(trail.drawn_bounds, trail.has_drawn_bounds, current_bounds);

  const int left = (std::max)(trail.surface_rect.left, clear_bounds.left);
  const int top = (std::max)(trail.surface_rect.top, clear_bounds.top);
  const int right = (std::min)(trail.surface_rect.right, clear_bounds.right);
  const int bottom =
      (std::min)(trail.surface_rect.bottom, clear_bounds.bottom);
  if (right <= left || bottom <= top) {
    return true;
  }

  const int x0 = left - trail.surface_rect.left;
  const int y0 = top - trail.surface_rect.top;
  const int width = right - left;
  const int height = bottom - top;
  const size_t row_bytes = static_cast<size_t>(width) * 4;
  for (int row = y0; row < y0 + height; ++row) {
    std::memset(trail.bits +
                    (static_cast<size_t>(row) * trail.surface_width + x0) * 4,
                0, row_bytes);
  }

  {
    Gdiplus::Bitmap bitmap(trail.surface_width, trail.surface_height,
                           trail.surface_width * 4, PixelFormat32bppPARGB,
                           trail.bits);
    if (bitmap.GetLastStatus() != Gdiplus::Ok) {
      return false;
    }
    Gdiplus::Graphics graphics(&bitmap);
    if (graphics.GetLastStatus() != Gdiplus::Ok) {
      return false;
    }
    const Gdiplus::Rect clip(x0, y0, width, height);
    graphics.SetClip(&clip, Gdiplus::CombineModeReplace);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    if (!DrawTrail(graphics, curve)) {
      return false;
    }
    graphics.Flush(Gdiplus::FlushIntentionSync);
  }

  if (!PresentLayer()) {
    return false;
  }
  trail.drawn_bounds = current_bounds;
  trail.has_drawn_bounds = true;
  return true;
}

bool CreateSurface(RECT rect) {
  DestroySurface();
  const int width = static_cast<int>(rect.right - rect.left);
  const int height = static_cast<int>(rect.bottom - rect.top);
  if (width <= 0 || height <= 0) {
    return false;
  }

  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;  // Top-down pixels for GDI+.
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  void* bits = nullptr;
  const HBITMAP bitmap =
      ::CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bitmap || !bits) {
    if (bitmap) {
      ::DeleteObject(bitmap);
    }
    return false;
  }
  const HDC dc = ::CreateCompatibleDC(nullptr);
  if (!dc) {
    ::DeleteObject(bitmap);
    return false;
  }
  const HGDIOBJ old_bitmap = ::SelectObject(dc, bitmap);

  trail.surface_rect = rect;
  trail.surface_width = width;
  trail.surface_height = height;
  trail.dc = dc;
  trail.bitmap = bitmap;
  trail.old_bitmap = old_bitmap;
  trail.bits = static_cast<BYTE*>(bits);
  std::memset(trail.bits, 0, static_cast<size_t>(width) * height * 4);
  trail.has_drawn_bounds = false;
  return true;
}

bool EnsureOverlayWindow() {
  if (trail.window && ::IsWindow(trail.window)) {
    return true;
  }
  if (!RegisterOverlayClass()) {
    return false;
  }
  trail.window = ::CreateWindowExW(
      WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
          WS_EX_TOPMOST,
      kOverlayClassName, L"", WS_POPUP, trail.surface_rect.left,
      trail.surface_rect.top, trail.surface_width, trail.surface_height,
      trail.root, nullptr,
      reinterpret_cast<HINSTANCE>(::GetModuleHandleW(nullptr)), nullptr);
  return trail.window != nullptr;
}

void PaintIfNeeded(double now_ms, bool force) {
  if (!trail.recording || trail.failed || !trail.visible) {
    return;
  }
  if (!force) {
    if (!trail.dirty && !trail.path.NeedsCatchUp()) {
      return;
    }
    const double last_input_ms = trail.path.LastInputTime();
    const bool due_draw = trail.dirty && (trail.last_draw_ms == 0.0 ||
                                          now_ms - trail.last_draw_ms >= kMinDrawIntervalMs);
    const bool due_catchup =
        trail.path.NeedsCatchUp() && now_ms - last_input_ms >= TrailPath::kCatchUpDelayMs;
    if (!due_draw && !due_catchup) {
      return;
    }
  }

  if (trail.path.NeedsCatchUp() &&
      (force || now_ms - trail.path.LastInputTime() >= TrailPath::kCatchUpDelayMs)) {
    bool done = true;
    if (trail.path.CatchUp(now_ms, &done)) {
      trail.dirty = true;
    }
  }

  if (!trail.dirty) {
    return;
  }
  if (!PaintAndPresent()) {
    DebugLog("Gesture trail: drawing failed: error {}", ::GetLastError());
    trail.failed = true;
    DestroyOverlay();
    trail.recording = false;
    return;
  }
  trail.dirty = false;
  trail.last_draw_ms = now_ms;
}

void CALLBACK ForegroundTimerProc(HWND, UINT, UINT_PTR, DWORD) {
  if (!trail.visible || !trail.recording) {
    return;
  }
  if (!trail.root || !::IsWindow(trail.root) ||
      ::GetForegroundWindow() != trail.root) {
    EndGestureTrail();
  }
}

void ServiceFrameTimer() {
  if (!trail.recording || trail.failed || !trail.visible || !trail.window) {
    return;
  }
  // Coalesces draws that missed the frame budget and runs filter catch-up
  // after a pause so the last packet before stopping is never dropped.
  PaintIfNeeded(MonotonicNowMs(), false);
}

LRESULT CALLBACK OverlayWndProc(HWND window, UINT message, WPARAM wParam,
                                LPARAM lParam) {
  if (message == WM_TIMER) {
    if (wParam == kFrameTimerId) {
      ServiceFrameTimer();
      return 0;
    }
    if (wParam == kForegroundTimerId) {
      ForegroundTimerProc(window, wParam, wParam, 0);
      return 0;
    }
  }
  return ::DefWindowProcW(window, message, wParam, lParam);
}

}  // namespace

void StartGestureTrail(HWND root, HWND content, int dpi, POINT start) {
  EndGestureTrail();
  if (!root || !content || !::IsWindow(content)) {
    return;
  }
  RECT content_rect{};
  if (!::GetWindowRect(content, &content_rect) ||
      content_rect.right <= content_rect.left ||
      content_rect.bottom <= content_rect.top) {
    return;
  }

  trail.recording = true;
  trail.root = root;
  trail.content_rect = content_rect;
  trail.stroke_width = kTrailWidth * dpi / 96.0;
  const double scaled_minimum = kOriginRadiusMinimum * dpi / 96.0;
  double radius = trail.stroke_width * kOriginRadiusFactor;
  if (radius < scaled_minimum) {
    radius = scaled_minimum;
  }
  trail.origin_radius = radius;
  // Cover halo and tip dot extents around every point as well as the origin.
  trail.padding =
      static_cast<int>(std::ceil((std::max)(radius, trail.stroke_width * 1.5))) +
      kStrokePadding;
  trail.margin = static_cast<int>(std::ceil(kSurfaceMarginLogical * dpi / 96.0));
  trail.path.Reset(start.x, start.y, trail.stroke_width);
  trail.last_draw_ms = 0.0;
  trail.drawn_bounds = {};
  trail.has_drawn_bounds = false;
}

void AddGestureTrailPoint(POINT pt) {
  if (!trail.recording || trail.failed) {
    return;
  }
  const double now = MonotonicNowMs();
  if (trail.path.Add(pt.x, pt.y, now)) {
    trail.dirty = true;
  }
  if (!trail.visible) {
    return;
  }

  const std::vector<TrailPoint> points = trail.path.CurvePoints();
  const RECT required = RequiredRectFor(points);
  if (!RectInside(trail.surface_rect, required)) {
    // Grow slack geometrically so a long stroke reallocates rarely.
    trail.margin *= 2;
    const RECT cover = CoverRect();
    if (!SameRect(cover, trail.surface_rect)) {
      if (!CreateSurface(cover)) {
        trail.failed = true;
        DestroyOverlay();
        trail.recording = false;
        return;
      }
      // UpdateLayeredWindow positions and sizes the window on next draw.
      trail.last_draw_ms = 0.0;  // Draw immediately after resizing.
    }
    trail.dirty = true;
  }

  if (now - trail.last_draw_ms >= kMinDrawIntervalMs) {
    PaintIfNeeded(now, true);
  }
}

void ShowGestureTrail() {
  if (!trail.recording || trail.visible || trail.failed) {
    return;
  }
  if (!EnsureGdiplus()) {
    trail.failed = true;
    return;
  }
  const RECT cover = CoverRect();
  if (cover.right <= cover.left || cover.bottom <= cover.top) {
    return;
  }
  if (!CreateSurface(cover) || !EnsureOverlayWindow()) {
    trail.failed = true;
    DestroyOverlay();
    trail.recording = false;
    return;
  }
  ::ShowWindow(trail.window, SW_SHOWNOACTIVATE);
  trail.visible = true;
  trail.dirty = true;
  PaintIfNeeded(MonotonicNowMs(), true);
  if (trail.failed) {
    return;
  }
  ::SetTimer(trail.window, kForegroundTimerId, kForegroundPollMs,
             ForegroundTimerProc);
  ::SetTimer(trail.window, kFrameTimerId, kFramePollMs, nullptr);
}

void EndGestureTrail() {
  DestroyOverlay();
  trail.recording = false;
  trail.visible = false;
  trail.failed = false;
  trail.dirty = false;
  trail.root = nullptr;
  trail.content_rect = {};
  trail.last_draw_ms = 0.0;
  trail.drawn_bounds = {};
  trail.has_drawn_bounds = false;
}
