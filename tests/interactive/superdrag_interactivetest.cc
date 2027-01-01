#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "chrome_ui.h"
#include "gtest/gtest.h"
#include "interactive_test.h"
#include "test_chrome.h"

using namespace std::chrono_literals;

namespace {

// Tiny loopback HTTP server so link super drag tests never depend on internet
// access. Each accepted socket is served on its own short-lived thread with
// Connection: close and owned data only, so shutdown is clean.
class LoopbackServer {
 public:
  bool Start() {
    WSADATA data{};
    if (::WSAStartup(MAKEWORD(2, 2), &data) != 0) {
      return false;
    }
    listen_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listen_ == INVALID_SOCKET) {
      ::WSACleanup();
      return false;
    }
    wsa_started_ = true;
    BOOL yes = TRUE;
    ::setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR,
                 reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (::bind(listen_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) !=
        0) {
      ::closesocket(listen_);
      listen_ = INVALID_SOCKET;
      return false;
    }
    int len = sizeof(addr);
    if (::getsockname(listen_, reinterpret_cast<sockaddr*>(&addr), &len) !=
        0) {
      ::closesocket(listen_);
      listen_ = INVALID_SOCKET;
      return false;
    }
    port_ = ::ntohs(addr.sin_port);
    if (port_ == 0 || ::listen(listen_, 32) != 0) {
      ::closesocket(listen_);
      listen_ = INVALID_SOCKET;
      return false;
    }
    running_.store(true);
    accept_thread_ = std::thread([this] { AcceptLoop(); });
    return true;
  }

  void Stop() {
    running_.store(false);
    if (listen_ != INVALID_SOCKET) {
      ::closesocket(listen_);
      listen_ = INVALID_SOCKET;
    }
    if (accept_thread_.joinable()) {
      accept_thread_.join();
    }
    if (wsa_started_) {
      wsa_started_ = false;
      ::WSACleanup();
    }
  }

  ~LoopbackServer() { Stop(); }

  std::wstring SourceUrl() const {
    return std::format(L"http://127.0.0.1:{}/source", port_);
  }

  std::wstring TargetUrl() const {
    return std::format(L"http://127.0.0.1:{}/target", port_);
  }

 private:
  bool wsa_started_ = false;

  void AcceptLoop() {
    while (running_.load()) {
      fd_set read_set;
      FD_ZERO(&read_set);
      FD_SET(listen_, &read_set);
      timeval timeout{0, 100000};  // 100 ms
      const int ready = ::select(0, &read_set, nullptr, nullptr, &timeout);
      if (ready <= 0 || !running_.load()) {
        continue;
      }
      SOCKET client = ::accept(listen_, nullptr, nullptr);
      if (client != INVALID_SOCKET) {
        ServeConnection(client, port_);
      }
    }
  }

  static void ServeConnection(SOCKET client, unsigned short port) {
    const DWORD timeout_ms = 3000;
    ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                 reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
    ::setsockopt(client, SOL_SOCKET, SO_SNDTIMEO,
                 reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));

    std::string request;
    char buf[1024];
    while (request.find("\r\n\r\n") == std::string::npos) {
      const int n = ::recv(client, buf, sizeof(buf), 0);
      if (n <= 0) {
        ::closesocket(client);
        return;
      }
      request.append(buf, static_cast<size_t>(n));
    }

    std::string path = "/";
    if (request.starts_with("GET ")) {
      const size_t end = request.find(' ', 4);
      path = request.substr(4, end - 4);
    }

    std::string body;
    unsigned int status = 200;
    std::string content_type = "text/html; charset=utf-8";
    if (path == "/source") {
      const std::string port_text = std::to_string(port);
      body =
          std::string("<!doctype html><html><head><title>SourcePage</title></head>") +
          "<body style='margin:0;background:#ffffff'>"
          "<a id='lk' href='http://127.0.0.1:" + port_text +
          "/target' style='position:absolute;left:80px;top:110px;"
          "font-size:26px;padding:16px;background:#ffee88;display:inline-block;"
          "text-decoration:none'>SuperLinkTarget</a>"
          "<div id='wrap' style='position:absolute;left:80px;top:300px;"
          "font-size:26px;padding:4px'>"
          "<span id='sel'>superdragtoken48271</span></div></body></html>";
    } else if (path == "/target") {
      body =
          "<!doctype html><html><head><title>TargetPage</title></head>"
          "<body style='margin:0'>TargetPageLoaded</body></html>";
    } else {
      status = 204;
      content_type = "text/plain";
    }

