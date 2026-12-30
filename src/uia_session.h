#ifndef CHROME_PLUS_SRC_UIA_SESSION_H_
#define CHROME_PLUS_SRC_UIA_SESSION_H_

#include <uiautomation.h>
#include <windows.h>
#include <wrl/client.h>

#include <list>

#include "com_initializer.h"
#include "tabstrip.h"
#include "uia_tree.h"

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

struct TabContainer {
  UiaElement element;
  TabContainerKind kind = TabContainerKind::kClassic;
};

// Tab UI resolved for one top-level window, kept until validation fails.
struct TabUiCache {
  // Windows without tab UI (popups, app windows) would re-run the resolve on
  // every click; remember the failure and retry at most once a second.
  ULONGLONG retry_after_ticks = 0;
  // Null when the container came from the fullscreen raw-view fallback (the
  // control view hides the tab strip region there).
  UiaElement region;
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
  UiaElement top_container;
  // `OmniboxViewViews`, or the web view that has the address bar in it.
  UiaElement address_bar;
  bool is_address_bar_web = false;
};

// Conditions that match elements by class.
struct ClassConditions {
  ElementCondition tab_strip_drag_context;
  ElementCondition classic_tab_container;
  ElementCondition tab_strip_view;
  ElementCondition tab;
  ElementCondition tab_view;
  ElementCondition tab_close_button;
  ElementCondition bookmark_button;
  ElementCondition menu_item_view;
  ElementCondition scroll_view;
  ElementCondition new_tab_button;
  ElementCondition tab_strip_control_button;
};

struct UiaSession {
  ComInitializer com_initializer;
  bool init_attempted = false;
  bool init_succeeded = false;
  Microsoft::WRL::ComPtr<IUIAutomation> automation;
  Microsoft::WRL::ComPtr<IUIAutomationTreeWalker> control_view_walker;
  Microsoft::WRL::ComPtr<IUIAutomationTreeWalker> raw_view_walker;
  // Makes `FindDescendant` and `FindAll` search the raw view.
  Microsoft::WRL::ComPtr<IUIAutomationCacheRequest> raw_view_request;
  ClassConditions classes;
  // The last used one first. A list, so that references stay valid.
  std::list<WindowUi> windows;
  ClosingTabs closing_tabs;
};

// Returns this thread's session, or null when UI Automation doesn't start.
[[nodiscard]] UiaSession* GetUiaSession();

[[nodiscard]] WindowUi& GetWindowUi(UiaSession& session, HWND hwnd);

[[nodiscard]] UiaElement GetElementFromWindow(const UiaSession& session,
                                              HWND hwnd);

// `TopContainerView` holds what is above the page. Null in windows that have
// none, such as menus and undocked DevTools, and while the find bar hides it
// (see `ResolveTabUi`).
[[nodiscard]] UiaElement FindTopContainer(const UiaSession& session,
                                          const UiaElement& window_element);

#endif  // CHROME_PLUS_SRC_UIA_SESSION_H_
