#include "uia_bookmark.h"

#include <uiautomation.h>
#include <windows.h>

#include <array>
#include <string_view>

#include "chromewindow.h"
#include "uia_session.h"
#include "uia_tree.h"

namespace {

bool IsValidBookmark(const UiaElement& element) {
  if (!HasClass(element, {L"BookmarkButton", L"MenuItemView"})) {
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

UiaElement FindBookmarkIn(const UiaElement& root,
                          const ElementCondition& item_condition,
                          POINT pt) {
  return FirstWhere(FindAll(root, TreeScope_Subtree, item_condition),
                    [pt](const UiaElement& element) {
                      return ContainsPoint(element, pt) &&
                             IsValidBookmark(element);
                    });
}

// True when the address bar's open suggestions cover `pt`. Chrome 162 draws
// them inside the browser window, where they leave `BookmarkButton` below them
// in the tree with its rectangle (issue #162). The frame's own rectangle
// includes its shadow, which lets clicks through, so test what it holds
// (chrome/browser/ui/views/omnibox/rounded_omnibox_results_frame.cc).
bool IsUnderSuggestions(const UiaSession& session,
                        const UiaElement& window_element,
                        POINT pt) {
  const auto frame = FindShallowDescendant(
      session.control_view_walker.Get(), window_element,
      {L"RoundedOmniboxResultsFrame"}, /*max_visited=*/32);
  UiaElement suggestions;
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

// Resolve a bookmark under `pt` without `ElementFromPoint`, mirroring the tab
// hit-testing approach (see the comment block above `FindTabAt`).
// Every scan stays out of web content: the anchored subtrees have no content
// branch, and the discovery walk is the chrome-only BFS.
UiaElement FindBookmarkAt(UiaSession& session, HWND window, POINT pt) {
  // A page click is below `TopContainerView`. Views pass no click on to a child
  // outside their own bounds, so no bookmark there needs a search.
  WindowUi& ui = GetWindowUi(session, window);
  const auto is_outside_top_container = [&] {
    return HasArea(ui.top_container) && !ContainsPoint(ui.top_container, pt);
  };
  if (is_outside_top_container()) {
    return nullptr;
  }

  const auto window_element = GetElementFromWindow(session, window);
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
  if (const auto top_container = FindTopContainer(session, window_element)) {
    ui.top_container = top_container;
    if (is_outside_top_container()) {
      return nullptr;
    }
    const auto bookmark =
        FindBookmarkIn(top_container, session.classes.bookmark_button, pt);
    return bookmark && !IsUnderSuggestions(session, window_element, pt)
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
    UiaElement pointed;
    if (SUCCEEDED(session.automation->ElementFromPoint(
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
  return FindBookmarkIn(window_element, session.classes.menu_item_view, pt);
}

}  // namespace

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

  return FindBookmarkAt(*session, root, pt) != nullptr;
}