    const std::string header =
        std::format("HTTP/1.1 {} OK\r\nContent-Type: {}\r\nContent-Length: {}\r\n"
                    "Connection: close\r\nCache-Control: no-store\r\n\r\n",
                    status, content_type, body.size());
    const std::string response = header + body;
    size_t sent = 0;
    while (sent < response.size()) {
      const int n = ::send(client, response.data() + sent,
                           static_cast<int>(response.size() - sent), 0);
      if (n <= 0) {
        break;
      }
      sent += static_cast<size_t>(n);
    }
    ::shutdown(client, SD_SEND);
    ::closesocket(client);
  }

  SOCKET listen_ = INVALID_SOCKET;
  unsigned short port_ = 0;
  std::atomic<bool> running_{false};
  std::thread accept_thread_;
};

struct WindowCountContext {
  DWORD pid;
  std::vector<HWND> windows;
};

BOOL CALLBACK CountChromeWindowsProc(HWND hwnd, LPARAM lParam) {
  auto* ctx = reinterpret_cast<WindowCountContext*>(lParam);
  DWORD pid = 0;
  ::GetWindowThreadProcessId(hwnd, &pid);
  if (pid != ctx->pid || !::IsWindowVisible(hwnd) ||
      ::GetWindow(hwnd, GW_OWNER) != nullptr) {
    return TRUE;
  }
  wchar_t cls[64] = {};
  ::GetClassNameW(hwnd, cls, 64);
  if (std::wstring_view(cls).starts_with(L"Chrome_WidgetWin_")) {
    ctx->windows.push_back(hwnd);
  }
  return TRUE;
}

// Real left-button drag: intermediate steps with short sleeps so Blink's
// DragController starts a native HTML5 drag and OLE DoDragDrop runs on Chrome's
// browser UI thread.
void DragLeftButton(POINT start, std::initializer_list<POINT> waypoints,
                    bool release = true, DWORD step_sleep_ms = 28) {
  MoveTo(start);
  ::Sleep(60);
  ButtonDown(start, Button::kLeft);
  ::Sleep(80);
  POINT at = start;
  for (const POINT target : waypoints) {
    // Subdivide each leg into ~16 px moves.
    const int dx = target.x - at.x;
    const int dy = target.y - at.y;
    const int steps =
        (std::max)(1, (std::max)(std::abs(dx), std::abs(dy)) / 16);
    for (int i = 1; i <= steps; ++i) {
      POINT next{at.x + dx * i / steps, at.y + dy * i / steps};
      MoveTo(next);
      ::Sleep(step_sleep_ms);
    }
    at = target;
  }
  ::Sleep(60);
  if (release) {
    ButtonUp(at, Button::kLeft);
  }
}

class SuperDragTest : public InteractiveTest {
 protected:
  void SetUp() override {
    InteractiveTest::SetUp();
    if (IsSkipped()) {
      return;
    }
    ASSERT_TRUE(server_.Start());
  }

  void TearDown() override {
    server_.Stop();
    InteractiveTest::TearDown();
  }

  void StartSource(std::wstring_view ini) {
    StartWithUrls(ini, {server_.SourceUrl()});
    ASSERT_TRUE(WaitUntil([&] { return PagesBecome({"SourcePage"}); }));
  }

  // DevTools session of the source page for evaluating DOM queries. Resolved
  // fresh on each call because page navigation replaces its target.
  std::string SourceSession() {
    const std::string targets = devtools_->Call("Target.getTargets");
    for (size_t at = targets.find(R"("targetId")"); at != std::string::npos;
         at = targets.find(R"("targetId")", at + 1)) {
      const size_t end = targets.find('}', at);
      const std::string_view t(targets.data() + at, end - at);
      if (t.contains(R"("type":"page")") &&
          t.contains(Narrow(server_.SourceUrl()))) {
        const std::string target_id = JsonString(std::string(t), "targetId");
        std::string session = JsonString(
            devtools_->Call("Target.attachToTarget",
                            std::format(R"({{"targetId":"{}","flatten":true}})",
                                        target_id)),
            "sessionId");
        if (!session.empty()) {
          return session;
        }
      }
    }
    ADD_FAILURE() << "Source page target not found";
    return "";
  }

  std::string EvalSource(const std::string& expr) {
    return devtools_->Evaluate(SourceSession(), expr);
  }

