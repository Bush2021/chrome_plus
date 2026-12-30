# Contributing to Chrome++ Next

## Reporting a bug

We support Google Chrome on Windows, including regressions in Beta, Dev and Canary. Try the [latest Chrome++ Next release](https://github.com/Bush2021/chrome_plus/releases/latest) and [search existing issues](https://github.com/Bush2021/chrome_plus/issues?q=is%3Aissue) first.

We strongly recommend giving [the reporting guide](REPORTING.md) to a coding agent that can run Chrome on your PC. You can also follow it yourself. Use the [English](https://github.com/Bush2021/chrome_plus/issues/new?template=bug_report.yml) or [Chinese](https://github.com/Bush2021/chrome_plus/issues/new?template=bug_report.zh-CN.yml) form.

Include the steps, the smallest configuration that reproduces the problem and the debug log from that run. Record tab, mouse, keyboard and window problems. For a crash, include the matching dump.

We close incomplete reports, support requests and reports based solely on unverified analysis. If you found a problem by reading the code but can't reproduce it, you can submit a fix in a pull request.

## Feature requests

Check [chrome++.ini](src/chrome++.ini) and [existing issues](https://github.com/Bush2021/chrome_plus/issues?q=is%3Aissue) first. In English, describe what you want to do and where Chrome or an extension falls short.

## Using AI

Check the report against what happened on your PC. Include an explanation only if you can show how you verified it.

For pull requests, fill in the AI disclosure. A human must have read every line and be able to explain it. We close unchecked AI submissions without discussion.

## Pull requests

- Build with `.\build` after `git submodule update --init`. It needs Visual Studio with the C++ workload and LLVM (clang-cl, lld). Add `x86`, `x64` or `arm64` and `debug` or `release`; `.\build vs` builds with MSVC.
- Follow the Google C++ Style Guide and `.clang-format`. Use the C++23 standard library where the data is already in a standard type and it costs no size or speed. Raw Win32 buffers use `memcpy` and other C calls directly.
- Keep `version.dll` small. A new dependency or a heavy library feature needs a reason.
- Comments explain why. For Chromium or Windows behavior that isn't obvious, cite the Chromium source file or the Microsoft Learn page.
- Every fixed bug is a test case. A fix comes with a test that fails without it, marked `// Regression: #<issue>`. A `fix:` commit that leaves `tests/` alone says why in a `Test:` trailer, such as `Test: needs Windows 10`; CI checks this. Put a test in the first of these that can hold it:
  - `tests/*_test.cc`: logic that decides from its inputs alone, such as command-line handling, in a function the test can call.
  - `tests/browser/`: what Chrome does without a mouse or keyboard, seen through its processes, files, windows and DevTools.
  - `tests/interactive/`: clicks, scrolling and typing, and anything else that would disturb a person at the computer, such as Chrome policies. A test that needs another program goes in `programs_interactivetest.cc`, and `.github/workflows/build.yml` installs the program.
- `.\build test` builds the tests and runs them. The browser and interactive tests start Chrome with the built `version.dll` and need `CHROME_PLUS_TEST_CHROME` set to the folder of a `chrome.exe` of the same architecture. Each test installs its own linked copy in a `chrome_plus_tests` folder beside that folder. The interactive tests also need `CHROME_PLUS_INTERACTIVE=1` and a desktop nobody is using. `tests/sandbox.ps1` runs both in Windows Sandbox after `.\build test`. CI runs everything on x86, x64 and arm64. The tests with other programs run on x64: Internet Download Manager in `.github/workflows/idm.yml`, the rest in the `test_programs` job.
- For what the tests don't cover, put the built `version.dll` next to `chrome.exe` of a test copy of Chrome and try the change. `debug_log=1` and `DebugLog` calls at decision points show what the code decided.
- Commit subjects follow Conventional Commits (`fix:`, `feat:`, `perf:`, `refactor:`, `docs:`, `build:`, `ci:`): imperative, no trailing period. Release notes are grouped by these prefixes.
- One change per pull request. Don't change the version.
