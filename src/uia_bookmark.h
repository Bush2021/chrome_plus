#ifndef CHROME_PLUS_SRC_UIA_BOOKMARK_H_
#define CHROME_PLUS_SRC_UIA_BOOKMARK_H_

#include <windows.h>

// Whether `pt` is on a bookmark, in the bookmark bar or the menu of a folder.
[[nodiscard]] bool IsOnBookmark(POINT pt);

#endif  // CHROME_PLUS_SRC_UIA_BOOKMARK_H_