  // Screen point (physical pixels) of an element's bounding-box center.
  POINT ElementCenterScreen(const char* id) {
    const std::string expr = std::format(
        "(function(){{var r=document.getElementById('{}').getBoundingClientRect();"
        "return (r.left+r.width/2)+','+(r.top+r.height/2)+','+window.devicePixelRatio;}})()",
        id);
    const std::string csv = EvalSource(expr);
    EXPECT_FALSE(csv.empty());
    std::vector<double> parts;
    size_t start = 0;
    while (start < csv.size()) {
      size_t comma = csv.find(',', start);
      parts.push_back(std::stod(csv.substr(start, comma - start)));
      if (comma == std::string::npos) break;
      start = comma + 1;
    }
    EXPECT_EQ(parts.size(), 3u);

    HWND content = ::FindWindowExW(window_, nullptr,
                                   L"Chrome_RenderWidgetHostHWND", nullptr);
    EXPECT_NE(content, nullptr);
    POINT origin{0, 0};
    ::ClientToScreen(content, &origin);
    POINT pt{origin.x + static_cast<LONG>(parts[0] * parts[2]),
             origin.y + static_cast<LONG>(parts[1] * parts[2])};
    return pt;
  }

  std::vector<std::string> TargetUrls() {
    const std::string targets = devtools_->Call("Target.getTargets");
    std::vector<std::string> urls;
    for (size_t at = targets.find(R"("targetId")"); at != std::string::npos;
         at = targets.find(R"("targetId")", at + 1)) {
      const size_t end = targets.find('}', at);
      const std::string_view t(targets.data() + at, end - at);
      if (t.contains(R"("type":"page")") &&
          !t.contains(".top-chrome/") && !t.contains("devtools://")) {
        urls.push_back(JsonString(std::string(t), "url"));
      }
    }
    return urls;
  }

