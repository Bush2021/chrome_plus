# Contributing to Chrome++ Next

## Reporting a bug

Use the bug report form, in English or Chinese. It asks for a debug log: set `debug_log=1` in `chrome++.ini`, restart Chrome, reproduce the problem and attach `Chrome++_Debug.log` from the folder of `chrome.exe`.

Only Google Chrome is supported: Stable, and problems that appear in Beta, Dev or Canary first. Reports about other Chromium-based browsers, questions and support requests are closed.

A report needs something you saw on your own machine. Problems found only by reading the code belong in a pull request with the fix.

## Using AI

AI is welcome for reports and code, and you answer for what it sends.

- In a report, the versions, steps, logs and recordings come from your machine. Remove guesses and filler before you submit.
- In a pull request, fill in the AI disclosure. A human must have read every line and be able to explain it.

Reports and pull requests that are mostly unchecked AI output are closed without discussion.

## Pull requests

- Build with `.\build` after `git submodule update --init`. It needs Visual Studio with the C++ workload and LLVM (clang-cl, lld). Add `x86`, `x64` or `arm64` and `debug` or `release`; `.\build vs` builds with MSVC.
- Follow the Google C++ Style Guide and `.clang-format`. Use the C++23 standard library where the data is already in a standard type and it costs no size or speed. Raw Win32 buffers use `memcpy` and other C calls directly.
- Keep `version.dll` small. A new dependency or a heavy library feature needs a reason.
- Comments explain why. For Chromium or Windows behavior that isn't obvious, cite the Chromium source file or the Microsoft Learn page.
- Every fixed bug is a test case. A fix comes with a test that fails without it, marked `// Regression: #<issue>`. A `fix:` commit that leaves `tests/` alone says why in a `Test:` trailer, such as `Test: needs IDM`; CI checks this. Put a test in the first of these that can hold it:
  - `tests/*_test.cc`: logic that decides from its inputs alone, such as command-line handling, in a function the test can call.
  - `tests/browser/`: what Chrome does without a mouse or keyboard, seen through its processes, files, windows and DevTools.
  - `tests/interactive/`: clicks, scrolling and typing, and anything else that would disturb a person at the computer, such as Chrome policies.
  - `tests/manual/`: steps for a person, for bugs that need another program.
- `.\build test` builds the tests and runs them. The browser and interactive tests start Chrome with the built `version.dll` and need `CHROME_PLUS_TEST_CHROME` set to the folder of a `chrome.exe` of the same architecture. Each test installs its own linked copy in a `chrome_plus_tests` folder beside that folder. The interactive tests also need `CHROME_PLUS_INTERACTIVE=1` and a desktop nobody is using. `tests/sandbox.ps1` runs both in Windows Sandbox after `.\build test`. CI runs everything on x86, x64 and arm64.
- For what the tests don't cover, put the built `version.dll` next to `chrome.exe` of a test copy of Chrome and try the change. `debug_log=1` and `DebugLog` calls at decision points show what the code decided.
- Commit subjects follow Conventional Commits (`fix:`, `feat:`, `perf:`, `refactor:`, `docs:`, `build:`, `ci:`): imperative, no trailing period. Release notes are grouped by these prefixes.
- One change per pull request. Don't change the version.
