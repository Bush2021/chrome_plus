#ifndef CHROME_PLUS_SRC_GESTUREVISUAL_H_
#define CHROME_PLUS_SRC_GESTUREVISUAL_H_

#include <windows.h>

// Draws the pointer trail of the right-button gesture over the web content
// area, like FlowMouse's blue trail. All functions run on the UI thread.
//
// StartGestureTrail() only records the press point. The overlay stays hidden
// until ShowGestureTrail() is called when the recognizer activates, so a plain
// right click never creates a window or allocates a bitmap. EndGestureTrail()
// hides and destroys everything and can be called at any time.

void StartGestureTrail(HWND root, HWND content, int dpi, POINT start);
void AddGestureTrailPoint(POINT pt);
void ShowGestureTrail();
void EndGestureTrail();

#endif  // CHROME_PLUS_SRC_GESTUREVISUAL_H_
