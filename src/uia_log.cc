#include "uia_log.h"

#include <uiautomation.h>
#include <windows.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chromewindow.h"
#include "debuglog.h"
#include "uia_session.h"
#include "uia_tree.h"

namespace {

// `element` and its ancestors up to `BrowserView` or the window, innermost
// first.
std::wstring DescribeAncestors(IUIAutomationTreeWalker* walker,
                               UiaElement element) {
  constexpr int kMaxAncestors = 12;
  std::wstring text = DescribeElement(element);
  for (int i = 0; i < kMaxAncestors && !HasNativeWindowHandle(element); ++i) {
    UiaElement parent = GetParent(walker, element);
    if (!parent) {
      break;
    }
    const std::wstring class_name = GetClassText(parent);
    text += L" < " + class_name;
    if (class_name == L"BrowserView") {
      break;
    }
    element = std::move(parent);
  }
  return text;
}

std::wstring DescribeWindow(HWND hwnd) {
  if (!hwnd) {
    return L"no window";
  }
  std::array<wchar_t, 64> class_name{};
  GetClassNameW(hwnd, class_name.data(), static_cast<int>(class_name.size()));
  const std::wstring_view class_view(class_name.data());
  if (class_view == L"Chrome_RenderWidgetHostHWND") {
    return L"";
  }
  return L"window " + std::wstring(class_view);
}

}  // namespace

std::wstring GetClassText(const UiaElement& element) {
  const std::wstring class_name = GetElementClass(element).value_or(L"");
  return class_name.empty() ? L"?" : class_name;
}

std::wstring DescribeElement(const UiaElement& element) {
  std::wstring text = GetClassText(element);
  RECT rect;
  if (element && SUCCEEDED(element->get_CurrentBoundingRectangle(&rect))) {
    text += L" " + RectText(rect);
  }
  return text;
}

void LogSubtree(IUIAutomationTreeWalker* walker,
                const UiaElement& element,
                int depth,
                int max_depth) {
  constexpr size_t kMaxChildren = 8;
  DebugLog("UIA:   {}{}", std::wstring(depth * 2, L' '),
           DescribeElement(element));
  // The root may be the window itself, which hosts an HWND.
  if (depth >= max_depth ||
      (depth > 0 && IsContentBoundary(element, GetClassText(element)))) {
    return;
  }
  const std::vector<UiaElement> children = GetChildren(walker, element);
  for (size_t i = 0; i < children.size() && i < kMaxChildren; ++i) {
    LogSubtree(walker, children[i], depth + 1, max_depth);
  }
  if (children.size() > kMaxChildren) {
    DebugLog("UIA:   {}+{} more", std::wstring((depth + 1) * 2, L' '),
             children.size() - kMaxChildren);
  }
}

std::wstring DescribeElementAt(POINT pt) {
  const HWND hwnd = WindowFromPoint(pt);
  if (!hwnd || !IsChromeWindow(hwnd)) {
    return DescribeWindow(hwnd);
  }
  const UiaSession* session = GetUiaSession();
  if (!session) {
    return L"no UI Automation";
  }
  UiaElement element;
  if (FAILED(session->automation->ElementFromPoint(
          pt, element.ReleaseAndGetAddressOf())) ||
      !element) {
    return L"no element";
  }
  return DescribeAncestors(session->control_view_walker.Get(), element);
}
