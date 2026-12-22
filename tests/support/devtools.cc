#include "devtools.h"

#include <format>
#include <thread>

#include "test_chrome.h"

using namespace std::chrono_literals;

namespace {

std::string Message(int id,
                    std::string_view method,
                    std::string_view params,
                    std::string_view session) {
  if (session.empty()) {
    return std::format(R"({{"id":{},"method":"{}","params":{}}})", id, method,
                       params);
  }
  return std::format(
      R"({{"id":{},"method":"{}","params":{},"sessionId":"{}"}})", id, method,
      params, session);
}

std::string JsonEscape(std::string_view text) {
  std::string escaped;
  for (char c : text) {
    if (c == '\n') {
      escaped += "\\n";
      continue;
    }
    if (c == '"' || c == '\\') {
      escaped += '\\';
    }
    escaped += c;
  }
  return escaped;
}

// Chrome writes the id first in every response.
std::string ResponsePrefix(int id) {
  return std::format(R"({{"id":{},)", id);
}

// Appends what `pipe` holds to `text` without blocking. False once every
// writer has closed it.
bool ReadAvailable(HANDLE pipe, std::string& text) {
  DWORD available = 0;
  if (!::PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
    return false;
  }
  if (available == 0) {
    std::this_thread::sleep_for(10ms);
    return true;
  }
  std::string chunk(available, '\0');
  DWORD read = 0;
  if (!::ReadFile(pipe, chunk.data(), available, &read, nullptr)) {
    return false;
  }
  text.append(chunk, 0, read);
  return true;
}

}  // namespace

std::string DevToolsPipe::Call(std::string_view method,
                               std::string_view params,
                               std::string_view session) {
  const int id = ++next_id_;
  std::string message = Message(id, method, params, session);
  message.push_back('\0');
  DWORD written = 0;
  if (!::WriteFile(to_chrome_, message.data(),
                   static_cast<DWORD>(message.size()), &written, nullptr)) {
    return {};
  }
  const std::string prefix = ResponsePrefix(id);
  const auto deadline = std::chrono::steady_clock::now() + kTimeout;
  while (std::chrono::steady_clock::now() < deadline) {
    for (size_t end; (end = received_.find('\0')) != std::string::npos;) {
      std::string response = received_.substr(0, end);
      received_.erase(0, end + 1);
      if (response.starts_with(prefix)) {
        return response;
      }
    }
    if (!ReadAvailable(from_chrome_, received_)) {
      return {};
    }
  }
  return {};
}

std::string DevToolsPipe::OpenTab(std::string_view url) {
  const std::string target =
      JsonString(Call("Target.createTarget",
                      std::format(R"({{"url":"{}"}})", JsonEscape(url))),
                 "targetId");
  return JsonString(
      Call("Target.attachToTarget",
           std::format(R"({{"targetId":"{}","flatten":true}})", target)),
      "sessionId");
}

std::string DevToolsPipe::Evaluate(std::string_view session,
                                   std::string_view expression) {
  return JsonString(
      Call("Runtime.evaluate",
           std::format(R"({{"awaitPromise":true,"expression":"{}"}})",
                       JsonEscape(expression)),
           session),
      "value");
}

std::string JsonString(std::string_view json, std::string_view key) {
  const std::string prefix = std::format(R"("{}":")", key);
  const size_t start = json.find(prefix);
  if (start == std::string_view::npos) {
    return {};
  }
  const size_t begin = start + prefix.size();
  size_t end = begin;
  while (end < json.size() && json[end] != '"') {
    end += json[end] == '\\' ? 2 : 1;
  }
  return end >= json.size() ? std::string()
                            : std::string(json.substr(begin, end - begin));
}

std::wstring ReadDevToolsUrl(HANDLE stderr_pipe,
                             std::chrono::milliseconds timeout) {
  constexpr std::string_view kListening = "DevTools listening on ";
  std::string text;
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    const size_t start = text.find(kListening);
    const size_t end = start == std::string::npos
                           ? std::string::npos
                           : text.find_first_of("\r\n", start);
    if (end != std::string::npos) {
      const std::string url = text.substr(start + kListening.size(),
                                          end - start - kListening.size());
      return std::wstring(url.begin(), url.end());
    }
    if (!ReadAvailable(stderr_pipe, text)) {
      return {};
    }
  }
  return {};
}

DevToolsSocket::~DevToolsSocket() {
  for (HINTERNET handle : {socket_, connection_, session_}) {
    if (handle) {
      ::WinHttpCloseHandle(handle);
    }
  }
}

bool DevToolsSocket::Connect(std::wstring_view url) {
  // ws://127.0.0.1:<port>/devtools/browser/<id>
  constexpr std::wstring_view kScheme = L"ws://";
  if (!url.starts_with(kScheme)) {
    return false;
  }
  url.remove_prefix(kScheme.size());
  const size_t colon = url.find(L':');
  const size_t slash = url.find(L'/');
  if (colon == std::wstring_view::npos || slash == std::wstring_view::npos) {
    return false;
  }
  const std::wstring host(url.substr(0, colon));
  const auto port = static_cast<INTERNET_PORT>(
      std::stoi(std::wstring(url.substr(colon + 1, slash - colon - 1))));
  const std::wstring path(url.substr(slash));

  session_ =
      ::WinHttpOpen(L"chrome_plus_browser_tests", WINHTTP_ACCESS_TYPE_NO_PROXY,
                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session_) {
    return false;
  }
  constexpr int kMs = static_cast<int>(kTimeout.count());
  ::WinHttpSetTimeouts(session_, kMs, kMs, kMs, kMs);
  connection_ = ::WinHttpConnect(session_, host.c_str(), port, 0);
  if (!connection_) {
    return false;
  }
  HINTERNET request =
      ::WinHttpOpenRequest(connection_, L"GET", path.c_str(), nullptr,
                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
  if (!request) {
    return false;
  }
  if (::WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr,
                         0) &&
      ::WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
      ::WinHttpReceiveResponse(request, nullptr)) {
    socket_ = ::WinHttpWebSocketCompleteUpgrade(request, 0);
  }
  ::WinHttpCloseHandle(request);
  return socket_ != nullptr;
}

std::string DevToolsSocket::Call(std::string_view method,
                                 std::string_view params,
                                 std::string_view session) {
  const int id = ++next_id_;
  std::string message = Message(id, method, params, session);
  if (::WinHttpWebSocketSend(
          socket_, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, message.data(),
          static_cast<DWORD>(message.size())) != NO_ERROR) {
    return {};
  }
  const std::string prefix = ResponsePrefix(id);
  while (true) {
    std::string response;
    WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
    do {
      char buffer[16384];
      DWORD read = 0;
      if (::WinHttpWebSocketReceive(socket_, buffer, sizeof(buffer), &read,
                                    &type) != NO_ERROR) {
        return {};
      }
      response.append(buffer, read);
    } while (type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE);
    if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
      return {};
    }
    if (response.starts_with(prefix)) {
      return response;
    }
  }
}
