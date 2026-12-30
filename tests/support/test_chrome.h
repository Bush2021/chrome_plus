#ifndef CHROME_PLUS_TESTS_SUPPORT_TEST_CHROME_H_
#define CHROME_PLUS_TESTS_SUPPORT_TEST_CHROME_H_

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class Handle {
 public:
  Handle() = default;
  explicit Handle(HANDLE handle) : handle_(handle) {}
  Handle(Handle&& other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)) {}
  Handle& operator=(Handle&& other) noexcept {
    Reset(std::exchange(other.handle_, nullptr));
    return *this;
  }
  ~Handle() { Reset(); }

  HANDLE get() const { return handle_; }
  void Reset(HANDLE handle = nullptr);

 private:
  HANDLE handle_ = nullptr;
};

struct ChromeProcess {
  DWORD pid = 0;
  DWORD parent_pid = 0;
  std::wstring command_line;

  // The browser process: `--portable` and no `--type`.
  bool IsBrowser() const;
};

// How a test talks to the Chrome it starts.
enum class Client {
  kNone,
  // `--remote-debugging-pipe` on C runtime descriptors 3 and 4, as Puppeteer
  // and Playwright do.
  kCrtPipes,
  // `--remote-debugging-io-pipes` with handle values, as ChromeDriver does.
  kRawPipes,
  // Standard error, where `--remote-debugging-port` prints its address.
  kStderr,
};

// A chrome.exe a test started, and the test's ends of its pipes.
struct Launched {
  Handle process;
  DWORD pid = 0;
  Handle to_chrome;
  Handle from_chrome;
};

// A portable Chrome for one test: the Chrome in CHROME_PLUS_TEST_CHROME with
// the version.dll built beside the tests, in an App folder that the default
// data and cache folders go beside.
class TestChrome {
 public:
  // Why no test can start Chrome here, or nothing when they can.
  static std::optional<std::string> SkipReason();
  // Copies Chrome for the installations to link to. Returns what went wrong,
  // empty on success.
  static std::string MakeCopy();
  static void RemoveCopy();

  explicit TestChrome(std::wstring_view test_name);
  TestChrome(const TestChrome&) = delete;
  TestChrome& operator=(const TestChrome&) = delete;
  ~TestChrome();

  // Fills the App folder. Returns what went wrong, empty on success.
  std::string Install() const;

  const std::filesystem::path& dir() const { return dir_; }
  std::filesystem::path app() const { return dir_ / L"App"; }
  std::filesystem::path data() const { return dir_ / L"Data"; }
  std::filesystem::path cache() const { return dir_ / L"Cache"; }

  // Writes chrome++.ini with `lines` in its [general] section. They may open
  // other sections.
  void WriteIni(std::wstring_view lines = L"") const;
  // Uses the chrome++.ini a release ships.
  void UseShippedIni() const;
  // Starts chrome.exe as Explorer or a program would. `show` is what "Run" in a
  // shortcut's properties sets.
  Launched Launch(std::wstring_view args,
                  Client client = Client::kNone,
                  WORD show = SW_SHOWNORMAL) const;

  // This installation's Chrome processes.
  std::vector<ChromeProcess> Processes() const;
  std::vector<ChromeProcess> Browsers() const;
  // The visible top-level windows of `pid`.
  std::vector<HWND> Windows(DWORD pid) const;
  // Closes every window, as a person who leaves Chrome does. False when Chrome
  // still runs long after.
  bool Quit() const;
  std::vector<std::filesystem::path> CrashDumps() const;
  std::string DebugLog() const;

 private:
  std::filesystem::path dir_;
};

// The ID that decides which taskbar group `window` is in.
std::wstring AppUserModelId(HWND window);
// The files called `name` that `pid` has loaded.
std::vector<std::filesystem::path> LoadedModules(DWORD pid,
                                                 std::wstring_view name);
DWORD ExitCode(const Launched& launched);
int LineCount(const std::filesystem::path& file);
// The lines of `file` with trailing spaces removed.
std::vector<std::string> ReadLines(const std::filesystem::path& file);
// The folder in CHROME_PLUS_TEST_ARTIFACTS, which keeps what a failed test
// leaves behind, or nothing when it isn't set.
std::optional<std::filesystem::path> ArtifactsDir();
std::string ReadAll(const std::filesystem::path& file);
// Only a test that fails waits this long, so it leaves room for a slow
// computer: a CI runner once took 35 seconds to start Chrome and print a page.
inline constexpr std::chrono::milliseconds kTimeout = std::chrono::seconds(90);
bool WaitUntil(const std::function<bool()>& condition,
               std::chrono::milliseconds timeout = kTimeout);

#endif  // CHROME_PLUS_TESTS_SUPPORT_TEST_CHROME_H_
