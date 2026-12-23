#ifndef CHROME_PLUS_SRC_HOVERTAB_H_
#define CHROME_PLUS_SRC_HOVERTAB_H_

#include <windows.h>

// Selects the tab that the cursor rests on, for `hover_tab`.
void OnHoverMove(const MOUSEHOOKSTRUCT& mouse);
// Any other input shows that the person wants something else.
void CancelHover();
// Call it when the wheel has switched tabs with the cursor at `pt`. Turning it
// nudges the cursor a pixel or two, which would otherwise select the tab still
// under it and so undo the switch. Hovering counts again once the cursor has
// moved further.
void SuspendHover(POINT pt);

#endif  // CHROME_PLUS_SRC_HOVERTAB_H_
