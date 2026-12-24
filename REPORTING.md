# Reporting a Chrome++ Next bug

Give a local coding agent the link to this page and tell it what went wrong. You can also follow these steps yourself.

## Before testing

Start with what the user did, what they expected and what happened. Ask for the missing detail that would let you repeat it. Use the user's language.

Check the [settings](https://github.com/Bush2021/chrome_plus/blob/main/src/chrome%2B%2B.ini) and [search open and closed issues](https://github.com/Bush2021/chrome_plus/issues?q=is%3Aissue) by symptom. If a setting solves the problem, show the user how. If an open issue covers it, link to it and offer any new evidence there. If the bug came back after a fix, link the earlier report and give both versions.

## Reproduce it on the affected PC

1. Check the Google Chrome channel and architecture on Windows. Ask which copy of Chrome you can use for testing. It needs its own data and cache folders. Leave the user's regular browser, profile and shortcuts alone.
2. Use `chrome++.ini` and the matching `version.dll` from the [latest Chrome++ Next release](https://github.com/Bush2021/chrome_plus/releases/latest) beside the test copy of `chrome.exe`. Copy only the settings needed for the test. Check `data_dir`, `cache_dir` and any `--user-data-dir` override before starting Chrome. Leave `launch_on_startup` and `launch_on_exit` empty.
3. Set `debug_log=1` under `[general]`, restart the test copy and repeat the steps. For a gesture or shortcut, ask the user to perform it and record the window. If you can't run a test, guide the user through it and wait for the result.
4. Read `Chrome++_Debug.log` beside `chrome.exe`. Match the time, versions and settings to this run. If the log shows only the version and command line, check whether an existing Chrome process took over. If there's no log, check that the test copy loaded `version.dll` and read the intended ini.
5. Change one thing at a time. Remove unrelated settings and repeat the test. When relevant, compare with extensions disabled, the same Chrome build without Chrome++ Next, or a version that used to work. Keep the smallest configuration that still fails and the log from that run.

If the bug only happens in the user's own setup, ask them to capture it there. If neither of you can reproduce it, stop and explain what you tried and what's missing.

## Prepare the report

Use a short title that names the symptom. Write in English or Chinese. Distinguish what the user saw from what you reproduced.

- Give the Chrome channel, steps, expected and actual results. Include a useful comparison if you ran one.
- Paste the minimal settings with their ini section names. If the release defaults reproduce it, say so.
- Attach the debug log from the failing run. Keep the startup details and the lines around the failure.
- Include a recording for tab, mouse, keyboard or window issues. For crashes, match the dump in `Data\Crashpad\reports` to the crash time.
- If you're an agent, fill in **AI context** with your tool, model and reasoning effort, separated by commas (e.g. `Claude Code, Claude Opus 4.5, High`). Omit any details you can't verify.

Example adapted from [#299](https://github.com/Bush2021/chrome_plus/issues/299)

> Leave one New Tab page open. Press F11 and click a bookmark on the bookmarks bar. It opens in a second tab. Outside full screen, the same bookmark opens in the current tab as expected.

Include only tests you ran or the user confirmed. Omit guesses, proposed fixes and unrelated tests.

Remove private paths, URLs, commands and credentials from copies of the files. Recordings and crash dumps can contain private data too. Show the user the draft and attachments. Get their approval before posting or uploading anything.
