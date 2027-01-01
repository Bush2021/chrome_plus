#ifndef CHROME_PLUS_SRC_SUPERDRAG_H_
#define CHROME_PLUS_SRC_SUPERDRAG_H_

// Super drag (超级拖拽) on left-button drags of links and selected text in web
// pages. Runs Chrome's own OLE DoDragDrop loop unmodified until drop on page
// content, so text selection, HTML5 dragstart and normal drops on toolbars,
// tabs or other applications are untouched. Only matching gesture bindings
// on page drops are replaced with opening a new window (link URL, or search
// with Chrome's default search engine).
//
// Call once on the browser process UI thread before ExeMain, after config load.

void SuperDrag();

// True while a tracked OLE drag is inside DoDragDrop (used so right-button
// gestures do not start inside a left-button drag's modal message loop).
bool IsSuperDragInProgress();

#endif  // CHROME_PLUS_SRC_SUPERDRAG_H_
