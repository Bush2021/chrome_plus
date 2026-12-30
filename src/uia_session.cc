#include "uia_session.h"

#include <uiautomation.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <list>
#include <string_view>

#include "chromewindow.h"
#include "debuglog.h"
#include "uia_tree.h"

namespace {

ElementCondition CreateClassCondition(IUIAutomation* automation,
                                      std::wstring_view class_name) {
  ScopedVariant value;
  value.Ref().vt = VT_BSTR;
  value.Ref().bstrVal = SysAllocStringLen(class_name.data(),
                                          static_cast<UINT>(class_name.size()));
  ElementCondition condition;
  if (!value.Ref().bstrVal || FAILED(automation->CreatePropertyCondition(
                                  UIA_ClassNamePropertyId, value.Ref(),
                                  condition.ReleaseAndGetAddressOf()))) {
    return nullptr;
  }
  return condition;
}

bool CreateClassConditions(IUIAutomation* automation,
                           ClassConditions& conditions) {
  const struct {
    std::wstring_view class_name;
    ElementCondition& condition;
  } classes[] = {
      {L"TabStrip::TabDragContextImpl", conditions.tab_strip_drag_context},
      {L"TabStripView", conditions.tab_strip_view},
      {L"Tab", conditions.tab},
      {L"TabView", conditions.tab_view},
      {L"TabCloseButton", conditions.tab_close_button},
      {L"BookmarkButton", conditions.bookmark_button},
      {L"MenuItemView", conditions.menu_item_view},
      {L"ScrollView", conditions.scroll_view},
      {L"NewTabButton", conditions.new_tab_button},
      {L"TabStripControlButton", conditions.tab_strip_control_button},
  };
  for (const auto& [class_name, condition] : classes) {
    condition = CreateClassCondition(automation, class_name);
    if (!condition) {
      return false;
    }
  }

  // Chrome 158 merged TabContainerImpl into TabContainer. Both names are
  // needed while stable Chrome still uses the subclass: crrev.com/c/8625829.
  const auto tab_container = CreateClassCondition(automation, L"TabContainer");
  const auto tab_container_impl =
      CreateClassCondition(automation, L"TabContainerImpl");
  return tab_container && tab_container_impl &&
         SUCCEEDED(automation->CreateOrCondition(
             tab_container.Get(), tab_container_impl.Get(),
             conditions.classic_tab_container.ReleaseAndGetAddressOf()));
}

bool Initialize(UiaSession& session) {
  if (!session.com_initializer.IsInitialized()) {
    DebugLog("UIA: COM initialization failed");
    return false;
  }

  if (FAILED(CoCreateInstance(
          CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
          IID_PPV_ARGS(session.automation.ReleaseAndGetAddressOf())))) {
    DebugLog("UIA: CoCreateInstance(CUIAutomation) failed");
    return false;
  }

  if (FAILED(session.automation->get_ControlViewWalker(
          &session.control_view_walker)) ||
      !session.control_view_walker) {
    DebugLog("UIA: get_ControlViewWalker failed");
    return false;
  }

  if (FAILED(session.automation->get_RawViewWalker(&session.raw_view_walker)) ||
      !session.raw_view_walker) {
    DebugLog("UIA: get_RawViewWalker failed");
    return false;
  }

  ElementCondition true_condition;
  if (FAILED(session.automation->CreateCacheRequest(
          session.raw_view_request.ReleaseAndGetAddressOf())) ||
      FAILED(session.automation->CreateTrueCondition(
          true_condition.ReleaseAndGetAddressOf())) ||
      FAILED(session.raw_view_request->put_TreeFilter(true_condition.Get()))) {
    DebugLog("UIA: failed to create raw view cache request");
    return false;
  }

  if (!CreateClassConditions(session.automation.Get(), session.classes)) {
    DebugLog("UIA: failed to cache class conditions");
    return false;
  }
  return true;
}

}  // namespace

UiaSession* GetUiaSession() {
  // UI Automation proxies can block while being released from Chrome's UI
  // thread during process teardown. Keep the apartment-bound session isolated
  // per thread, but intentionally give it process lifetime so no COM cleanup
  // runs from the injected DLL's TLS teardown path. Windows reclaims the
  // allocation and COM references when the process exits.
  thread_local UiaSession* const session = new UiaSession;
  if (!session->init_attempted) {
    session->init_attempted = true;
    session->init_succeeded = Initialize(*session);
  }
  return session->init_succeeded ? session : nullptr;
}

WindowUi& GetWindowUi(UiaSession& session, HWND hwnd) {
  std::list<WindowUi>& windows = session.windows;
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

UiaElement GetElementFromWindow(const UiaSession& session, HWND hwnd) {
  UiaElement element;
  if (!hwnd || FAILED(session.automation->ElementFromHandle(
                   hwnd, element.ReleaseAndGetAddressOf()))) {
    return nullptr;
  }
  return element;
}

UiaElement FindTopContainer(const UiaSession& session,
                            const UiaElement& window_element) {
  return FindShallowDescendant(session.control_view_walker.Get(),
                               window_element, {L"TopContainerView"},
                               /*max_visited=*/256);
}
