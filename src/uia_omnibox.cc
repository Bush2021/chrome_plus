#include "uia_omnibox.h"

#include <uiautomation.h>
#include <windows.h>

#include "uia_session.h"
#include "uia_tree.h"

namespace {

void FindAddressBar(const UiaSession& session, WindowUi& ui) {
  IUIAutomationTreeWalker* walker = session.control_view_walker.Get();
  const auto top_container =
      FindTopContainer(session, GetElementFromWindow(session, ui.window));
  ui.address_bar = FindShallowDescendant(
      walker, top_container, {L"OmniboxViewViews"}, /*max_visited=*/256);
  // The web view can also be there for the buttons alone, so it comes second.
  ui.is_address_bar_web = !ui.address_bar;
  if (ui.is_address_bar_web) {
    ui.address_bar = FindShallowDescendant(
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
bool IsWebOmniboxFocused(const UiaSession& session, const UiaElement& toolbar) {
  ScopedVariant yes;
  yes.Ref().vt = VT_BOOL;
  yes.Ref().boolVal = VARIANT_TRUE;
  ElementCondition has_focus;
  UiaElement in_toolbar;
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
  UiaElement focused;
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
  WindowUi& ui = GetWindowUi(*session, GetAncestor(focus, GA_ROOT));
  if (!HasArea(ui.address_bar)) {
    FindAddressBar(*session, ui);
  }
  if (ui.is_address_bar_web) {
    return IsWebOmniboxFocused(*session, ui.address_bar);
  }
  BOOL focused = FALSE;
  return ui.address_bar &&
         SUCCEEDED(ui.address_bar->get_CurrentHasKeyboardFocus(&focused)) &&
         focused;
}
