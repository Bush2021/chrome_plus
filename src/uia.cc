#include "uia.h"

#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <list>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "chromewindow.h"
#include "com_initializer.h"
#include "debuglog.h"
#include "tabstrip.h"

namespace {

using Microsoft::WRL::ComPtr;

class ScopedVariant {
 public:
  ScopedVariant() { VariantInit(&value_); }
  ~ScopedVariant() { VariantClear(&value_); }
  ScopedVariant(const ScopedVariant&) = delete;
  ScopedVariant& operator=(const ScopedVariant&) = delete;
  ScopedVariant(ScopedVariant&&) = delete;
  ScopedVariant& operator=(ScopedVariant&&) = delete;

  VARIANT* Ptr() { return &value_; }
  VARIANT& Ref() { return value_; }

 private:
  VARIANT value_;
};

struct CachedClassConditions {
  ComPtr<IUIAutomationCondition> tab_strip_drag_context;
  ComPtr<IUIAutomationCondition> classic_tab_container;
  ComPtr<IUIAutomationCondition> tab_strip_view;
  ComPtr<IUIAutomationCondition> tab;
  ComPtr<IUIAutomationCondition> tab_view;
  ComPtr<IUIAutomationCondition> tab_close_button;
  ComPtr<IUIAutomationCondition> bookmark_button;
  ComPtr<IUIAutomationCondition> menu_item_view;
  ComPtr<IUIAutomationCondition> scroll_view;
  ComPtr<IUIAutomationCondition> new_tab_button;
  ComPtr<IUIAutomationCondition> tab_strip_control_button;
};

enum class TabContainerKind {
  // `TabContainer` with `Tab`s: the horizontal strip without
  // `tabs::kTabStripUnification`.
  kClassic,
  // `TabStripView` with `TabView`s
  // (chrome/browser/ui/views/tabs/common/tab_strip_view.h): the vertical strip
  // since Chrome 151, and the horizontal one with
  // `tabs::kTabStripUnification`.
  kUnified,
};

constexpr std::initializer_list<std::wstring_view> kTabStripRegionClasses = {
    // `tabs::kTabStripUnification` chooses between the horizontal ones
    // (chrome/browser/ui/views/frame/horizontal_tab_strip_region_view.h).
    L"HorizontalTabStripRegionViewOld", L"HorizontalTabStripRegionViewNew",
    L"VerticalTabStripRegionView"};

struct TabContainer {
  ComPtr<IUIAutomationElement> element;
  TabContainerKind kind = TabContainerKind::kClassic;
};

// Tab UI resolved for one top-level window, kept until validation fails.
struct TabUiCache {
  // Windows without tab UI (popups, app windows) would re-run the resolve on
  // every click; remember the failure and retry at most once a second.
  ULONGLONG retry_after_ticks = 0;
  // Null when the container came from the fullscreen raw-view fallback (the
  // control view hides the tab strip region there).
  ComPtr<IUIAutomationElement> region;
  TabContainer container;
};

// What was found in one top-level window. To find any of it again takes
// milliseconds, in which Chrome does nothing else. UIA elements are live
// references, so property reads on cached elements (bounding rectangles in
// particular) track resizes without a new search; an element that Chrome no
// longer shows is told by its rectangle (`HasArea`), not by failing reads.
struct WindowUi {
  HWND window = nullptr;
  // Chrome moves its views around between the two, so what was found in one
  // doesn't count in the other.
  bool fullscreen = false;
  TabUiCache tab_ui;
  ComPtr<IUIAutomationElement> top_container;
  // `OmniboxViewViews`, or the web view that has the address bar in it.
  ComPtr<IUIAutomationElement> address_bar;
  bool is_address_bar_web = false;
};

struct UiaSession {
  ComInitializer com_initializer;
  bool init_attempted = false;
  bool init_succeeded = false;
  ComPtr<IUIAutomation> automation;
  ComPtr<IUIAutomationTreeWalker> control_view_walker;
  ComPtr<IUIAutomationTreeWalker> raw_view_walker;
  // Tree filter set to the true condition: the `BuildCache` variants of
  // `FindFirst`/`FindAll` then search the raw view.
  ComPtr<IUIAutomationCacheRequest> raw_view_request;
  CachedClassConditions class_conditions;
  // The last used one first. A list, so that references stay valid.
  std::list<WindowUi> windows;
  ClosingTabs closing_tabs;
};

UiaSession& GetThreadLocalUiaSession() {
  // UI Automation proxies can block while being released from Chrome's UI
  // thread during process teardown. Keep the apartment-bound session isolated
  // per thread, but intentionally give it process lifetime so no COM cleanup
  // runs from the injected DLL's TLS teardown path. Windows reclaims the
  // allocation and COM references when the process exits.
  thread_local UiaSession* session = new UiaSession;
  return *session;
}

bool CreateClassCondition(const ComPtr<IUIAutomation>& automation,
                          std::wstring_view class_name,
                          ComPtr<IUIAutomationCondition>* condition) {
  if (!automation || class_name.empty() || !condition) {
    return false;
  }

  ScopedVariant value;
  value.Ref().vt = VT_BSTR;
  value.Ref().bstrVal = SysAllocStringLen(class_name.data(),
                                          static_cast<UINT>(class_name.size()));
  if (!value.Ref().bstrVal) {
    return false;
  }

  return SUCCEEDED(
      automation->CreatePropertyCondition(UIA_ClassNamePropertyId, value.Ref(),
                                          condition->ReleaseAndGetAddressOf()));
}

bool InitializeClassConditions(UiaSession* session) {
  if (!session || !session->automation) {
    return false;
  }

  auto& conditions = session->class_conditions;
  // Chrome 158 merged TabContainerImpl into TabContainer. Both names are
  // needed while stable Chrome still uses the subclass: crrev.com/c/8625829.
  ComPtr<IUIAutomationCondition> tab_container;
  ComPtr<IUIAutomationCondition> tab_container_impl;
  if (!CreateClassCondition(session->automation, L"TabContainer",
                            &tab_container) ||
      !CreateClassCondition(session->automation, L"TabContainerImpl",
                            &tab_container_impl) ||
      FAILED(session->automation->CreateOrCondition(
          tab_container.Get(), tab_container_impl.Get(),
          conditions.classic_tab_container.ReleaseAndGetAddressOf()))) {
    return false;
  }

  return CreateClassCondition(session->automation,
                              L"TabStrip::TabDragContextImpl",
                              &conditions.tab_strip_drag_context) &&
         CreateClassCondition(session->automation, L"TabStripView",
                              &conditions.tab_strip_view) &&
         CreateClassCondition(session->automation, L"Tab", &conditions.tab) &&
         CreateClassCondition(session->automation, L"TabView",
                              &conditions.tab_view) &&
         CreateClassCondition(session->automation, L"TabCloseButton",
                              &conditions.tab_close_button) &&
         CreateClassCondition(session->automation, L"BookmarkButton",
                              &conditions.bookmark_button) &&
         CreateClassCondition(session->automation, L"MenuItemView",
                              &conditions.menu_item_view) &&
         CreateClassCondition(session->automation, L"ScrollView",
                              &conditions.scroll_view) &&
         CreateClassCondition(session->automation, L"NewTabButton",
                              &conditions.new_tab_button) &&
         CreateClassCondition(session->automation, L"TabStripControlButton",
                              &conditions.tab_strip_control_button);
}

UiaSession* GetUiaSession() {
  auto& session = GetThreadLocalUiaSession();
  if (session.init_attempted) {
    return session.init_succeeded ? &session : nullptr;
  }
  session.init_attempted = true;

  if (!session.com_initializer.IsInitialized()) {
    DebugLog("UIA: COM initialization failed");
    return nullptr;
  }

  if (FAILED(CoCreateInstance(
          CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
          IID_PPV_ARGS(session.automation.ReleaseAndGetAddressOf())))) {
    DebugLog("UIA: CoCreateInstance(CUIAutomation) failed");
    return nullptr;
  }

  if (FAILED(session.automation->get_ControlViewWalker(
          &session.control_view_walker)) ||
      !session.control_view_walker) {
    DebugLog("UIA: get_ControlViewWalker failed");
    return nullptr;
  }

  if (FAILED(session.automation->get_RawViewWalker(&session.raw_view_walker)) ||
      !session.raw_view_walker) {
    DebugLog("UIA: get_RawViewWalker failed");
    return nullptr;
  }

  ComPtr<IUIAutomationCondition> true_condition;
  if (FAILED(session.automation->CreateCacheRequest(
          session.raw_view_request.ReleaseAndGetAddressOf())) ||
      FAILED(session.automation->CreateTrueCondition(
          true_condition.ReleaseAndGetAddressOf())) ||
      FAILED(session.raw_view_request->put_TreeFilter(true_condition.Get()))) {
    DebugLog("UIA: failed to create raw view cache request");
    return nullptr;
  }

  if (!InitializeClassConditions(&session)) {
    DebugLog("UIA: failed to cache class conditions");
    return nullptr;
  }

  session.init_succeeded = true;
  return &session;
}

class ScopedBstr {
 public:
  ScopedBstr() = default;
  ~ScopedBstr() { SysFreeString(bstr_); }
  ScopedBstr(const ScopedBstr&) = delete;
  ScopedBstr& operator=(const ScopedBstr&) = delete;

