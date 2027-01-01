# Chrome++ Next
[![LICENSE](https://img.shields.io/badge/License-GPL--3.0--only-blue.svg?style=for-the-badge&logo=github "LICENSE")](https://github.com/Bush2021/chrome_plus/blob/main/LICENSE) [![LAST COMMIT](https://img.shields.io/github/last-commit/Bush2021/chrome_plus?color=blue&logo=github&style=for-the-badge "LAST COMMIT")](https://github.com/Bush2021/chrome_plus/commits/main) [![STARS](https://img.shields.io/github/stars/Bush2021/chrome_plus?color=brightgreen&logo=github&style=for-the-badge "STARS")](https://github.com/Bush2021/chrome_plus/stargazers) ![SIZES](https://img.shields.io/github/languages/code-size/Bush2021/chrome_plus?color=brightgreen&logo=github&style=for-the-badge "SIZES")

English | [简体中文](README.zh-CN.md)

Chrome++ Next is a `version.dll` injection project for Google Chrome. It is loaded alongside `chrome.exe` and augments browser behavior at startup with tab, hotkey, portable, command-line, and policy-related features.

## Overview
- Targets Google Chrome on Windows.
- Works by placing `version.dll` next to `chrome.exe`.
- Focuses on practical browser behavior changes instead of UI wrappers or extensions.
- Prioritizes capabilities that browser extensions cannot implement well, or that external tools do not solve cleanly.

## Support Policy
- Stable Google Chrome is the primary support target. Reports of regressions in Beta, Dev, and Canary are also welcome.
- Other Chromium-based browsers may work, but they are not supported targets.
- How to report a bug or send a pull request: [CONTRIBUTING.md](CONTRIBUTING.md).

## Download
- [Latest releases](https://github.com/Bush2021/chrome_plus/releases)

## Installation

Use [Pitstop](https://github.com/Bush2021/pitstop) to set up Chrome and Chrome++ Next and manage settings and updates through a graphical interface. With automatic updates enabled, Chrome updates can also be applied through Chrome's native "Relaunch to update".

<details>
<summary>Manual installation</summary>

- Put `version.dll` in the same directory as `chrome.exe`.
- For Chrome program files, use the [Chrome offline installer package](https://github.com/Bush2021/chrome_installer), extract it twice, and use the unpacked Chrome program files directly.
- The project is intended for portable Chrome deployments. If you keep updater components or other Chrome remnants on the system, you are responsible for the resulting environment-specific behavior.
- If `version.dll` is not loaded correctly, you can try [setdll](https://github.com/Bush2021/setdll/).

</details>

## Capability Overview
### Tab and bookmark behavior
- Double-click to close tabs.
- Right-click to close tabs, with `Shift` preserving the original menu.
- Keep the last tab from closing the browser window.
- Switch tabs with the mouse wheel over the tab strip.
- Activate a tab by resting the cursor on it.
- Open omnibox input or bookmarks in a new tab.
- Control new-tab detection through `new_tab_disable` and `new_tab_disable_name`.

### Hotkeys and input remapping
- Configure a boss key to hide and restore Chrome windows, and mute or restore audio along with those actions.
- Configure a translate hotkey.
- Remap hotkeys to other key combinations or Chrome command IDs through `keymapping`.

### Mouse gestures
- Hold the right mouse button over a web page and draw a direction sequence; only right-button drag gestures are supported (there are no wheel or chord gestures). The 16 built-in gestures and their default actions follow the table below.
- A plain right click still opens Chrome's usual context menu. Moving past the threshold turns the press into a gesture and suppresses the menu for that press; `Esc` cancels it. An active gesture draws a blue trail over the page, clipped to the page area like FlowMouse's. The trail is smoothed with a 1-euro filter, catch-up on pause, bounded point decimation, and C1-continuous midpoint curves with a soft halo and blue gradient.
- **Super drag (`super_drag`, on by default):** while dragging a link or selected text with the left button over a web page, FlowMouse's `→` default super drag applies — release over page content to open the link in a **new window**, or to search the selected text with Chrome's **default search engine** in a **new window**. Pressing `Esc` cancels the native drag, holding `Ctrl` keeps native drop, and drops on the tab strip, bookmark bar, toolbar, or outside the page keep native behavior. Set `super_drag=0` to turn it off, and use the `[superdrag]` section (`link_R`, `text_R`, etc. with `open` / `openLink` / `openInNewWindow`, `search`, or `none`) to customize bindings. Only `http`/`https` links are opened in a new window.
- Remap, add, or disable gestures in the `[mousegesture]` section of `chrome++.ini` using `L`/`R`/`U`/`D` (or `←`/`→`/`↑`/`↓`) patterns with action names, `command:ID`, or `none`.
- Tune the activation distance with `gesture_distance` (logical pixels, default 20) and disable the feature with `mouse_gesture=0`.

| Gesture | Action | Gesture | Action |
|:---:|:---|:---:|:---|
| `↑` | Scroll up | `↑↓` | Scroll to bottom of page |
| `↓` | Scroll down | `↓↑` | Scroll to top of page |
| `←` | Back | `→↑` | Open new tab |
| `→` | Forward | `→↓` | Refresh (reload) |
| `↑←` | Switch to the left or above tab | `←↑` | Close all tabs |
| `↑→` | Switch to the right or below tab | `←↓` | Stop loading |
| `↓←` | Reopen the recently closed tab | | |
| `↓→` | Close current tab | | |
| `→←` | Reopen the recently closed tab | | |
| `←→` | Close current tab | | |

### Portable deployment and startup behavior
- Override `data_dir` and `cache_dir` for portable use.
- Append Chromium switches through `command_line`.
- Run commands or programs with `launch_on_startup` and `launch_on_exit`.

### Browser environment controls
- Ignore enterprise policies with `ignore_policies`.
- Enable the `win32k` fallback only when Chrome++ itself causes startup crashes.
- Suppress Chrome's false "out of date" upgrade notification on portable installs with `suppress_false_upgrade_notification`.

## Configuration Reference
- See [`src/chrome++.ini`](src/chrome++.ini) for the full public configuration surface.

## License
[GPL-3.0-only](LICENSE). For third-party code, see [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

## Thanks
- All [contributors](https://github.com/Bush2021/chrome_plus/graphs/contributors)
- Original author [Shuax](https://github.com/shuax/)
- Revision code [provider](https://forum.ru-board.com/topic.cgi?forum=5&topic=51073&start=620&limit=1&m=1#1) for version 1.5.5
- [面向大海](https://github.com/mxdh/)
- [Ho Cheung](https://github.com/gz83/)
