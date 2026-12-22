# IDM download panel (#130)

https://github.com/Bush2021/chrome_plus/issues/130

- Program: Internet Download Manager with its IDM Integration Module extension.
- Why manual: IDM is a paid program, and its panel depends on focus and the
  pointer. Automated loads showed it on 2 of 7 even before the regression.
- Automated part: `LauncherWaitsForBrowserTest` in `tests/command_line_test.cc`.

## Steps

1. Start IDM. Put the built `version.dll` beside `chrome.exe` of a test
   copy of Chrome, start it and turn on IDM Integration Module in
   chrome://extensions.
2. In a folder with an MP4 file named `video.mp4`, save this as
   `index.html` and serve the folder, for example with
   `python -m http.server 8765`:

   ```html
   <video src="video.mp4" autoplay muted loop controls width="960"></video>
   ```

3. Close Chrome, start it again from its shortcut and open
   http://127.0.0.1:8765/. Move the pointer over the video.
4. In PowerShell, list the chrome.exe processes that aren't Chrome's
   children:

   ```powershell
   Get-CimInstance Win32_Process -Filter "Name='chrome.exe'" |
     Where-Object CommandLine -NotMatch '--type=' |
     Select-Object ProcessId, ParentProcessId, CommandLine
   ```

## Expected

- IDM's "Download this video" panel appears at the top right of the video.
- Step 4 lists one process, and its command line has `--portable`: the
  chrome.exe that started it has exited.

## Last verified

Chrome++ Next 5d6d071, Chrome 162.0.8227.0, IDM 6.43 Build 20, 2026-12-21.