  std::vector<HWND> BrowserWindows() {
    WindowCountContext ctx{pid_, {}};
    ::EnumWindows(CountChromeWindowsProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.windows;
  }

  std::string OmniboxText(HWND window) {
    return Narrow(ui_.FieldText(window, L"OmniboxViewViews"));
  }

  LoopbackServer server_;
};

TEST_F(SuperDragTest, LinkDragRightOpensInNewWindow) {
  StartSource(L"mouse_gesture=1\r\nsuper_drag=1\r\n");
  ASSERT_EQ(BrowserWindows().size(), 1u);

  const POINT start = ElementCenterScreen("lk");
  const POINT end{start.x + 260, start.y};
  DragLeftButton(start, {end});

  // Original tab stays on SourcePage in original window, and a new window has
  // TargetPage: 2 windows, 2 pages, original window still has 1 tab.
  ASSERT_TRUE(WaitUntil(
      [&] { return BrowserWindows().size() == 2 && Pages().size() == 2; },
      20s)) << "windows=" << BrowserWindows().size()
             << " pages=" << Pages().size();
  const Titles titles = Pages();
  ASSERT_EQ(titles.size(), 2u) << "titles: " << titles.size();
  EXPECT_TRUE(std::ranges::find(titles, "SourcePage") != titles.end());
  EXPECT_TRUE(std::ranges::find(titles, "TargetPage") != titles.end());
  EXPECT_EQ(ui_.Tabs(window_).size(), 1u);
}

TEST_F(SuperDragTest, SelectedTextDragRightSearchesInNewWindow) {
  StartSource(L"mouse_gesture=1\r\nsuper_drag=1\r\n");

  // Select the span's text programmatically, exactly as if selected by hand.
  const std::string selected = EvalSource(
      "(function(){var r=document.createRange();"
      "r.selectNodeContents(document.getElementById('sel'));"
      "var s=window.getSelection();s.removeAllRanges();s.addRange(r);"
      "return s.toString();})()");
  ASSERT_EQ(selected, "superdragtoken48271");

  const POINT start = ElementCenterScreen("sel");
  const POINT end{start.x + 260, start.y};
  DragLeftButton(start, {end});

  // A new window opens a search URL for the selected text with Chrome's
  // default search engine. Check omnibox or target URL (works offline too).
  HWND new_window = nullptr;
  ASSERT_TRUE(WaitUntil(
      [&] {
        const auto windows = BrowserWindows();
        if (windows.size() != 2) {
          return false;
        }
        for (HWND candidate : windows) {
          if (candidate == window_) {
            continue;
          }
          const std::string omnibox = OmniboxText(candidate);
          std::string urls;
          for (const std::string& u : TargetUrls()) {
            urls += u;
            urls.push_back(' ');
          }
          const std::string combined = omnibox + " " + urls;
          if (combined.find("superdragtoken48271") != std::string::npos &&
              combined.find('?') != std::string::npos) {
            new_window = candidate;
            return true;
          }
        }
        return false;
      },
      25s))
      << "Browser windows: " << BrowserWindows().size();

  ASSERT_NE(new_window, nullptr);
  // Source tab still on its original page and source text was NOT deleted by
  // a native MOVE drop.
  EXPECT_EQ(ui_.Tabs(window_).size(), 1u);
  EXPECT_EQ(EvalSource("document.getElementById('sel').textContent"),
            "superdragtoken48271");
  EXPECT_NE(EvalSource("location.pathname"), "/target");
}

TEST_F(SuperDragTest, UnboundDirectionKeepsNativeDropBehavior) {
  StartSource(L"mouse_gesture=1\r\nsuper_drag=1\r\n");

  // Default super drag binds only `→` (R). Dragging straight down (`D`) is not
  // bound, so the native drag is left alone. Chromium refuses to load a URL
  // dropped onto the document that dragged it (DragController skips load drops
  // when did_initiate_drag_ is set), so a same-page link drop is a no-op: no
  // new window opens and the source page stays.
  const POINT start = ElementCenterScreen("lk");
  const POINT end{start.x, start.y + 240};
  DragLeftButton(start, {end});

  EXPECT_TRUE(PagesStay({"SourcePage"}));
  EXPECT_EQ(BrowserWindows().size(), 1u);
}

TEST_F(SuperDragTest, EscCancelsSuperDragCleanly) {
  StartSource(L"mouse_gesture=1\r\nsuper_drag=1\r\n");

  const POINT start = ElementCenterScreen("lk");
  const POINT end{start.x + 260, start.y};
  DragLeftButton(start, {end}, /*release=*/false);
  Press(VK_ESCAPE);
  ::Sleep(120);
  ButtonUp(end, Button::kLeft);

  // Esc cancels the OLE drag: no new window and source page stays untouched.
  EXPECT_TRUE(PagesStay({"SourcePage"}));
  EXPECT_EQ(BrowserWindows().size(), 1u);

  // A subsequent super drag still works (no stuck flags or session state).
  const POINT start2 = ElementCenterScreen("lk");
  const POINT end2{start2.x + 260, start2.y};
  DragLeftButton(start2, {end2});
  ASSERT_TRUE(WaitUntil([&] { return BrowserWindows().size() == 2; }, 20s));
  ASSERT_TRUE(PagesBecome({"SourcePage", "TargetPage"}));
}

TEST_F(SuperDragTest, SuperDragDisabledByConfigKeepsNativeDrop) {
  StartSource(L"mouse_gesture=1\r\nsuper_drag=0\r\n");

  // super_drag=0 installs no hooks. Chrome's native same-page link drop is a
  // no-op (see UnboundDirectionKeepsNativeDropBehavior), so no new window opens
  // and the source page stays.
  const POINT start = ElementCenterScreen("lk");
  const POINT end{start.x + 260, start.y};
  DragLeftButton(start, {end});

  EXPECT_TRUE(PagesStay({"SourcePage"}));
  EXPECT_EQ(BrowserWindows().size(), 1u);
}

TEST_F(SuperDragTest, CustomSuperDragSectionOverridesDefaults) {
  StartSource(
      L"mouse_gesture=1\r\nsuper_drag=1\r\n[superdrag]\r\nlink_R=none\r\nlink_D=open\r\n");

  // Right is disabled via `none`: the native same-page drop is a no-op, so no
  // new window opens and the page stays.
  const POINT start = ElementCenterScreen("lk");
  DragLeftButton(start, {{start.x + 240, start.y}});
  EXPECT_TRUE(PagesStay({"SourcePage"}));
  EXPECT_EQ(BrowserWindows().size(), 1u);

  // Down is mapped to open; dragging down opens the link in a new window.
  const POINT start_d = ElementCenterScreen("lk");
  DragLeftButton(start_d, {{start_d.x, start_d.y + 240}});
  ASSERT_TRUE(WaitUntil([&] { return BrowserWindows().size() == 2; }, 20s));
  ASSERT_TRUE(PagesBecome({"SourcePage", "TargetPage"}));
}

}  // namespace
