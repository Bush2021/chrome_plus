#ifndef CHROME_PLUS_SRC_UIA_LOG_H_
#define CHROME_PLUS_SRC_UIA_LOG_H_

#include <uiautomation.h>
#include <windows.h>

#include <string>

#include "uia_tree.h"

// What the debug log says about Chrome's UI. It names elements by class and
// rectangle only: the names of tabs and bookmarks are page titles and URLs, and
// reporters post the log publicly.

// The class of `element`, or "?".
[[nodiscard]] std::wstring GetClassText(const UiaElement& element);
[[nodiscard]] std::wstring DescribeElement(const UiaElement& element);

// Logs `element` and its subtree down to `max_depth`, indented from `depth` on.
// This is what a report needs when a Chrome update moves or renames the tab
// strip.
void LogSubtree(IUIAutomationTreeWalker* walker,
                const UiaElement& element,
                int depth,
                int max_depth);

// The element at `pt` and its ancestors, by class, or the window there when it
// isn't Chrome's UI. Empty over web content, which the log leaves out. Call it
// only when the log is on: it walks the UIA tree.
[[nodiscard]] std::wstring DescribeElementAt(POINT pt);

#endif  // CHROME_PLUS_SRC_UIA_LOG_H_
