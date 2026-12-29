#include "tabstrip.h"

#include <windows.h>

#include <algorithm>
#include <vector>

void ClosingTabs::Add(const TabId& tab, ULONGLONG now) {
  if (!tab.empty()) {
    tabs_.push_back({tab, now});
  }
}

bool ClosingTabs::IsClosing(const TabId& tab) const {
  return std::ranges::contains(tabs_, tab, &ClosingTab::id);
}

std::vector<Tab> ClosingTabs::Open(const TabStrip& strip, ULONGLONG now) {
  // Far longer than a tab takes to close: a slow computer draws few frames.
  constexpr ULONGLONG kMaxClosingMs = 2000;
  std::erase_if(tabs_, [now](const ClosingTab& closing) {
    return now - closing.since > kMaxClosingMs;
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
          const auto tab = std::ranges::find(strip.tabs, closing.id, &Tab::id);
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
    close.tab = next->id;
  }
  return close;
}
