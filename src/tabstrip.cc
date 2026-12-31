#include "tabstrip.h"

#include <windows.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::wstring_view kSpaces = L" \u00a0";
constexpr std::wstring_view kDashes = L"-\u2013\u2014";

// Chrome puts these around its texts in a language written from right to left
// (`base::i18n::AdjustStringForLocaleDirection` in base/i18n/rtl.cc).
std::wstring WithoutDirectionMarks(std::wstring_view text) {
  std::wstring result(text);
  std::erase_if(result, [](wchar_t c) {
    return c == L'\u200e' || c == L'\u200f' ||
           (c >= L'\u202a' && c <= L'\u202e');
  });
  return result;
}

// The title of the page in a window whose title ends with a dash and the name
// of the browser, as in every language (`IDS_BROWSER_WINDOW_TITLE_FORMAT`).
std::wstring_view PageTitle(std::wstring_view window_title) {
  const size_t dash = window_title.find_last_of(kDashes);
  if (dash == std::wstring_view::npos) {
    return {};
  }
  const std::wstring_view title = window_title.substr(0, dash);
  return title.substr(0, title.find_last_not_of(kSpaces) + 1);
}

// Whether `text` is `title`, or goes on with a dash after it.
bool IsTitleWithDetails(std::wstring_view text, std::wstring_view title) {
  if (!text.starts_with(title)) {
    return false;
  }
  text.remove_prefix(title.size());
  const size_t next = text.find_first_not_of(kSpaces);
  return next == std::wstring_view::npos || kDashes.contains(text[next]);
}

}  // namespace

void ClosingTabs::Add(const Tab& tab, ULONGLONG now) {
  if (!tab.id.empty()) {
    tabs_.push_back({tab, now});
  }
}

bool ClosingTabs::IsClosing(const TabId& tab) const {
  return std::ranges::contains(
      tabs_, tab, [](const ClosingTab& closing) { return closing.tab.id; });
}

void ClosingTabs::ForgetOld(ULONGLONG now) {
  // Far longer than a tab takes to close: a slow computer draws few frames.
  constexpr ULONGLONG kMaxClosingMs = 2000;
  std::erase_if(tabs_, [now](const ClosingTab& closing) {
    return now - closing.since > kMaxClosingMs;
  });
}

void ClosingTabs::NoteSelected(const TabStrip& strip, ULONGLONG now) {
  ForgetOld(now);
  for (ClosingTab& closing : tabs_) {
    const auto tab = std::ranges::find(strip.tabs, closing.tab.id, &Tab::id);
    if (tab != strip.tabs.end() && tab->selected) {
      closing.tab.selected = true;
    }
  }
}

bool ClosingTabs::AllSelected() const {
  return std::ranges::all_of(
      tabs_, [](const ClosingTab& closing) { return closing.tab.selected; });
}

std::vector<Tab> ClosingTabs::Open(const TabStrip& strip, ULONGLONG now) {
  ForgetOld(now);

  // One that Chrome has deselected stayed: it is pinned and got Ctrl+W once, or
  // its page asked the person to stay.
  std::erase_if(tabs_, [&strip](const ClosingTab& closing) {
    const auto tab = std::ranges::find(strip.tabs, closing.tab.id, &Tab::id);
    return closing.tab.selected && tab != strip.tabs.end() && !tab->selected;
  });

  // Chrome selects another tab once the selected one closes. While none is, the
  // tab noted last is open: Chrome hasn't got to it yet, its page asked the
  // person to stay, or it is pinned and Chrome wants Ctrl+W twice. The tabs
  // noted before it only look selected.
  if (std::ranges::none_of(strip.tabs, [this](const Tab& tab) {
        return tab.selected && !IsClosing(tab.id);
      })) {
    const auto last =
        std::ranges::find_last_if(tabs_, [&strip](const ClosingTab& closing) {
          const auto tab =
              std::ranges::find(strip.tabs, closing.tab.id, &Tab::id);
          return tab != strip.tabs.end() && tab->selected;
        });
    if (!last.empty()) {
      tabs_.erase(last.begin());
    }
  }

  std::vector<Tab> open = strip.tabs;
  std::erase_if(open, [this](const Tab& tab) { return IsClosing(tab.id); });
  return open;
}

