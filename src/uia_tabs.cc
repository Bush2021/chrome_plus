#include "uia_tabs.h"

#include <uiautomation.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chromewindow.h"
#include "debuglog.h"
#include "tabstrip.h"
#include "uia_log.h"
#include "uia_session.h"
#include "uia_tree.h"

namespace {

constexpr std::initializer_list<std::wstring_view> kTabStripRegionClasses = {
    // `tabs::kTabStripUnification` chooses between the horizontal ones
    // (chrome/browser/ui/views/frame/horizontal_tab_strip_region_view.h).
    L"HorizontalTabStripRegionViewOld", L"HorizontalTabStripRegionViewNew",
    L"VerticalTabStripRegionView"};

UiaElement FindBrowserViewFromTopChrome(const UiaSession& session,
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

  UiaElement element;
  if (FAILED(session.automation->ElementFromPoint(
          point, element.ReleaseAndGetAddressOf())) ||
      !element) {
    return nullptr;
  }

  constexpr int kMaxAncestorDepth = 12;
  for (int depth = 0; element && depth < kMaxAncestorDepth; ++depth) {
    if (HasClass(element, {L"BrowserView"})) {
      return element;
    }
    element = GetParent(session.control_view_walker.Get(), element);
  }
  return nullptr;
}

// A window resolves its tab UI again when it enters or leaves fullscreen, and
// windows of one kind resolve alike, so the debug log gets each outcome once.
// `signature` leaves out what differs between such repeats: the window and the
// rectangles. Only the UI thread, where the input hooks run, resolves.
std::vector<std::wstring> logged_outcomes;

// Not in the session, which typing alone shouldn't start.
ClosingTabs closing_tabs;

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

// Resolves the tab container inside an already validated tab strip region.
// The region subtree is content-free, so scoped `FindFirst` is safe here. Trust
// is anchored on the region itself: popup windows expose none of
// `kTabStripRegionClasses`, so tab-like nodes elsewhere can never be
// misclassified as a tab strip.
std::optional<TabContainer> FindTabContainerInRegion(const UiaSession& session,
                                                     const UiaElement& region) {
  // The unified subtree is `TabStripView ▸ ScrollView ▸ Viewport ▸
  // UnpinnedTabContainerView ▸ TabView`, and pinned tabs are in a
  // `PinnedTabContainerView` in a `ScrollView` beside it. The scoped
  // `FindFirst` also matters functionally: Chromium materializes this subtree
  // lazily, and tree-walker navigation below `TabStripView` returns no children
  // until a scoped Find query has touched it.
  if (const auto container =
          FindDescendant(region, session.classes.tab_strip_view)) {
    return TabContainer{container, TabContainerKind::kUnified};
  }

  if (const auto tab_strip =
          FindDescendant(region, session.classes.tab_strip_drag_context)) {
    if (const auto container =
            FindSibling(session.control_view_walker.Get(), tab_strip,
                        {L"TabContainer", L"TabContainerImpl"})) {
      return TabContainer{container, TabContainerKind::kClassic};
    }
  }

  if (const auto container =
          FindDescendant(region, session.classes.classic_tab_container)) {
    return TabContainer{container, TabContainerKind::kClassic};
  }
  return std::nullopt;
}

UiaElement FindTabStripRegion(const UiaSession& session,
                              const UiaElement& anchor) {
  return FindShallowDescendant(session.control_view_walker.Get(), anchor,
                               kTabStripRegionClasses,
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
                     const UiaElement& anchor,
                     const UiaElement& region,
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
  const auto browser_view = FindShallowDescendant(
      walker, anchor, {L"BrowserView"}, /*max_visited=*/64);
  const UiaElement& root = browser_view ? browser_view : anchor;
  const std::vector<UiaElement> children = GetChildren(walker, root);
  std::wstring signature = browser_view ? L"no region:" : L"no BrowserView:";
  for (const UiaElement& child : children) {
    signature += L" " + GetClassText(child);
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

TabUiCache* ResolveTabUi(UiaSession& session, HWND hwnd) {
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

  const auto window_element = GetElementFromWindow(session, hwnd);
  if (!window_element) {
    return nullptr;
  }

  UiaElement anchor = window_element;
  std::wstring_view route;
  auto region = FindTabStripRegion(session, anchor);
  if (!region && !fullscreen &&
      FindShallowDescendant(session.control_view_walker.Get(), window_element,
                            {L"FindBarView"},
                            /*max_visited=*/32)) {
    // `FindBarHost` owns a separate Widget parented to the browser's native
    // view. While it is visible, `ElementFromHandle` can expose only that
    // widget's UIA fragment instead of `BrowserView`.
    // https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/ui/views/find_bar_host.cc
    route = L" (found with the find bar open)";
    if (const auto browser_view = FindBrowserViewFromTopChrome(session, hwnd)) {
      anchor = browser_view;
      region = FindTabStripRegion(session, anchor);
    } else if (IsDebugLogEnabled() &&
               IsNewForLog(L"find bar hides BrowserView")) {
      DebugLog(
          "UIA: window {}: the find bar hides BrowserView, and the "
          "top-left corner doesn't lead to it",
          WindowId(hwnd));
    }
  }

  if (region) {
    if (auto container = FindTabContainerInRegion(session, region)) {
      cache.region = region;
      cache.container = std::move(*container);
      LogResolvedTabUi(hwnd, cache, route);
      return &cache;
    }
    LogMissingTabUi(session, hwnd, anchor, region, fullscreen);
    return nullptr;
  }

  if (fullscreen) {
    // In fullscreen Chrome hides the tab strip from the control view, so fall
    // back to the raw view -- still the chrome-only walk, with a larger
    // budget because the raw view exposes more nodes per level. Limiting the
    // fallback to fullscreen keeps popups from being misclassified as tabbed
    // browser windows.
    if (const auto container = FindShallowDescendant(
            session.raw_view_walker.Get(), window_element,
            {L"TabContainer", L"TabContainerImpl", L"TabStripView"},
            /*max_visited=*/512)) {
      const TabContainerKind kind = HasClass(container, {L"TabStripView"})
                                        ? TabContainerKind::kUnified
                                        : TabContainerKind::kClassic;
      cache.container = TabContainer{container, kind};
      LogResolvedTabUi(hwnd, cache, L" (fullscreen)");
      return &cache;
    }
  }

  LogMissingTabUi(session, hwnd, anchor, nullptr, fullscreen);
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
TabUiCache* GetValidatedTabUi(UiaSession& session,
                              HWND hwnd,
                              const POINT* pt = nullptr) {
  for (int attempt = 0; attempt < 2; ++attempt) {
    TabUiCache* ui = ResolveTabUi(session, hwnd);
    if (!ui) {
      return nullptr;
    }

    const UiaElement& gate = ui->region ? ui->region : ui->container.element;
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

bool IsSelected(const UiaElement& tab) {
  ScopedVariant is_selected;
  return SUCCEEDED(tab->GetCurrentPropertyValue(
             UIA_SelectionItemIsSelectedPropertyId, is_selected.Ptr())) &&
         is_selected.Ref().vt == VT_BOOL &&
         is_selected.Ref().boolVal == VARIANT_TRUE;
}

// With `request`, searches the view it gives rather than the control view.
std::vector<UiaElement> FindTabElements(
    const UiaSession& session,
    const TabContainer& container,
    IUIAutomationCacheRequest* request = nullptr) {
  // Classic tabs are direct children of the trusted container. Unified tabs are
  // found with a subtree search once the container is known to be credible.
  return container.kind == TabContainerKind::kClassic
             ? FindAll(container.element, TreeScope_Children,
                       session.classes.tab, request)
             : FindAll(container.element, TreeScope_Subtree,
                       session.classes.tab_view, request);
}

bool IsOnTabCloseButton(const UiaSession& session,
                        const UiaElement& tab_element,
                        POINT pt) {
  const auto close_button =
      FindDescendant(tab_element, session.classes.tab_close_button);
  return ContainsPoint(close_button, pt);
}

// Searches the raw view: fullscreen hides the tab strip from the control
// view, which is the default filter of `FindAll`, so a plain search finds no
// tab there (issue #299). Hit-testing keeps the control view because the
// hidden tabs still report their strip rectangle, which overlaps the
// bookmark bar on the fullscreen New Tab page. The raw view also returns tabs
// hidden in a collapsed group. A tree walker can't replace the search: the
// unified strip of Chrome 152 creates the accessibility nodes of its tabs only
// when a Find reaches them, and until then a walker sees none (issue #275).
std::vector<UiaElement> FindRawTabElements(const UiaSession& session,
                                           const TabContainer& container) {
  return FindTabElements(session, container, session.raw_view_request.Get());
}

UiaElement FindSelectedTabElement(const UiaSession& session,
                                  const TabContainer& tab_container) {
  return FirstWhere(FindRawTabElements(session, tab_container), IsSelected);
}

TabId GetTabId(const UiaElement& tab) {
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
UiaElement FindRawTabStripRegionAncestor(const UiaSession& session,
                                         UiaElement element) {
  while (element && !HasClass(element, kTabStripRegionClasses)) {
    element = GetParent(session.raw_view_walker.Get(), element);
  }
  return element;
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
  IUIAutomationCacheRequest* const request =
      ui.region ? nullptr : session.raw_view_request.Get();
  UiaElement button =
      FindDescendant(region, session.classes.new_tab_button, request);
  if (!button) {
    button = FindDescendant(region, session.classes.tab_strip_control_button,
                            request);
  }

  auto name = GetStringProperty(button, UIA_NamePropertyId);
  if (name && !name->empty()) {
    cached_name = name;
  }
  return cached_name;
}

std::wstring GetWindowTitle(HWND hwnd) {
  std::wstring title(::GetWindowTextLengthW(hwnd) + 1, L'\0');
  title.resize(
      ::GetWindowTextW(hwnd, title.data(), static_cast<int>(title.size())));
  return title;
}

// The tab that a click at `pt` reaches.
UiaElement FindTabElementAt(const UiaSession& session,
                            const TabContainer& tab_container,
                            POINT pt) {
  const auto contains_point = [pt](const UiaElement& element) {
    return ContainsPoint(element, pt);
  };
  if (tab_container.kind == TabContainerKind::kClassic) {
    return FirstWhere(FindTabElements(session, tab_container), contains_point);
  }

  // Tabs scrolled out of a `ScrollView` keep their rectangles, which then lie
  // under what is beside it: the pinned tabs, the New Tab button.
  // (`ViewAXPlatformNodeDelegate::GetBoundsRect` in
  // ui/views/accessibility/view_ax_platform_node_delegate.cc doesn't clip)
  const auto scroll_view =
      FirstWhere(FindAll(tab_container.element, TreeScope_Subtree,
                         session.classes.scroll_view),
                 contains_point);
  const auto tabs = FindTabElements(session, {scroll_view, tab_container.kind});
  // A tab that is closing overlaps the next one, which gets the click.
  const auto open_tab = FirstWhere(tabs, [&](const UiaElement& element) {
    return contains_point(element) &&
           !closing_tabs.IsClosing(GetTabId(element));
  });
  return open_tab ? open_tab : FirstWhere(tabs, contains_point);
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
//
// Chromium's `LegacyRenderWidgetHostHWND` (class
// `Chrome_RenderWidgetHostHWND`, see content/browser/renderer_host/
// legacy_render_widget_host_win.h) is a child HWND "the same size as the
// content area" kept for screen-reader and legacy-trackpad-driver compat.
// It covers the tab strip y-range and stays parented under
// `Chrome_WidgetWin_1` even when DevTools is undocked, so
// `ElementFromPoint` over a tab returns a node from its fragment tree
// instead of the `Tab`. Chromium would have to implement
// `IRawElementProviderHwndOverride` upstream to fix this in UIA itself.
//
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

  TabUiCache* ui = GetValidatedTabUi(*session, root, &pt);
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
  TabUiCache* ui = session ? GetValidatedTabUi(*session, hwnd) : nullptr;
  if (!ui) {
    return {};
  }
  return closing_tabs.WhatCloses(ReadTabStrip(*session, ui->container), pressed,
                                 released, GetTickCount64());
}

bool SelectTab(const TabHit& hit) {
  Microsoft::WRL::ComPtr<IUIAutomationSelectionItemPattern> selection_item;
  if (FAILED(hit.element->GetCurrentPatternAs(
          UIA_SelectionItemPatternId,
          IID_PPV_ARGS(selection_item.ReleaseAndGetAddressOf()))) ||
      !selection_item) {
    DebugLog("UIA: tab selection item pattern unavailable");
    return false;
  }

  BOOL selected = FALSE;
  if (SUCCEEDED(selection_item->get_CurrentIsSelected(&selected)) && selected) {
    return false;
  }

  if (FAILED(selection_item->Select())) {
    DebugLog("UIA: tab Select failed");
    return false;
  }
  return true;
}

std::optional<OpenTabs> FindOpenTabs(HWND hwnd) {
  UiaSession* session = GetUiaSession();
  if (!session) {
    return std::nullopt;
  }

  // The validated resolve proves the cached container is still alive, so the
  // search below can't find nothing in a dead element.
  TabUiCache* ui = GetValidatedTabUi(*session, hwnd);
  if (!ui) {
    return std::nullopt;
  }

  std::vector<Tab> tabs = closing_tabs.Open(
      ReadTabStrip(*session, ui->container), GetTickCount64());
  OpenTabs open_tabs{.count = static_cast<int>(tabs.size())};
  std::erase_if(tabs, [](const Tab& tab) { return !tab.selected; });
  if (tabs.size() == 1) {
    open_tabs.selected = tabs.front().id;
  }
  return open_tabs;
}

void NoteClosingTab(const Tab& tab) {
  closing_tabs.Add(tab, GetTickCount64());
}

void NoteSelectedTabs(HWND hwnd) {
  // Most input comes when no tab is closing. It doesn't pay for the search.
  if (closing_tabs.AllSelected()) {
    return;
  }
  UiaSession* session = GetUiaSession();
  TabUiCache* ui = session ? GetValidatedTabUi(*session, hwnd) : nullptr;
  closing_tabs.NoteSelected(
      ui ? ReadTabStrip(*session, ui->container) : TabStrip(),
      GetTickCount64());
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

  return GetValidatedTabUi(*session, root, &pt) != nullptr;
}

bool IsOnNewTab(HWND hwnd, const std::vector<std::wstring>& extra_tab_names) {
  UiaSession* session = GetUiaSession();
  if (!session) {
    return false;
  }

  TabUiCache* ui = GetValidatedTabUi(*session, hwnd);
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
  if (std_name &&
      IsNewTabPage(*selected_name, GetWindowTitle(hwnd), *std_name)) {
    return true;
  }

  for (const std::wstring& name : extra_tab_names) {
    if (!name.empty() && selected_name->contains(name)) {
      return true;
    }
  }

  DebugLog(
      "UIA: New Tab check: the selected tab isn't '{}', and its name contains "
      "no new_tab_disable_name",
      std_name ? *std_name : L"(no New Tab button)");
  return false;
}
