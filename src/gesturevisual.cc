#include "gesturevisual.h"

#include <windows.h>

#include <gdiplus.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>

#include "debuglog.h"

namespace {

// FlowMouse's defaults: #4285f4, 5 logical pixels wide, and a dot at the
// origin of the gesture.
constexpr BYTE kTrailRed = 0x42;
constexpr BYTE kTrailGreen = 0x85;
constexpr BYTE kTrailBlue = 0xf4;
constexpr double kTrailWidth = 5.0;
constexpr double kOriginRadiusFactor = 1.2;
constexpr double kOriginRadiusMinimum = 4.0;
// Space kept around the stroke, plus transparent slack so a growing trail does
// not need a new bitmap on every mouse move.
constexpr int kStrokePadding = 3;
constexpr double kSurfaceMargin = 64.0;
// WM_MOUSEMOVE can arrive faster than the screen refreshes; draw at most about
// 125 times a second. The next move redraws the whole trail anyway.
constexpr ULONGLONG kMinDrawIntervalMs = 8;
// A topmost overlay must not outlive Chrome losing the foreground (Alt+Tab, the
// Windows key, etc.), or it would float above another program.
constexpr UINT_PTR kForegroundTimerId = 0x43505452;  // 'CPTR'
constexpr UINT kForegroundPollMs = 100;

constexpr wchar_t kOverlayClassName[] = L"ChromePlusGestureTrail";

struct TrailState {
  bool recording = false;
  bool visible = false;
  bool failed = false;
  HWND root = nullptr;
  RECT content_rect{};

  double stroke_width = kTrailWidth;
  double origin_radius = kOriginRadiusMinimum;
  int padding = kStrokePadding;
  int margin = static_cast<int>(kSurfaceMargin);

  std::vector<POINT> points;
  LONG min_x = 0;
  LONG min_y = 0;
  LONG max_x = 0;
  LONG max_y = 0;

  RECT surface_rect{};
  int surface_width = 0;
  int surface_height = 0;
  HDC dc = nullptr;
  HBITMAP bitmap = nullptr;
  HGDIOBJ old_bitmap = nullptr;
  void* bits = nullptr;