// In the old strip a tab that is closing passes a click to close it on to the
// next open one, so that each of a few quick clicks closes a tab. In the new
// one it ignores clicks.
// (`TabContainer::GetModelIndexOfFirstNonClosingTab` in
// chrome/browser/ui/views/tabs/tab_container.cc,
// `TabCollectionAnimatingLayoutManager::AnimateAndDestroyChildView` in
// chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.cc)
//
// One of the old strip that slides out from under the cursor before the release
// gives the click to the tab that is there then, while a press on an open tab
// closes no other.
// (`Tab::OnMouseReleased` in chrome/browser/ui/views/tabs/tab.cc)
TabClose ClosingTabs::WhatCloses(const TabStrip& strip,
                                 const TabId& pressed,
                                 const TabId& released,
                                 ULONGLONG now) {
  TabClose close{.open_tabs = static_cast<int>(Open(strip, now).size())};
  if (pressed != released) {
    const auto tab = std::ranges::find(strip.tabs, pressed, &Tab::id);
    if (strip.unified || tab == strip.tabs.end() || !IsClosing(pressed)) {
      return close;
    }
  }
  const auto first = std::ranges::find(strip.tabs, released, &Tab::id);
  const auto next =
      std::find_if(first, strip.tabs.end(),
                   [this](const Tab& tab) { return !IsClosing(tab.id); });
  if (next != strip.tabs.end() && (next == first || !strip.unified)) {
    close.tab = *next;
  }
  return close;
}

// The old strip's button is named like the page, `IDS_ACCNAME_NEWTAB`. The new
// strip's has the text of a menu item without its `&`, `IDS_NEW_TAB`
// (chrome/browser/ui/browser_actions.cc). In the languages below that differs
// from the page's title, `IDS_NEW_TAB_TITLE`
// (chrome/app/resources/generated_resources_*.xtb,
// components/strings/components_strings_*.xtb).
//
// The name of a tab adds to the page's title whether it is pinned, how much
// memory it uses and more, in some languages before the title
// (`GetAccessibleTabLabel` in chrome/browser/ui/tabs/tab_accessibility.cc). The
// title of the window doesn't, but the person can give the window a name
// instead. Extensions put their own name before the title, and other pages the
// name of their site after it.
bool IsNewTabPage(std::wstring_view tab_name,
                  std::wstring_view window_title,
                  std::wstring_view button_name) {
  struct Names {
    std::wstring_view button;
    std::wstring_view page;
  };
  constexpr Names kDifferent[] = {
      // en
      {L"New tab", L"New Tab"},
      // az
      {L"Yeni panel", L"Yeni Panel"},
      // cy
      {L"Tab newydd", L"Tab Newydd"},
      // fa
      {L"\u0628\u0631\u06af\u0647 \u062c\u062f\u06cc\u062f",
       L"\u0632\u0628\u0627\u0646\u0647 \u062c\u062f\u06cc\u062f"},
      // fil
      {L"Bagong tab", L"Bagong Tab"},
      // id
      {L"Tab baru", L"Tab Baru"},
      // ms
      {L"Tab baharu", L"Tab Baharu"},
      // or
      {L"\u0b28\u0b42\u0b06\u0b01 \u0b1f\u0b3e\u0b2c",
       L"\u0b28\u0b42\u0b06 \u0b1f\u0b3e\u0b2c"},
      // sw
      {L"Kichupo kipya", L"Kichupo Kipya"},
      // ta
      {L"\u0baa\u0bc1\u0ba4\u0bbf\u0baf \u0baa\u0b95\u0bcd\u0b95\u0bae\u0bcd",
       L"\u0baa\u0bc1\u0ba4\u0bbf\u0baf \u0ba4\u0bbe\u0bb5\u0bb2\u0bcd"},
      // tr
      {L"Yeni sekme", L"Yeni Sekme"},
      // zh-CN
      {L"\u6253\u5f00\u65b0\u7684\u6807\u7b7e\u9875",
       L"\u65b0\u6807\u7b7e\u9875"},
      // zh-TW
      {L"\u65b0\u589e\u5206\u9801", L"\u65b0\u5206\u9801"},
  };
  const std::wstring button = WithoutDirectionMarks(button_name);
  if (button.empty()) {
    return false;
  }
  const std::wstring tab = WithoutDirectionMarks(tab_name);
  const std::wstring window = WithoutDirectionMarks(window_title);
  const std::wstring_view title = PageTitle(window);
  const bool has_title = !title.empty() && tab.contains(title);
  const auto is_shown = [&](std::wstring_view page) {
    return has_title ? title.ends_with(page) || IsTitleWithDetails(title, page)
                     : tab.contains(page);
  };
  const auto names = std::ranges::find(kDifferent, button, &Names::button);
  // In British English both are "New tab".
  return is_shown(button) ||
         (names != std::end(kDifferent) && is_shown(names->page));
}