  BSTR* Receive() { return &bstr_; }
  BSTR Get() const { return bstr_; }
  UINT Length() const { return SysStringLen(bstr_); }
  explicit operator bool() const { return bstr_ != nullptr; }

 private:
  BSTR bstr_ = nullptr;
};

ComPtr<IUIAutomationElement> GetElementFromWindow(const UiaSession& session,
                                                  HWND hwnd) {
  if (!hwnd) {
    return nullptr;
  }

  ComPtr<IUIAutomationElement> element;
  if (FAILED(session.automation->ElementFromHandle(
          hwnd, element.ReleaseAndGetAddressOf())) ||
      !element) {
    return nullptr;
  }
  return element;
}

WindowUi& GetWindowUi(UiaSession* session, HWND hwnd) {
  std::list<WindowUi>& windows = session->windows;
  const bool fullscreen = IsWindowFullScreen(hwnd);
  const auto known = std::ranges::find(windows, hwnd, &WindowUi::window);
  if (known == windows.end()) {
    std::erase_if(
        windows, [](const WindowUi& other) { return !IsWindow(other.window); });
    return windows.emplace_front(
        WindowUi{.window = hwnd, .fullscreen = fullscreen});
  }
  if (known->fullscreen != fullscreen) {
    *known = WindowUi{.window = hwnd, .fullscreen = fullscreen};
  }
  if (known != windows.begin()) {
    // Without a region, nothing tells whether Chrome has replaced the container
    // meanwhile (see `GetValidatedTabUi`).
    if (!known->tab_ui.region) {
      known->tab_ui = TabUiCache();
    }
    windows.splice(windows.begin(), windows, known);
  }
  return *known;
}

// Whether `element` is still on screen. Chromium answers rectangle reads on
// hidden and destroyed views with S_OK and an empty rectangle.
bool HasArea(const ComPtr<IUIAutomationElement>& element) {
  RECT rect;
  return element && SUCCEEDED(element->get_CurrentBoundingRectangle(&rect)) &&
         !IsRectEmpty(&rect);
}

std::optional<std::wstring> GetStringProperty(
    const ComPtr<IUIAutomationElement>& element,
    PROPERTYID property_id) {
  if (!element) {
    return std::nullopt;
  }

  ScopedVariant property;
  if (FAILED(element->GetCurrentPropertyValue(property_id, property.Ptr())) ||
      property.Ref().vt != VT_BSTR || !property.Ref().bstrVal) {
    return std::nullopt;
  }
  return std::wstring(property.Ref().bstrVal);
}

bool HasClassName(
    const ComPtr<IUIAutomationElement>& element,
    std::initializer_list<std::wstring_view> expected_class_names) {
  if (!element) {
    return false;
  }

  ScopedBstr class_name;
  if (FAILED(element->get_CurrentClassName(class_name.Receive())) ||
      !class_name) {
    return false;
  }

  const std::wstring_view class_name_view(class_name.Get(),
                                          class_name.Length());
  return std::ranges::contains(expected_class_names, class_name_view);
}

ComPtr<IUIAutomationElement> FindBrowserViewFromTopChrome(
    const UiaSession& session,
    HWND window) {
  RECT client_rect;
  if (!window || !GetClientRect(window, &client_rect) ||
      client_rect.right - client_rect.left <= 1 ||
      client_rect.bottom - client_rect.top <= 1) {
    return nullptr;
  }

  POINT point{client_rect.left + 1, client_rect.top + 1};
  if (!ClientToScreen(window, &point)) {
    return nullptr;
  }

  // In a normal tabbed window, the top-left client point stays on browser
  // chrome above the find widget. Require the exact top-level Views HWND so
  // point lookup cannot start from a hosted child such as web content.
  const HWND point_window = WindowFromPoint(point);
  if (point_window != window || !IsChromeWindow(point_window)) {
    return nullptr;
  }

  ComPtr<IUIAutomationElement> element;
  if (FAILED(session.automation->ElementFromPoint(
          point, element.ReleaseAndGetAddressOf())) ||
      !element) {
    return nullptr;
  }

  constexpr int kMaxAncestorDepth = 12;
  for (int depth = 0; element && depth < kMaxAncestorDepth; ++depth) {
    if (HasClassName(element, {L"BrowserView"})) {
      return element;
    }

    ComPtr<IUIAutomationElement> parent;
    if (FAILED(session.control_view_walker->GetParentElement(
            element.Get(), parent.ReleaseAndGetAddressOf()))) {
      return nullptr;
    }
    element = std::move(parent);
  }
  return nullptr;
}

bool IsValidBookmark(const ComPtr<IUIAutomationElement>& element) {
  if (!HasClassName(element, {L"BookmarkButton", L"MenuItemView"})) {
    return false;
  }
  const auto full_description =
      GetStringProperty(element, UIA_FullDescriptionPropertyId);
  if (!full_description) {
    return false;
  }
  const std::wstring_view view(*full_description);
  return !view.starts_with(L"javascript:") &&
         (view.contains(L':') || view.contains(L'.'));
}

ComPtr<IUIAutomationElement> FindFirstDescendantByClass(
    const ComPtr<IUIAutomationElement>& root,
    const ComPtr<IUIAutomationCondition>& class_condition) {
  if (!root || !class_condition) {
    return nullptr;
  }

  ComPtr<IUIAutomationElement> hit;
  if (FAILED(root->FindFirst(TreeScope_Subtree, class_condition.Get(),
                             hit.ReleaseAndGetAddressOf()))) {
    return nullptr;
  }
  return hit;
}

ComPtr<IUIAutomationElement> FindSiblingByClasses(
    const UiaSession& session,
    const ComPtr<IUIAutomationElement>& element,
    std::initializer_list<std::wstring_view> class_names) {
  if (!element || !session.control_view_walker) {
    return nullptr;
  }

  for (const bool forward : {true, false}) {
    ComPtr<IUIAutomationElement> current;
    HRESULT hr = forward
                     ? session.control_view_walker->GetNextSiblingElement(
                           element.Get(), current.ReleaseAndGetAddressOf())
                     : session.control_view_walker->GetPreviousSiblingElement(
                           element.Get(), current.ReleaseAndGetAddressOf());
    while (SUCCEEDED(hr) && current) {
      if (HasClassName(current, class_names)) {
        return current;
      }

      ComPtr<IUIAutomationElement> next;
      hr = forward ? session.control_view_walker->GetNextSiblingElement(
                         current.Get(), next.ReleaseAndGetAddressOf())
                   : session.control_view_walker->GetPreviousSiblingElement(
                         current.Get(), next.ReleaseAndGetAddressOf());
      current = std::move(next);
    }
  }

  return nullptr;
}

// True when the element roots a hosted-HWND subtree (its native window
// handle is set). Views elements are virtual children of the top-level
// window and report no handle of their own.
bool HasNativeWindowHandle(const ComPtr<IUIAutomationElement>& element) {
  if (!element) {
    return false;
  }

  UIA_HWND native_window = nullptr;
  if (FAILED(element->get_CurrentNativeWindowHandle(&native_window))) {
    return false;
  }
  return native_window != nullptr;
}

// True for the content views and for elements hosting their own HWND
// (`Intermediate D3D Window`, the WebContents host `Chrome_WidgetWin_1`,
// `Chrome_RenderWidgetHostHWND`). A walk must not descend into them; see
// `FindShallowDescendantByClasses`.
bool IsContentBoundary(const ComPtr<IUIAutomationElement>& element,
                       std::wstring_view class_name) {
  return std::ranges::contains(
             std::initializer_list<std::wstring_view>{
                 L"MultiContentsView", L"WebView", L"ContentsWebView",
                 L"WebUIToolbarWebView"},
             class_name) ||
         HasNativeWindowHandle(element);
}

// Breadth-first search for the first descendant whose class name is in
// `target_class_names`, restricted to the browser chrome.

// `FindFirst(TreeScope_Subtree)` from the window root is pre-order, and the
// web-content branch precedes the tab strip there (`BrowserView` children in
// order: `TopContainerView`, the content `View ▸ MultiContentsView ▸
// Document`, and only then `HorizontalTabStripRegionView`. Every such search
// walked the entire renderer accessibility tree, and the first touch of web
// content makes Chromium turn on `AXMode::kWebContents` for the rest of the
// session, after which the renderer maintains a full accessibility tree for
// every page (ui/accessibility/platform/ax_platform.h,
// `OnPropertiesUsedInWebContent`). That combination was the DOM-heavy-page
// click/resize/scroll lag of issue #270.

// BFS reaches the tab strip region at its shallow depth after a couple dozen
// class reads without entering sibling subtrees, and web content stays
// structurally unreachable: the walk never descends into an element hosting
// its own HWND (`Intermediate D3D Window`, the WebContents host
// `Chrome_WidgetWin_1`, `Chrome_RenderWidgetHostHWND`) nor into the known
// content-branch views, and `max_visited`/depth budgets bound the walk even
// if a future Chrome reshuffles the tree.
ComPtr<IUIAutomationElement> FindShallowDescendantByClasses(
    IUIAutomationTreeWalker* walker,
    const ComPtr<IUIAutomationElement>& anchor,
    std::initializer_list<std::wstring_view> target_class_names,
    int max_visited) {
  if (!walker || !anchor) {
    return nullptr;
  }

  constexpr int kMaxDepth = 12;

  struct QueuedElement {
    ComPtr<IUIAutomationElement> element;
    int depth;
  };
  std::vector<QueuedElement> queue;
  size_t next_index = 0;

  auto enqueue_children = [&](const ComPtr<IUIAutomationElement>& parent,
                              int depth) {
    ComPtr<IUIAutomationElement> child;
    if (FAILED(walker->GetFirstChildElement(parent.Get(),
                                            child.ReleaseAndGetAddressOf()))) {
      return;
    }
    while (child) {
      queue.push_back({child, depth});
      ComPtr<IUIAutomationElement> sibling;
      if (FAILED(walker->GetNextSiblingElement(
              child.Get(), sibling.ReleaseAndGetAddressOf()))) {
        break;
      }
      child = std::move(sibling);
    }
  };

  enqueue_children(anchor, 1);

  int visited = 0;
  while (next_index < queue.size()) {
    // Moved (not referenced) out of the queue: enqueue_children() below can
    // reallocate `queue`, which would invalidate a reference into it.
    const QueuedElement current = std::move(queue[next_index]);
    ++next_index;
    if (++visited > max_visited) {
      return nullptr;
    }

    ScopedBstr class_name;
    if (FAILED(current.element->get_CurrentClassName(class_name.Receive()))) {
      continue;
    }
    const std::wstring_view class_name_view =
        class_name ? std::wstring_view(class_name.Get(), class_name.Length())
                   : std::wstring_view();
    if (std::ranges::contains(target_class_names, class_name_view)) {
      return current.element;
    }

    if (current.depth >= kMaxDepth) {
      continue;
    }
    if (IsContentBoundary(current.element, class_name_view)) {
      continue;
    }
    enqueue_children(current.element, current.depth + 1);
  }

  return nullptr;
}

// The debug log names elements by class and rectangle only: the names of tabs
// and bookmarks are page titles and URLs, and reporters post the log publicly.
std::wstring GetClassText(const ComPtr<IUIAutomationElement>& element) {
  ScopedBstr class_name;
  if (!element || FAILED(element->get_CurrentClassName(class_name.Receive())) ||
      !class_name || class_name.Length() == 0) {
    return L"?";
  }
  return std::wstring(class_name.Get(), class_name.Length());
}

std::wstring DescribeElement(const ComPtr<IUIAutomationElement>& element) {
  std::wstring text = GetClassText(element);
  RECT rect;
  if (element && SUCCEEDED(element->get_CurrentBoundingRectangle(&rect))) {
    text += L" " + RectText(rect);
  }
  return text;
}

// `element` and its ancestors up to `BrowserView` or the window, innermost
// first.
std::wstring DescribeAncestors(const UiaSession& session,
                               ComPtr<IUIAutomationElement> element) {
  constexpr int kMaxAncestors = 12;
  std::wstring text = DescribeElement(element);
  for (int i = 0; i < kMaxAncestors && !HasNativeWindowHandle(element); ++i) {
    ComPtr<IUIAutomationElement> parent;
    if (FAILED(session.control_view_walker->GetParentElement(
            element.Get(), parent.ReleaseAndGetAddressOf())) ||
        !parent) {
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

// Logs `element` and its subtree, indented. This is what a report needs when
// a Chrome update moves or renames the tab strip.
void LogSubtree(IUIAutomationTreeWalker* walker,
                const ComPtr<IUIAutomationElement>& element,
                int depth,
                int max_depth) {
  constexpr int kMaxChildren = 8;
  DebugLog("UIA:   {}{}", std::wstring(depth * 2, L' '),
           DescribeElement(element));
  // The root may be the window itself, which hosts an HWND.
  if (depth >= max_depth ||
      (depth > 0 && IsContentBoundary(element, GetClassText(element)))) {
    return;
  }
  ComPtr<IUIAutomationElement> child;
  if (FAILED(walker->GetFirstChildElement(element.Get(),
                                          child.ReleaseAndGetAddressOf()))) {
    return;
  }
  int count = 0;
  while (child) {
    if (++count <= kMaxChildren) {
      LogSubtree(walker, child, depth + 1, max_depth);
    }
    ComPtr<IUIAutomationElement> next;
    if (FAILED(walker->GetNextSiblingElement(child.Get(),
                                             next.ReleaseAndGetAddressOf()))) {
      break;
    }
    child = std::move(next);
  }
  if (count > kMaxChildren) {
    DebugLog("UIA:   {}+{} more", std::wstring((depth + 1) * 2, L' '),
             count - kMaxChildren);
  }
}

// A window resolves its tab UI again when it enters or leaves fullscreen, and
// windows of one kind resolve alike, so the debug log gets each outcome once.
// `signature` leaves out what differs between such repeats: the window and the
// rectangles. Only the UI thread, where the input hooks run, resolves.
std::vector<std::wstring> logged_outcomes;

bool IsNewForLog(const std::wstring& signature) {
  constexpr size_t kMaxSignatures = 32;
  std::vector<std::wstring>& logged = logged_outcomes;
  if (std::ranges::contains(logged, signature)) {
    return false;
  }
  if (logged.size() == kMaxSignatures) {
    logged.erase(logged.begin());
  }
  logged.push_back(signature);
  return true;
}

uintptr_t WindowId(HWND hwnd) {
  return reinterpret_cast<uintptr_t>(hwnd);
}

TreeScope GetTabElementScope(TabContainerKind kind) {
  // Classic tabs are direct children of the trusted container. Unified tabs are
  // found with a subtree search once the container is known to be credible.
  return kind == TabContainerKind::kClassic ? TreeScope_Children
                                            : TreeScope_Subtree;
}

const ComPtr<IUIAutomationCondition>& GetTabElementCondition(
    const UiaSession& session,
    TabContainerKind kind) {
  switch (kind) {
    case TabContainerKind::kClassic:
      return session.class_conditions.tab;
    case TabContainerKind::kUnified:
      return session.class_conditions.tab_view;
  }
  return session.class_conditions.tab;
}

// Resolves the tab container inside an already validated tab strip region.
// The region subtree is content-free, so scoped `FindFirst` is safe here. Trust
// is anchored on the region itself: popup windows expose none of
// `kTabStripRegionClasses`, so tab-like nodes elsewhere can never be
// misclassified as a tab strip.
std::optional<TabContainer> FindTabContainerInRegion(
    const UiaSession& session,
    const ComPtr<IUIAutomationElement>& region) {
  // The unified subtree is `TabStripView ▸ ScrollView ▸ Viewport ▸
  // UnpinnedTabContainerView ▸ TabView`, and pinned tabs are in a
  // `PinnedTabContainerView` in a `ScrollView` beside it. The scoped
  // `FindFirst` also matters functionally: Chromium materializes this subtree
  // lazily, and tree-walker navigation below `TabStripView` returns no children
  // until a scoped Find query has touched it.
  if (const auto container = FindFirstDescendantByClass(
          region, session.class_conditions.tab_strip_view)) {
    return TabContainer{container, TabContainerKind::kUnified};
  }

  if (const auto tab_strip = FindFirstDescendantByClass(
          region, session.class_conditions.tab_strip_drag_context)) {
    if (const auto container = FindSiblingByClasses(
            session, tab_strip, {L"TabContainer", L"TabContainerImpl"})) {
      return TabContainer{container, TabContainerKind::kClassic};
    }
  }

  if (const auto container = FindFirstDescendantByClass(
          region, session.class_conditions.classic_tab_container)) {
    return TabContainer{container, TabContainerKind::kClassic};
  }
  return std::nullopt;
}

ComPtr<IUIAutomationElement> FindTabStripRegion(
    const UiaSession& session,
    const ComPtr<IUIAutomationElement>& anchor) {
  return FindShallowDescendantByClasses(session.control_view_walker.Get(),
                                        anchor, kTabStripRegionClasses,
                                        /*max_visited=*/256);
}

void LogResolvedTabUi(HWND hwnd,
                      const TabUiCache& ui,
                      std::wstring_view route) {
  if (!IsDebugLogEnabled()) {
    return;
  }
  const std::wstring region =
      ui.region ? GetClassText(ui.region) : L"the raw view";
  if (!IsNewForLog(GetClassText(ui.container.element) + L" in " + region +
                   std::wstring(route))) {
    return;
  }
  DebugLog("UIA: window {}: tabs in {} in {}{}", WindowId(hwnd),
           DescribeElement(ui.container.element),
           ui.region ? DescribeElement(ui.region) : region, route);
}

// Logs the part of the tree where the tab strip should have been: the region's
// subtree when it has no container, else `BrowserView`'s children with the
// subtrees of those named like tab views, else the whole window, as in a
// popup.
void LogMissingTabUi(const UiaSession& session,
                     HWND hwnd,
                     const ComPtr<IUIAutomationElement>& anchor,
                     const ComPtr<IUIAutomationElement>& region,
                     bool fullscreen) {
  if (!IsDebugLogEnabled()) {
    return;
  }
  IUIAutomationTreeWalker* walker = session.control_view_walker.Get();
  const wchar_t* mode = fullscreen ? L" (fullscreen)" : L"";
  if (region) {
    if (IsNewForLog(L"no container in " + GetClassText(region))) {
      DebugLog("UIA: window {}: no tab container{}:", WindowId(hwnd), mode);
      LogSubtree(walker, region, 0, 4);
    }
    return;
  }
  const auto browser_view = FindShallowDescendantByClasses(
      walker, anchor, {L"BrowserView"}, /*max_visited=*/64);
  const ComPtr<IUIAutomationElement>& root =
      browser_view ? browser_view : anchor;
  std::vector<ComPtr<IUIAutomationElement>> children;
  std::wstring signature = browser_view ? L"no region:" : L"no BrowserView:";
  ComPtr<IUIAutomationElement> child;
  walker->GetFirstChildElement(root.Get(), child.ReleaseAndGetAddressOf());
  while (child) {
    signature += L" " + GetClassText(child);
    children.push_back(child);
    ComPtr<IUIAutomationElement> next;
    if (FAILED(walker->GetNextSiblingElement(child.Get(),
                                             next.ReleaseAndGetAddressOf()))) {
      break;
    }
    child = std::move(next);
  }
  if (!IsNewForLog(signature)) {
    return;
  }
  if (!browser_view) {
    DebugLog("UIA: window {}: no BrowserView{}:", WindowId(hwnd), mode);
    LogSubtree(walker, anchor, 0, 4);
    return;
  }
  DebugLog("UIA: window {}: no tab strip region{}:", WindowId(hwnd), mode);
  DebugLog("UIA:   {}", DescribeElement(browser_view));
  for (const auto& view : children) {
    if (GetClassText(view).contains(L"Tab")) {
      LogSubtree(walker, view, 1, 4);
    } else {
      DebugLog("UIA:     {}", DescribeElement(view));
    }
  }
}

TabUiCache* ResolveTabUi(UiaSession* session, HWND hwnd) {
  WindowUi& window_ui = GetWindowUi(session, hwnd);
  const bool fullscreen = window_ui.fullscreen;
  TabUiCache& cache = window_ui.tab_ui;
  if (cache.container.element) {
    return &cache;
  }
  if (GetTickCount64() < cache.retry_after_ticks) {
    return nullptr;
  }

  cache.retry_after_ticks = GetTickCount64() + 1000;

  const auto window_element = GetElementFromWindow(*session, hwnd);
  if (!window_element) {
    return nullptr;
  }

  ComPtr<IUIAutomationElement> anchor = window_element;
  std::wstring_view route;
  auto region = FindTabStripRegion(*session, anchor);
  if (!region && !fullscreen &&
      FindShallowDescendantByClasses(session->control_view_walker.Get(),
                                     window_element, {L"FindBarView"},
                                     /*max_visited=*/32)) {
    // `FindBarHost` owns a separate Widget parented to the browser's native
    // view. While it is visible, `ElementFromHandle` can expose only that
    // widget's UIA fragment instead of `BrowserView`.
    // https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/views/find_bar_host.cc
    route = L" (found with the find bar open)";
    if (const auto browser_view =
            FindBrowserViewFromTopChrome(*session, hwnd)) {
      anchor = browser_view;
      region = FindTabStripRegion(*session, anchor);
    } else if (IsDebugLogEnabled() &&
               IsNewForLog(L"find bar hides BrowserView")) {
      DebugLog(
          "UIA: window {}: the find bar hides BrowserView, and the "
          "top-left corner doesn't lead to it",
          WindowId(hwnd));
    }
  }

  if (region) {
    if (auto container = FindTabContainerInRegion(*session, region)) {
      cache.region = region;
      cache.container = std::move(*container);
      LogResolvedTabUi(hwnd, cache, route);
      return &cache;
    }
    LogMissingTabUi(*session, hwnd, anchor, region, fullscreen);
    return nullptr;
  }

  if (fullscreen) {
    // In fullscreen Chrome hides the tab strip from the control view, so fall
    // back to the raw view -- still the chrome-only walk, with a larger
    // budget because the raw view exposes more nodes per level. Limiting the
    // fallback to fullscreen keeps popups from being misclassified as tabbed
    // browser windows.
    if (const auto container = FindShallowDescendantByClasses(
            session->raw_view_walker.Get(), window_element,
            {L"TabContainer", L"TabContainerImpl", L"TabStripView"},
            /*max_visited=*/512)) {
      const TabContainerKind kind = HasClassName(container, {L"TabStripView"})
                                        ? TabContainerKind::kUnified
                                        : TabContainerKind::kClassic;
      cache.container = TabContainer{container, kind};
      LogResolvedTabUi(hwnd, cache, L" (fullscreen)");
      return &cache;
    }
  }

  LogMissingTabUi(*session, hwnd, anchor, nullptr, fullscreen);
  return nullptr;
}

// Returns the cached tab UI for `hwnd`, retrying once with a fresh resolve
// when validation fails. With `pt`, returns it only when the tab strip region
// (or the container in the fullscreen fallback) covers that point. Clicks and
// wheel turns over the page are the overwhelming majority, so a miss costs a
// single read.
//
// A failing read is not a usable staleness signal here: toggling between
// horizontal and vertical tabs keeps both region views alive as `BrowserView`
// children and only destroys/recreates the inner tab strip
// (`BrowserView::OnVerticalTabStripModeChanged` in
// chrome/browser/ui/views/frame/browser_view.cc), and Chromium's UIA provider
// answers rectangle reads on the hidden region and on the destroyed container
// with S_OK and an empty rectangle rather than an error. Outside fullscreen a
// live tab strip always has a non-empty rectangle, so an empty region or
// container rectangle marks a cache entry orphaned by a layout toggle.
TabUiCache* GetValidatedTabUi(UiaSession* session,
                              HWND hwnd,
                              const POINT* pt = nullptr) {
  for (int attempt = 0; attempt < 2; ++attempt) {
    TabUiCache* ui = ResolveTabUi(session, hwnd);
    if (!ui) {
      return nullptr;
    }

    const ComPtr<IUIAutomationElement>& gate =
        ui->region ? ui->region : ui->container.element;
    RECT gate_rect;
    if (SUCCEEDED(gate->get_CurrentBoundingRectangle(&gate_rect))) {
      const bool covers_point = !pt || PtInRect(&gate_rect, *pt);
      if (!ui->region) {
        // Fullscreen raw-view fallback: the auto-hidden strip may
        // legitimately report an empty rectangle, so a successful read stays
        // the only gate.
        return covers_point ? ui : nullptr;
      }
      // Only the region of the layout in use has a rectangle, so a point
      // outside it is outside the tab strip whatever became of the container.
      if (!IsRectEmpty(&gate_rect) && !covers_point) {
        return nullptr;
      }
      if (!IsRectEmpty(&gate_rect) && HasArea(ui->container.element)) {
        return ui;
      }
    }
    DebugLog("UIA: window {}: the tab strip is gone, resolving it again",
             WindowId(hwnd));
    // A layout toggled back resolves to an outcome already logged; log it
    // again so the line after this one shows what the strip became.
    logged_outcomes.clear();
    *ui = TabUiCache();
  }
  return nullptr;
}

template <typename Predicate>
ComPtr<IUIAutomationElement> FindFirstInArray(
    const ComPtr<IUIAutomationElementArray>& elements,
    Predicate predicate) {
  if (!elements) {
    return nullptr;
  }

  int length = 0;
  if (FAILED(elements->get_Length(&length))) {
    return nullptr;
  }

  for (int i = 0; i < length; ++i) {
    ComPtr<IUIAutomationElement> element;
    if (FAILED(elements->GetElement(i, element.ReleaseAndGetAddressOf())) ||
        !element) {
      continue;
    }
    if (predicate(element)) {
      return element;
    }
  }
  return nullptr;
}

bool ContainsPoint(const ComPtr<IUIAutomationElement>& element, POINT pt) {
  RECT rect;
  return SUCCEEDED(element->get_CurrentBoundingRectangle(&rect)) &&
         PtInRect(&rect, pt);
}

bool IsSelected(const ComPtr<IUIAutomationElement>& tab) {
  ScopedVariant is_selected;
  return SUCCEEDED(tab->GetCurrentPropertyValue(
             UIA_SelectionItemIsSelectedPropertyId, is_selected.Ptr())) &&
         is_selected.Ref().vt == VT_BOOL &&
         is_selected.Ref().boolVal == VARIANT_TRUE;
}

ComPtr<IUIAutomationElementArray> FindTabElements(
    const UiaSession& session,
    const TabContainer& tab_container) {
  if (!tab_container.element) {
    return nullptr;
  }

  ComPtr<IUIAutomationElementArray> tab_elements;
  if (FAILED(tab_container.element->FindAll(
          GetTabElementScope(tab_container.kind),
          GetTabElementCondition(session, tab_container.kind).Get(),
          tab_elements.ReleaseAndGetAddressOf())) ||
      !tab_elements) {
    return nullptr;
  }

  return tab_elements;
}

bool IsOnTabCloseButton(const UiaSession& session,
                        const ComPtr<IUIAutomationElement>& tab_element,
                        POINT pt) {
  if (!tab_element) {
    return false;
  }

  const auto close_button = FindFirstDescendantByClass(
      tab_element, session.class_conditions.tab_close_button);
  return close_button && ContainsPoint(close_button, pt);
}

// Searches the raw view: fullscreen hides the tab strip from the control
// view, which is the default filter of `FindAll`, so a plain search finds no
// tab there (issue #299). Hit-testing keeps the control view because the
// hidden tabs still report their strip rectangle, which overlaps the
// bookmark bar on the fullscreen New Tab page. The raw view also returns tabs
// hidden in a collapsed group. A tree walker can't replace the search: the
// unified strip of Chrome 152 creates the accessibility nodes of its tabs only
// when a Find reaches them, and until then a walker sees none (issue #275).
std::vector<ComPtr<IUIAutomationElement>> FindRawTabElements(
    const UiaSession& session,
    const TabContainer& tab_container) {
  std::vector<ComPtr<IUIAutomationElement>> tabs;
  ComPtr<IUIAutomationElementArray> tab_elements;
  int length = 0;
  if (FAILED(tab_container.element->FindAllBuildCache(
          GetTabElementScope(tab_container.kind),
          GetTabElementCondition(session, tab_container.kind).Get(),
          session.raw_view_request.Get(),
          tab_elements.ReleaseAndGetAddressOf())) ||
      !tab_elements || FAILED(tab_elements->get_Length(&length))) {
    return tabs;
  }
  for (int i = 0; i < length; ++i) {
    ComPtr<IUIAutomationElement> tab;
    if (SUCCEEDED(tab_elements->GetElement(i, tab.ReleaseAndGetAddressOf())) &&
        tab) {
      tabs.push_back(std::move(tab));
    }
  }
  return tabs;
}

ComPtr<IUIAutomationElement> FindSelectedTabElement(
    const UiaSession& session,
    const TabContainer& tab_container) {
  const auto tabs = FindRawTabElements(session, tab_container);
  const auto selected = std::ranges::find_if(tabs, IsSelected);
  return selected == tabs.end() ? nullptr : *selected;
}

TabId GetTabId(const ComPtr<IUIAutomationElement>& tab) {
  TabId id;
  SAFEARRAY* array = nullptr;
  if (FAILED(tab->GetRuntimeId(&array)) || !array) {
    return id;
  }
  int* data = nullptr;
  if (SUCCEEDED(SafeArrayAccessData(array, reinterpret_cast<void**>(&data)))) {
    id.assign(data, data + array->rgsabound[0].cElements);
    SafeArrayUnaccessData(array);
  }
  SafeArrayDestroy(array);
  return id;
}

TabStrip ReadTabStrip(const UiaSession& session,
                      const TabContainer& tab_container) {
  TabStrip strip{.unified = tab_container.kind == TabContainerKind::kUnified};
  for (const auto& tab : FindRawTabElements(session, tab_container)) {
    strip.tabs.push_back({GetTabId(tab), IsSelected(tab)});
  }
  return strip;
}

// Ancestors of a tab container are all browser chrome, so this climb never
// enters the web content branch.
ComPtr<IUIAutomationElement> FindRawTabStripRegionAncestor(
    const UiaSession& session,
    ComPtr<IUIAutomationElement> element) {
  while (element) {
    ComPtr<IUIAutomationElement> parent;
    if (FAILED(session.raw_view_walker->GetParentElement(
            element.Get(), parent.ReleaseAndGetAddressOf()))) {
      return nullptr;
    }
    if (HasClassName(parent, kTabStripRegionClasses)) {
      return parent;
    }
    element = std::move(parent);
  }
  return nullptr;
}

// The New Tab button sits beside the tab container inside the tab strip region,
// and anchoring there keeps the search out of the content branch (a window-root
// search would cross it, issue #270). The fullscreen fallback caches no region,
// so climb to it in the raw view and search it there. The unified strip has a
// `NewTabButton`, and maybe other `TabStripControlButton`s, so look for that
// one first.
std::optional<std::wstring> GetNewTabButtonName(const UiaSession& session,
                                                const TabUiCache& ui) {
  static std::optional<std::wstring> cached_name;
  if (cached_name.has_value()) {
    return cached_name;
  }

  const auto region =
      ui.region ? ui.region
                : FindRawTabStripRegionAncestor(session, ui.container.element);
  if (!region) {
    return std::nullopt;
  }
  ComPtr<IUIAutomationElement> button;
  for (const auto& condition :
       {session.class_conditions.new_tab_button,
        session.class_conditions.tab_strip_control_button}) {
    if (ui.region) {
      button = FindFirstDescendantByClass(region, condition);
    } else if (FAILED(region->FindFirstBuildCache(
                   TreeScope_Subtree, condition.Get(),
                   session.raw_view_request.Get(),
                   button.ReleaseAndGetAddressOf()))) {
      button = nullptr;
    }
    if (button) {
      break;
    }
  }
  if (!button) {
    return std::nullopt;
  }

  auto name = GetStringProperty(button, UIA_NamePropertyId);
  if (name && !name->empty()) {
    cached_name = name;
  }
  return cached_name;
}

// The tab that a click at `pt` reaches.
ComPtr<IUIAutomationElement> FindTabElementAt(const UiaSession& session,
                                              const TabContainer& tab_container,
                                              POINT pt) {
  const auto contains_point =
      [pt](const ComPtr<IUIAutomationElement>& element) {
        return ContainsPoint(element, pt);
      };
  if (tab_container.kind == TabContainerKind::kClassic) {
    return FindFirstInArray(FindTabElements(session, tab_container),
                            contains_point);
  }

  // Tabs scrolled out of a `ScrollView` keep their rectangles, which then lie
  // under what is beside it: the pinned tabs, the New Tab button.
  // (`ViewAXPlatformNodeDelegate::GetBoundsRect` in
  // ui/views/accessibility/view_ax_platform_node_delegate.cc doesn't clip)
  ComPtr<IUIAutomationElementArray> scroll_views;
  if (FAILED(tab_container.element->FindAll(
          TreeScope_Subtree, session.class_conditions.scroll_view.Get(),
          scroll_views.ReleaseAndGetAddressOf()))) {
    return nullptr;
  }
  const auto tabs = FindTabElements(
      session,
      {FindFirstInArray(scroll_views, contains_point), tab_container.kind});
  // A tab that is closing overlaps the next one, which gets the click.
  const auto open_tab =
      FindFirstInArray(tabs, [&](const ComPtr<IUIAutomationElement>& element) {
        return contains_point(element) &&
               !session.closing_tabs.IsClosing(GetTabId(element));
      });
  return open_tab ? open_tab : FindFirstInArray(tabs, contains_point);
}

ComPtr<IUIAutomationElement> FindBookmarkInAnchor(
    const ComPtr<IUIAutomationElement>& anchor,
    const ComPtr<IUIAutomationCondition>& item_condition,
    POINT pt) {
  ComPtr<IUIAutomationElementArray> elements;
  if (FAILED(anchor->FindAll(TreeScope_Subtree, item_condition.Get(),
                             elements.ReleaseAndGetAddressOf())) ||
      !elements) {
    return nullptr;
  }
  return FindFirstInArray(
      elements, [pt](const ComPtr<IUIAutomationElement>& element) {
        return ContainsPoint(element, pt) && IsValidBookmark(element);
      });
}

// True when the address bar's open suggestions cover `pt`. Chrome 162 draws
// them inside the browser window, where they leave `BookmarkButton` below them
// in the tree with its rectangle (issue #162). The frame's own rectangle
// includes its shadow, which lets clicks through, so test what it holds
// (chrome/browser/ui/views/omnibox/rounded_omnibox_results_frame.cc).
bool IsUnderSuggestions(const UiaSession& session,
                        const ComPtr<IUIAutomationElement>& window_element,
                        POINT pt) {
  const auto frame = FindShallowDescendantByClasses(
      session.control_view_walker.Get(), window_element,
      {L"RoundedOmniboxResultsFrame"}, /*max_visited=*/32);
  ComPtr<IUIAutomationElement> suggestions;
  return frame &&
         SUCCEEDED(session.control_view_walker->GetFirstChildElement(
             frame.Get(), suggestions.ReleaseAndGetAddressOf())) &&
         suggestions && ContainsPoint(suggestions, pt);
}

// True when `window` hosts web content. WebContents on Windows always carries
// a `Chrome_RenderWidgetHostHWND` child HWND, kept by Chromium for
// screen-reader and legacy-trackpad-driver compat
// (content/browser/renderer_host/legacy_render_widget_host_win.h);
// views-only windows such as bookmark folder menus have no child HWNDs at
// all. Should Chromium ever drop the legacy HWND, this check fails open and
// merely restores the pre-gate behavior.
bool WindowHostsWebContent(HWND window) {
  bool found = false;
  EnumChildWindows(
      window,
      [](HWND child, LPARAM param) -> BOOL {
        std::array<wchar_t, 64> class_name{};
        if (GetClassNameW(child, class_name.data(),
                          static_cast<int>(class_name.size())) &&
            std::wstring_view(class_name.data()) ==
                L"Chrome_RenderWidgetHostHWND") {
          *reinterpret_cast<bool*>(param) = true;
          return FALSE;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&found));
  return found;
}

// `TopContainerView` holds what is above the page. Null in windows that have
// none, such as menus and undocked DevTools, and while the find bar hides it
// (see `ResolveTabUi`).
ComPtr<IUIAutomationElement> FindTopContainer(
    const UiaSession& session,
    const ComPtr<IUIAutomationElement>& window_element) {
  return FindShallowDescendantByClasses(session.control_view_walker.Get(),
                                        window_element, {L"TopContainerView"},
                                        /*max_visited=*/256);
}

// Resolve a bookmark under `pt` without `ElementFromPoint`, mirroring the tab
// hit-testing approach (see the comment block above `FindTabAt`).
// Every scan stays out of web content: the anchored subtrees have no content
// branch, and the discovery walk is the chrome-only BFS.
ComPtr<IUIAutomationElement> FindBookmarkCoveringPoint(UiaSession* session,
                                                       HWND window,
                                                       POINT pt) {
  // A page click is below `TopContainerView`. Views pass no click on to a child
  // outside their own bounds, so no bookmark there needs a search.
  WindowUi& ui = GetWindowUi(session, window);
  const auto is_outside_top_container = [&] {
    return HasArea(ui.top_container) && !ContainsPoint(ui.top_container, pt);
  };
  if (is_outside_top_container()) {
    return nullptr;
  }

  const auto window_element = GetElementFromWindow(*session, window);
  if (!window_element) {
    return nullptr;
  }

  // Main browser window: anchor the scan to `TopContainerView`, the content-
  // free sibling of the page branch. `BookmarkButton` only ever lives in the
  // bookmark bar beneath it, so no narrowing to `BookmarkBarView` is needed.
  // The BFS (not a root-scoped `FindFirst`) matters on windows that lack
  // `TopContainerView`, e.g. undocked DevTools: pre-order `FindFirst` walks
  // the entire renderer tree before failing and switches web-contents
  // accessibility on, the #270 failure mode.
  if (const auto top_container = FindTopContainer(*session, window_element)) {
    ui.top_container = top_container;
    if (is_outside_top_container()) {
      return nullptr;
    }
    const auto bookmark = FindBookmarkInAnchor(
        top_container, session->class_conditions.bookmark_button, pt);
    return bookmark && !IsUnderSuggestions(*session, window_element, pt)
               ? bookmark
               : nullptr;
  }

  // `FindBarHost` is a separate widget positioned from
  // `BrowserView::find_bar_host_view()` (chrome/browser/ui/views/
  // find_bar_host.cc and frame/browser_view.h). While it is visible, UIA can
  // expose only `FindBarView` from the root HWND. Point lookup still reaches
  // uncovered browser chrome, but keep it gated on a Views HWND so a page
  // click never crosses `Chrome_RenderWidgetHostHWND`.
  const HWND point_window = WindowFromPoint(pt);
  if (point_window && IsChromeWindow(point_window)) {
    ComPtr<IUIAutomationElement> pointed;
    if (SUCCEEDED(session->automation->ElementFromPoint(
            pt, pointed.ReleaseAndGetAddressOf())) &&
        IsValidBookmark(pointed)) {
      return pointed;
    }
  }

  // Bookmark folder menu: its own top-level popup window, all views, so the
  // window root is a safe anchor for the subtree `FindAll`. Windows that host
  // web content without `TopContainerView` (undocked DevTools again) must be
  // screened out first, or that `FindAll` crosses the renderer tree. Items
  // are `MenuItemView` (separators share the class but `IsValidBookmark`
  // rejects them).
  if (WindowHostsWebContent(window)) {
    return nullptr;
  }
  return FindBookmarkInAnchor(window_element,
                              session->class_conditions.menu_item_view, pt);
}

void FindAddressBar(const UiaSession& session, WindowUi* ui) {
  IUIAutomationTreeWalker* walker = session.control_view_walker.Get();
  const auto top_container =
      FindTopContainer(session, GetElementFromWindow(session, ui->window));
  ui->address_bar = FindShallowDescendantByClasses(
      walker, top_container, {L"OmniboxViewViews"}, /*max_visited=*/256);
  // The web view can also be there for the buttons alone, so it comes second.
  ui->is_address_bar_web = !ui->address_bar;
  if (ui->is_address_bar_web) {
    ui->address_bar = FindShallowDescendantByClasses(
        walker, top_container, {L"WebUIToolbarWebView"}, /*max_visited=*/256);
  }
}

// Whether the address bar in `toolbar` has the focus. That is the web view that
// draws the address bar and the buttons beside it with
// `features::kWebUILocationBar`
// (chrome/browser/ui/views/toolbar/webui_toolbar_web_view.cc).
//
// All there that takes the focus but the address bar is a button, so look for
// none: with a suggestion selected by an arrow key the focus is on an element
// beside the text field (`ariaActiveDescendantElement` in
// chrome/browser/resources/webui_toolbar/readonly_omnibox.ts). At the first
// look Chrome has yet to build this page's tree, and the focus is on the page
// itself. Whatever has it there, take it for the address bar: that is the
// likelier one, and waiting for the tree here would keep Chrome from building
// it.
//
// Reading this page is fine: since Chrome 160 it doesn't turn on the
// accessibility of the others (`IsNativeAdaptedWebContents` in
// ui/accessibility/platform/ax_platform_node_win.cc).
bool IsWebOmniboxFocused(const UiaSession& session,
                         const ComPtr<IUIAutomationElement>& toolbar) {
  ScopedVariant yes;
  yes.Ref().vt = VT_BOOL;
  yes.Ref().boolVal = VARIANT_TRUE;
  ComPtr<IUIAutomationCondition> has_focus;
  ComPtr<IUIAutomationElement> in_toolbar;
  CONTROLTYPEID type = 0;
  if (!toolbar ||
      FAILED(session.automation->CreatePropertyCondition(
          UIA_HasKeyboardFocusPropertyId, yes.Ref(),
          has_focus.ReleaseAndGetAddressOf())) ||
      FAILED(toolbar->FindFirstBuildCache(
          TreeScope_Subtree, has_focus.Get(), session.raw_view_request.Get(),
          in_toolbar.ReleaseAndGetAddressOf())) ||
      !in_toolbar || FAILED(in_toolbar->get_CurrentControlType(&type)) ||
      type == UIA_ButtonControlTypeId) {
    return false;
  }
  // The toolbar's page remembers its focus while another page has the keyboard.
  // To compare the two takes no property that turns accessibility on
  // (`NotifyAPIObserverForPropertyRequest` in the file above).
  ComPtr<IUIAutomationElement> focused;
  BOOL same = FALSE;
  return SUCCEEDED(session.automation->GetFocusedElementBuildCache(
             session.raw_view_request.Get(),
             focused.ReleaseAndGetAddressOf())) &&
         focused &&
         SUCCEEDED(session.automation->CompareElements(in_toolbar.Get(),
                                                       focused.Get(), &same)) &&
         same;
}

}  // namespace

// Resolve tabs through the root window's UIA tree instead of via
// `IUIAutomation::ElementFromPoint`. UIA's documented contract for point
// lookup is mouse-input-equivalence: the provider returned must
// "correspond to the element that would receive mouse input at the
// specified point" (`IRawElementProviderFragmentRoot::ElementProviderFrom-
// Point` on Microsoft Learn). UIAutomationCore therefore routes through
// Win32 hit-testing — `WindowFromPoint`/`ChildWindowFromPointEx` first,
// then the resulting HWND's fragment-root provider — so a child HWND with
// its own provider unconditionally shadows its parent for any point inside
// the child's rect.

// Chromium's `LegacyRenderWidgetHostHWND` (class
// `Chrome_RenderWidgetHostHWND`, see content/browser/renderer_host/
// legacy_render_widget_host_win.h) is a child HWND "the same size as the
// content area" kept for screen-reader and legacy-trackpad-driver compat.
// It covers the tab strip y-range and stays parented under
// `Chrome_WidgetWin_1` even when DevTools is undocked, so
// `ElementFromPoint` over a tab returns a node from its fragment tree
// instead of the `Tab`. Chromium would have to implement
// `IRawElementProviderHwndOverride` upstream to fix this in UIA itself.

// Querying the tab container from the root window via `ElementFromHandle`
// sidesteps HWND routing; the per-tab `PtInRect` still rejects clicks that miss
// every tab.
std::optional<TabHit> FindTabAt(POINT pt) {
  UiaSession* session = GetUiaSession();
  if (!session) {
    return std::nullopt;
  }

  const HWND root = GetChromeRootWindowAt(pt);
  if (!root) {
    return std::nullopt;
  }

  TabUiCache* ui = GetValidatedTabUi(session, root, &pt);
  if (!ui) {
    return std::nullopt;
  }

  const auto tab = FindTabElementAt(*session, ui->container, pt);
  if (!tab) {
    return std::nullopt;
  }
  return TabHit{.element = tab,
                .id = GetTabId(tab),
                .on_close_button = IsOnTabCloseButton(*session, tab, pt)};
}

TabClose WhatCloses(HWND hwnd, const TabId& pressed, const TabId& released) {
  UiaSession* session = GetUiaSession();
  TabUiCache* ui = session ? GetValidatedTabUi(session, hwnd) : nullptr;
  if (!ui) {
    return {};
  }
  return session->closing_tabs.WhatCloses(ReadTabStrip(*session, ui->container),
                                          pressed, released, GetTickCount64());
}

bool SelectTab(const TabHit& hit) {
  ComPtr<IUnknown> pattern;
  HRESULT hr = hit.element->GetCurrentPattern(UIA_SelectionItemPatternId,
                                              pattern.ReleaseAndGetAddressOf());
  if (FAILED(hr) || !pattern) {
    DebugLog("UIA: tab selection item pattern unavailable");
    return false;
  }

  ComPtr<IUIAutomationSelectionItemPattern> selection_item;
  hr = pattern->QueryInterface(
      IID_PPV_ARGS(selection_item.ReleaseAndGetAddressOf()));
  if (FAILED(hr) || !selection_item) {
    DebugLog("UIA: tab selection item QueryInterface failed");
    return false;
  }

  BOOL selected = FALSE;
  if (SUCCEEDED(selection_item->get_CurrentIsSelected(&selected)) && selected) {
    return false;
  }

  hr = selection_item->Select();
  if (FAILED(hr)) {
    DebugLog("UIA: tab Select failed");
    return false;
  }
  return true;
}

bool IsWindowFullScreen(HWND hwnd) {
  RECT window_rect;
  if (!GetWindowRect(hwnd, &window_rect)) {
    return false;
  }

  const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
  if (!monitor) {
    return false;
  }

  MONITORINFO monitor_info = {sizeof(monitor_info)};
  if (!GetMonitorInfoW(monitor, &monitor_info)) {
    return false;
  }

  return window_rect.left == monitor_info.rcMonitor.left &&
         window_rect.top == monitor_info.rcMonitor.top &&
         window_rect.right == monitor_info.rcMonitor.right &&
         window_rect.bottom == monitor_info.rcMonitor.bottom;
}

std::optional<OpenTabs> FindOpenTabs(HWND hwnd) {
  UiaSession* session = GetUiaSession();
  if (!session) {
    return std::nullopt;
  }

  // The validated resolve proves the cached container is still alive, so the
  // search below can't find nothing in a dead element.
  TabUiCache* ui = GetValidatedTabUi(session, hwnd);
  if (!ui) {
    return std::nullopt;
  }

  std::vector<Tab> tabs = session->closing_tabs.Open(
      ReadTabStrip(*session, ui->container), GetTickCount64());
  OpenTabs open_tabs{.count = static_cast<int>(tabs.size())};
  std::erase_if(tabs, [](const Tab& tab) { return !tab.selected; });
  if (tabs.size() == 1) {
    open_tabs.selected = tabs.front().id;
  }
  return open_tabs;
}

void NoteClosingTab(const TabId& tab) {
  if (UiaSession* session = GetUiaSession()) {
    session->closing_tabs.Add(tab, GetTickCount64());
  }
}

// The wheel path used `IUIAutomation::ElementFromPoint`, whose HWND routing
// descends into the renderer accessibility tree whenever the pointer is over
// the page (the same mechanism the bookmark path dropped for issue #270's
// sibling fix in `IsOnBookmark`). With `wheel_tab` on -- the default -- every
// scroll tick over web content paid that walk and switched web-contents
// accessibility on. A rectangle test against the cached tab strip region
// covers the same UI (tabs, new-tab button, grab handle, vertical strip) with
// no per-tick tree access at all.
bool IsOnTabBar(POINT pt) {
  UiaSession* session = GetUiaSession();
  if (!session) {
    return false;
  }

  const HWND root = GetChromeRootWindowAt(pt);
  if (!root) {
    return false;
  }

  return GetValidatedTabUi(session, root, &pt) != nullptr;
}

bool IsOnBookmark(POINT pt) {
  UiaSession* session = GetUiaSession();
  if (!session) {
    return false;
  }

  // Climb to the top-level window with `GA_ROOT` before gating and anchoring is
  // needed. On secondary windows/monitors `WindowFromPoint` over a bookmark can
  // return a child window -- the content area's `Chrome_RenderWidgetHostHWND`,
  // or a child whose class is `Chrome_WidgetWin_1` as well. Gating on the bare
  // handle then either rejects the click outright (render-widget host) or
  // anchors the search to the content subtree and misses the bookmark bar on
  // the top-level tree -- the #238 regression from dropping `GA_ROOT`. Web
  // content is still screened out downstream since the search anchors
  // `TopContainerView`, so a real page click lands in no `BookmarkButton` rect.
  const HWND root = GetChromeRootWindowAt(pt);
  if (!root) {
    return false;
  }

  return FindBookmarkCoveringPoint(session, root, pt) != nullptr;
}

// Asks the address bar whether it has the focus. The focused element itself can
// be in the page, and reading one there makes Chrome keep every page's
// accessibility tree from then on (issue #270). Chrome's focused window can't
// tell the two apart: it is the browser window either way.
bool IsOmniboxFocused() {
  UiaSession* session = GetUiaSession();
  const HWND focus = GetFocus();
  if (!session || !focus) {
    return false;
  }
  WindowUi& ui = GetWindowUi(session, GetAncestor(focus, GA_ROOT));
  if (!HasArea(ui.address_bar)) {
    FindAddressBar(*session, &ui);
  }
  if (ui.is_address_bar_web) {
    return IsWebOmniboxFocused(*session, ui.address_bar);
  }
  BOOL focused = FALSE;
  return ui.address_bar &&
         SUCCEEDED(ui.address_bar->get_CurrentHasKeyboardFocus(&focused)) &&
         focused;
}

bool IsOnNewTab(HWND hwnd, const std::vector<std::wstring>& extra_tab_names) {
  UiaSession* session = GetUiaSession();
  if (!session) {
    return false;
  }

  TabUiCache* ui = GetValidatedTabUi(session, hwnd);
  if (!ui) {
    return false;
  }

  const auto selected_tab = FindSelectedTabElement(*session, ui->container);
  if (!selected_tab) {
    DebugLog("UIA: New Tab check: no selected tab");
    return false;
  }

  const auto selected_name =
      GetStringProperty(selected_tab, UIA_NamePropertyId);
  if (!selected_name) {
    DebugLog("UIA: New Tab check: the selected tab has no name");
    return false;
  }

  const auto std_name = GetNewTabButtonName(*session, *ui);
  if (std_name && IsNewTabPageTitle(*selected_name, *std_name)) {
    return true;
  }

  for (size_t i = 0; i < extra_tab_names.size(); ++i) {
    if (!extra_tab_names[i].empty() &&
        selected_name->contains(extra_tab_names[i])) {
      return true;
    }
  }

  DebugLog(
      "UIA: New Tab check: the selected tab's name contains neither "
      "'{}' nor a new_tab_disable_name",
      std_name ? *std_name : L"(no New Tab button)");
  return false;
}

namespace {

std::wstring DescribeWindowAt(HWND hwnd) {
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

std::wstring DescribeElementAt(POINT pt) {
  const HWND hwnd = WindowFromPoint(pt);
  if (!hwnd || !IsChromeWindow(hwnd)) {
    return DescribeWindowAt(hwnd);
  }
  const UiaSession* session = GetUiaSession();
  if (!session) {
    return L"no UI Automation";
  }
  ComPtr<IUIAutomationElement> element;
  if (FAILED(session->automation->ElementFromPoint(
          pt, element.ReleaseAndGetAddressOf())) ||
      !element) {
    return L"no element";
  }
  return DescribeAncestors(*session, element);
}