  HWND window = nullptr;
  ULONGLONG last_draw = 0;
};

TrailState trail;
ULONG_PTR gdiplus_token = 0;
bool gdiplus_tried = false;
bool gdiplus_ready = false;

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

bool RegisterOverlayClass() {
  static const bool registered = [] {
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = ::DefWindowProcW;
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

void CALLBACK ForegroundTimerProc(HWND, UINT, UINT_PTR, DWORD) {
  if (!trail.visible || !trail.recording) {
    return;
  }
  if (!trail.root || !::IsWindow(trail.root) ||
      ::GetForegroundWindow() != trail.root) {
    EndGestureTrail();
  }
}

void DestroyOverlay() {
  if (trail.window) {
    if (::IsWindow(trail.window)) {
      ::KillTimer(trail.window, kForegroundTimerId);
      ::DestroyWindow(trail.window);
    }
    trail.window = nullptr;
  }
  DestroySurface();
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
  trail.bits = bits;
  return true;
}

RECT RequiredRect() {
  RECT rect{trail.min_x - trail.padding, trail.min_y - trail.padding,
            trail.max_x + trail.padding + 1, trail.max_y + trail.padding + 1};
  if (rect.left < trail.content_rect.left) {
    rect.left = trail.content_rect.left;
  }
  if (rect.top < trail.content_rect.top) {
    rect.top = trail.content_rect.top;
  }
  if (rect.right > trail.content_rect.right) {
    rect.right = trail.content_rect.right;
  }
  if (rect.bottom > trail.content_rect.bottom) {
    rect.bottom = trail.content_rect.bottom;
  }
  return rect;
}

RECT CoverRect() {
  RECT rect{trail.min_x - trail.padding - trail.margin,
            trail.min_y - trail.padding - trail.margin,
            trail.max_x + trail.padding + trail.margin + 1,
            trail.max_y + trail.padding + trail.margin + 1};
  if (rect.left < trail.content_rect.left) {
    rect.left = trail.content_rect.left;
  }
  if (rect.top < trail.content_rect.top) {
    rect.top = trail.content_rect.top;
  }
  if (rect.right > trail.content_rect.right) {
    rect.right = trail.content_rect.right;
  }
  if (rect.bottom > trail.content_rect.bottom) {
    rect.bottom = trail.content_rect.bottom;
  }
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

Gdiplus::PointF ToSurface(POINT pt) {
  return Gdiplus::PointF(
      static_cast<Gdiplus::REAL>(pt.x - trail.surface_rect.left),
      static_cast<Gdiplus::REAL>(pt.y - trail.surface_rect.top));
}

void AddQuadratic(Gdiplus::GraphicsPath* path,
                  const Gdiplus::PointF& start,
                  const Gdiplus::PointF& control,
                  const Gdiplus::PointF& end) {
  constexpr Gdiplus::REAL kTwoThirds = 2.0f / 3.0f;
  const Gdiplus::PointF c1(start.X + (control.X - start.X) * kTwoThirds,
                           start.Y + (control.Y - start.Y) * kTwoThirds);
  const Gdiplus::PointF c2(end.X + (control.X - end.X) * kTwoThirds,
                           end.Y + (control.Y - end.Y) * kTwoThirds);
  path->AddBezier(start.X, start.Y, c1.X, c1.Y, c2.X, c2.Y, end.X, end.Y);
}

void DrawTrail(Gdiplus::Graphics& graphics) {
  if (trail.points.empty()) {
    return;
  }
  const Gdiplus::Color color(255, kTrailRed, kTrailGreen, kTrailBlue);
  const size_t count = trail.points.size();

  if (count >= 2) {
    Gdiplus::GraphicsPath path;
    if (count == 2) {
      const Gdiplus::PointF start = ToSurface(trail.points[0]);
      const Gdiplus::PointF end = ToSurface(trail.points[1]);
      path.AddLine(start.X, start.Y, end.X, end.Y);
    } else {
      // FlowMouse's smoothing: quadratic curves through each point, ending at
      // the midpoint of the next two, then a last curve to the current point.
      Gdiplus::PointF current = ToSurface(trail.points[0]);
      for (size_t i = 1; i + 2 < count; ++i) {
        const Gdiplus::PointF control = ToSurface(trail.points[i]);
        const Gdiplus::PointF next = ToSurface(trail.points[i + 1]);
        const Gdiplus::PointF end((control.X + next.X) * 0.5f,
                                  (control.Y + next.Y) * 0.5f);
        AddQuadratic(&path, current, control, end);
        current = end;
      }
      AddQuadratic(&path, current, ToSurface(trail.points[count - 2]),
                   ToSurface(trail.points[count - 1]));
    }
    Gdiplus::Pen pen(color, static_cast<Gdiplus::REAL>(trail.stroke_width));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    graphics.DrawPath(&pen, &path);
  }

  const Gdiplus::PointF origin = ToSurface(trail.points.front());
  const Gdiplus::REAL radius =
      static_cast<Gdiplus::REAL>(trail.origin_radius);
  Gdiplus::SolidBrush brush(color);
  graphics.FillEllipse(&brush, origin.X - radius, origin.Y - radius,
                       radius * 2.0f, radius * 2.0f);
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
  const int stride = trail.surface_width * 4;
  std::memset(trail.bits, 0,
              static_cast<size_t>(stride) * trail.surface_height);
  {
    Gdiplus::Bitmap bitmap(trail.surface_width, trail.surface_height, stride,
                           PixelFormat32bppPARGB,
                           static_cast<BYTE*>(trail.bits));
    if (bitmap.GetLastStatus() != Gdiplus::Ok) {
      return false;
    }
    Gdiplus::Graphics graphics(&bitmap);
    if (graphics.GetLastStatus() != Gdiplus::Ok) {
      return false;
    }
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    DrawTrail(graphics);
    graphics.Flush(Gdiplus::FlushIntentionSync);
  }
  return PresentLayer();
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

// Keep the trail's bounding box inside the page area, like FlowMouse's overlay
// clipped to the viewport. Points themselves stay as recorded so strokes that
// cross the edge are clipped by the surface.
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

void UpdateBounds(POINT pt) {
  pt = ClampToContent(pt);
  if (pt.x < trail.min_x) {
    trail.min_x = pt.x;
  }
  if (pt.y < trail.min_y) {
    trail.min_y = pt.y;
  }
  if (pt.x > trail.max_x) {
    trail.max_x = pt.x;
  }
  if (pt.y > trail.max_y) {
    trail.max_y = pt.y;
  }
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
  trail.padding =
      static_cast<int>(std::ceil(radius)) + kStrokePadding;
  trail.margin =
      static_cast<int>(std::ceil(kSurfaceMargin * dpi / 96.0));
  trail.points.clear();
  trail.points.push_back(start);
  const POINT bounded = ClampToContent(start);
  trail.min_x = trail.max_x = bounded.x;
  trail.min_y = trail.max_y = bounded.y;
  trail.last_draw = 0;
}

void AddGestureTrailPoint(POINT pt) {
  if (!trail.recording || trail.failed) {
    return;
  }
  if (!trail.points.empty() && trail.points.back().x == pt.x &&
      trail.points.back().y == pt.y) {
    return;
  }
  trail.points.push_back(pt);
  UpdateBounds(pt);
  if (!trail.visible) {
    return;
  }

  const RECT required = RequiredRect();
  if (!RectInside(trail.surface_rect, required)) {
    const RECT cover = CoverRect();
    if (!SameRect(cover, trail.surface_rect)) {
      if (!CreateSurface(cover)) {
        trail.failed = true;
        DestroyOverlay();
        return;
      }
    }
  }

  const ULONGLONG now = ::GetTickCount64();
  if (trail.last_draw && now - trail.last_draw < kMinDrawIntervalMs) {
    return;
  }
  trail.last_draw = now;
  if (!PaintAndPresent()) {
    DebugLog("Gesture trail: drawing failed: error {}", ::GetLastError());
    trail.failed = true;
    DestroyOverlay();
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
  if (!CreateSurface(cover)) {
    trail.failed = true;
    return;
  }
  if (!EnsureOverlayWindow()) {
    trail.failed = true;
    DestroyOverlay();
    return;
  }
  if (!PaintAndPresent()) {
    DebugLog("Gesture trail: drawing failed: error {}", ::GetLastError());
    trail.failed = true;
    DestroyOverlay();
    return;
  }
  ::ShowWindow(trail.window, SW_SHOWNOACTIVATE);
  trail.visible = true;
  ::SetTimer(trail.window, kForegroundTimerId, kForegroundPollMs,
             ForegroundTimerProc);
  trail.last_draw = ::GetTickCount64();
}

void EndGestureTrail() {
  DestroyOverlay();
  trail.recording = false;
  trail.visible = false;
  trail.failed = false;
  trail.root = nullptr;
  trail.content_rect = {};
  trail.points.clear();
  trail.min_x = trail.min_y = trail.max_x = trail.max_y = 0;
  trail.last_draw = 0;
}
