#ifndef CHROME_PLUS_SRC_ABOUTPAGE_H_
#define CHROME_PLUS_SRC_ABOUTPAGE_H_

// Adds Chrome++ Next to chrome://settings/help and hides its update status:
// Google Update doesn't manage a portable Chrome, so the check always fails.
// Call it in the browser process before Chrome loads its locale pak.
void PatchAboutPage();

#endif  // CHROME_PLUS_SRC_ABOUTPAGE_H_
