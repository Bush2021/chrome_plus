# MacType (#76)

https://github.com/Bush2021/chrome_plus/issues/76

- Program: MacType, loaded into Chrome in registry or service mode.
- Why manual: the crash needs MacType hooked into Chrome's sandboxed
  processes.
- Automated part: `PortableTest` in `tests/browser/portable_browsertest.cc`
  checks that Chrome's renderers don't load `version.dll`.

## Steps

1. Run MacType in registry or service mode.
2. Put the built `version.dll` beside `chrome.exe` of a test copy of
   Chrome and start it.
3. Open chrome://flags, the popup of an installed extension and a page that
   plays live video.

## Expected

No page shows "Aw, Snap!" with `STATUS_ACCESS_VIOLATION`.

## Last verified

By the reporter on alpha-8f3ac7f. One other user still saw the crash there
with the newest MacType of the time; excluding chrome.exe in MacType avoided
it.
