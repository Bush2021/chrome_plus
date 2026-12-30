#ifndef CHROME_PLUS_SRC_UIA_TREE_H_
#define CHROME_PLUS_SRC_UIA_TREE_H_

#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Reads and searches the UI Automation tree. Every read that fails counts as
// "not there", which is what an element that Chrome has removed is.

using UiaElement = Microsoft::WRL::ComPtr<IUIAutomationElement>;
using ElementCondition = Microsoft::WRL::ComPtr<IUIAutomationCondition>;

class ScopedVariant {
 public:
  ScopedVariant() { VariantInit(&value_); }
  ~ScopedVariant() { VariantClear(&value_); }
  ScopedVariant(const ScopedVariant&) = delete;
  ScopedVariant& operator=(const ScopedVariant&) = delete;

  VARIANT* Ptr() { return &value_; }
  VARIANT& Ref() { return value_; }

 private:
  VARIANT value_;
};

[[nodiscard]] std::optional<std::wstring> GetElementClass(
    const UiaElement& element);
[[nodiscard]] bool HasClass(const UiaElement& element,
                            std::initializer_list<std::wstring_view> classes);
[[nodiscard]] std::optional<std::wstring> GetStringProperty(
    const UiaElement& element,
    PROPERTYID property_id);

// Whether `element` is still on screen. Chromium answers rectangle reads on
// hidden and destroyed views with S_OK and an empty rectangle.
[[nodiscard]] bool HasArea(const UiaElement& element);
[[nodiscard]] bool ContainsPoint(const UiaElement& element, POINT pt);

// Whether `element` roots the subtree of an HWND of its own. Views elements are
// virtual children of the top-level window and report no handle.
[[nodiscard]] bool HasNativeWindowHandle(const UiaElement& element);
// Whether `element`, of class `class_name`, is a content view or hosts an HWND
// of its own (`Intermediate D3D Window`, the WebContents host
// `Chrome_WidgetWin_1`, `Chrome_RenderWidgetHostHWND`). A walk must not descend
// into it; see `FindShallowDescendant`.
[[nodiscard]] bool IsContentBoundary(const UiaElement& element,
                                     std::wstring_view class_name);

// `walker` decides whether these see the control view or the raw view.
[[nodiscard]] UiaElement GetParent(IUIAutomationTreeWalker* walker,
                                   const UiaElement& element);
[[nodiscard]] std::vector<UiaElement> GetChildren(
    IUIAutomationTreeWalker* walker,
    const UiaElement& element);
[[nodiscard]] UiaElement FindSibling(
    IUIAutomationTreeWalker* walker,
    const UiaElement& element,
    std::initializer_list<std::wstring_view> classes);

// These search the control view, or the view that the tree filter of `request`
// gives. They read the whole subtree, so `root` must not have web content in
// it.
[[nodiscard]] UiaElement FindDescendant(
    const UiaElement& root,
    const ElementCondition& condition,
    IUIAutomationCacheRequest* request = nullptr);
[[nodiscard]] std::vector<UiaElement> FindAll(
    const UiaElement& root,
    TreeScope scope,
    const ElementCondition& condition,
    IUIAutomationCacheRequest* request = nullptr);

// Breadth-first search for the first descendant of one of `classes`, restricted
// to Chrome's own UI. Gives up after `max_visited` elements.
//
// `FindFirst(TreeScope_Subtree)` from the window root is pre-order, and the
// web-content branch precedes the tab strip there (`BrowserView` children in
// order: `TopContainerView`, the content `View ▸ MultiContentsView ▸
// Document`, and only then `HorizontalTabStripRegionView`). Every such search
// walked the entire renderer accessibility tree, and the first touch of web
// content makes Chromium turn on `AXMode::kWebContents` for the rest of the
// session, after which the renderer maintains a full accessibility tree for
// every page (ui/accessibility/platform/ax_platform.h,
// `OnPropertiesUsedInWebContent`). That combination was the DOM-heavy-page
// click/resize/scroll lag of issue #270.
//
// BFS reaches the tab strip region at its shallow depth after a couple dozen
// class reads without entering sibling subtrees, and web content stays
// structurally unreachable: the walk never descends into an
// `IsContentBoundary`, and the budgets bound it even if a future Chrome
// reshuffles the tree.
[[nodiscard]] UiaElement FindShallowDescendant(
    IUIAutomationTreeWalker* walker,
    const UiaElement& root,
    std::initializer_list<std::wstring_view> classes,
    int max_visited);

// Returns the first of `elements` that `predicate` accepts, or null.
template <typename Predicate>
[[nodiscard]] UiaElement FirstWhere(const std::vector<UiaElement>& elements,
                                    Predicate predicate) {
  const auto it = std::ranges::find_if(elements, predicate);
  return it == elements.end() ? nullptr : *it;
}

#endif  // CHROME_PLUS_SRC_UIA_TREE_H_
