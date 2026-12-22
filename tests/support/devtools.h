#ifndef CHROME_PLUS_TESTS_BROWSER_DEVTOOLS_H_
#define CHROME_PLUS_TESTS_BROWSER_DEVTOOLS_H_

#include <windows.h>

#include <winhttp.h>

#include <chrono>
#include <string>
#include <string_view>

// A DevTools client on the pipes of `--remote-debugging-pipe`.
class DevToolsPipe {
 public:
  DevToolsPipe(HANDLE to_chrome, HANDLE from_chrome)
      : to_chrome_(to_chrome), from_chrome_(from_chrome) {}

  // Returns the response to `method`, empty when none came. `session` sends
  // it to a target attached with `Target.attachToTarget`.
  std::string Call(std::string_view method,
                   std::string_view params = "{}",
                   std::string_view session = "");

  // Opens a tab and returns the session of its page, empty when that failed.
  std::string OpenTab(std::string_view url);
  // Returns the string that `expression` or its promise evaluates to in the
  // page.
  std::string Evaluate(std::string_view session, std::string_view expression);

 private:
  HANDLE to_chrome_;
  HANDLE from_chrome_;
  std::string received_;
  int next_id_ = 0;
};

// The string value of the first `key` in `json` with its escapes left as they
// are, empty when there is none.
std::string JsonString(std::string_view json, std::string_view key);

// Reads Chrome's standard error for the address `--remote-debugging-port`
// prints, empty when none came.
std::wstring ReadDevToolsUrl(HANDLE stderr_pipe,
                             std::chrono::milliseconds timeout);

// A DevTools client on that address.
class DevToolsSocket {
 public:
  DevToolsSocket() = default;
  DevToolsSocket(const DevToolsSocket&) = delete;
  DevToolsSocket& operator=(const DevToolsSocket&) = delete;
  ~DevToolsSocket();

  bool Connect(std::wstring_view url);
  // Returns the response to `method`, empty when none came. `session` sends
  // it to a target attached with `Target.attachToTarget`.
  std::string Call(std::string_view method,
                   std::string_view params = "{}",
                   std::string_view session = "");

 private:
  HINTERNET session_ = nullptr;
  HINTERNET connection_ = nullptr;
  HINTERNET socket_ = nullptr;
  int next_id_ = 0;
};

#endif  // CHROME_PLUS_TESTS_BROWSER_DEVTOOLS_H_
