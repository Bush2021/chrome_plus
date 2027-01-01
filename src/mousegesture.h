#ifndef CHROME_PLUS_SRC_MOUSEGESTURE_H_
#define CHROME_PLUS_SRC_MOUSEGESTURE_H_

// Registers the right-button mouse gesture handlers. Call before
// InstallInputHooks() so they see input before Chrome does. Only right-button
// drags trigger gestures; there are no wheel or chord gestures.
void MouseGesture();

#endif  // CHROME_PLUS_SRC_MOUSEGESTURE_H_
