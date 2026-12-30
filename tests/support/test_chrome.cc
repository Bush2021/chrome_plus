#include "test_chrome.h"

#include <windows.h>

#include <propkey.h>
#include <psapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <winternl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <format>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>
#include <thread>

#include "command_line.h"

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

fs::path ExeDir() {
  wchar_t path[MAX_PATH];
  const DWORD size = ::GetModuleFileNameW(nullptr, path, MAX_PATH);
  return fs::path(std::wstring(path, size)).parent_path();
}

std::optional<fs::path> SourceDir() {
  wchar_t value[MAX_PATH];
  const DWORD size =
      ::GetEnvironmentVariableW(L"CHROME_PLUS_TEST_CHROME", value, MAX_PATH);
  if (size == 0 || size >= MAX_PATH) {
    return std::nullopt;
  }
  return fs::path(std::wstring(value, size));
}

// Beside the Chrome it copies: hard links need the same volume.
fs::path CopyDir() {
  return SourceDir()->parent_path() / L"chrome_plus_tests";
}

// The copy that each test's installation links to. The source may be on
// another volume, such as a folder mapped into Windows Sandbox, where every
// installation would be a full copy.
fs::path ChromeCopy() {
  return CopyDir() / L"Chrome";
}

std::wstring Lower(std::wstring text) {
  std::ranges::transform(text, text.begin(), [](wchar_t c) {
    return static_cast<wchar_t>(std::towlower(c));
  });
  return text;
}

std::wstring ImagePath(HANDLE process) {
  wchar_t path[MAX_PATH * 2];
  DWORD size = static_cast<DWORD>(std::size(path));
  return ::QueryFullProcessImageNameW(process, 0, path, &size)
             ? std::wstring(path, size)
             : std::wstring();
}

std::wstring CommandLineOf(HANDLE process) {
  using QueryInformation = LONG(WINAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
  static const auto query = reinterpret_cast<QueryInformation>(
      reinterpret_cast<void*>(::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"),
                                               "NtQueryInformationProcess")));
  constexpr ULONG kProcessCommandLineInformation = 60;
  constexpr LONG kLengthMismatch = static_cast<LONG>(0xC0000004);
  ULONG size = 0;
  // Any other status, as for a process that is ending, leaves a wrong size.
  if (query(process, kProcessCommandLineInformation, nullptr, 0, &size) !=
      kLengthMismatch) {
    return {};
  }
  std::vector<BYTE> buffer(size);
  if (query(process, kProcessCommandLineInformation, buffer.data(), size,
            &size) < 0) {
    return {};
  }
  const auto* text = reinterpret_cast<const UNICODE_STRING*>(buffer.data());
  return std::wstring(text->Buffer, text->Length / sizeof(wchar_t));
}

// The Chrome processes whose image is in `dir`. The tests stop only those in
// `CopyDir`.
std::vector<ChromeProcess> ProcessesIn(const fs::path& dir) {
  std::vector<ChromeProcess> result;
  const std::wstring prefix = Lower(dir.wstring() + L"\\");
  Handle snapshot(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
  PROCESSENTRY32W entry{.dwSize = sizeof(entry)};
  for (BOOL ok = ::Process32FirstW(snapshot.get(), &entry); ok;
       ok = ::Process32NextW(snapshot.get(), &entry)) {
    if (_wcsicmp(entry.szExeFile, L"chrome.exe") != 0) {
      continue;
    }
    Handle process(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                 entry.th32ProcessID));
    if (!process.get() ||
        !Lower(ImagePath(process.get())).starts_with(prefix)) {
      continue;
    }
    result.push_back({entry.th32ProcessID, entry.th32ParentProcessID,
                      CommandLineOf(process.get())});
  }
  return result;
}

void KillProcessesIn(const fs::path& dir) {
  for (const ChromeProcess& chrome : ProcessesIn(dir)) {
    Handle process(
        ::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, chrome.pid));
    if (process.get()) {
      ::TerminateProcess(process.get(), 1);
      ::WaitForSingleObject(process.get(), 5000);
    }
  }
}

// Retries while a process that just ended still holds a file.
bool RemoveAll(const fs::path& path) {
  std::error_code error;
  for (int attempt = 0; attempt < 50; ++attempt) {
    fs::remove_all(path, error);
    if (!error) {
      return true;
    }
    std::this_thread::sleep_for(100ms);
  }
  return false;
}

// A folder for the installation of `test_name`. Windows can still hold the one
// of an earlier test with the same name.
fs::path NewDir(std::wstring_view test_name) {
  // Many people keep Chrome in a folder with spaces or Chinese characters.
  const fs::path first = CopyDir() / std::format(L"{} 测试", test_name);
  fs::path dir = first;
  std::error_code error;
  for (int i = 2; fs::status(dir, error).type() != fs::file_type::not_found;
       ++i) {
    dir = std::format(L"{} {}", first.wstring(), i);
  }
  return dir;
}

// A hard link costs no time or space. Chrome and Chrome++ never write to
// these files, so the original stays as it is.
bool LinkOrCopy(const fs::path& from, const fs::path& to) {
  return ::CreateHardLinkW(to.c_str(), from.c_str(), nullptr) ||
         ::CopyFileW(from.c_str(), to.c_str(), TRUE);
}

// Returns what went wrong, empty on success.
std::string LinkFile(const fs::path& from,
                     const fs::path& to,
                     const fs::path& name) {
  fs::create_directories((to / name).parent_path());
  return LinkOrCopy(from / name, to / name)
             ? std::string()
             : std::format("Can't copy {}: error {}", (from / name).string(),
                           ::GetLastError());
}

// Links every file under `from / name`.
std::string LinkTree(const fs::path& from,
                     const fs::path& to,
                     const fs::path& name) {
  std::string error;
  for (const fs::directory_entry& entry :
       fs::recursive_directory_iterator(from / name)) {
    if (error.empty() && entry.is_regular_file()) {
      error = LinkFile(from, to, fs::relative(entry.path(), from));
    }
  }
  return error;
}

bool IsVersionDir(const fs::directory_entry& entry) {
  const std::wstring name = entry.path().filename().wstring();
  return entry.is_directory() && !name.empty() && std::iswdigit(name[0]) &&
         std::ranges::all_of(
             name, [](wchar_t c) { return std::iswdigit(c) || c == L'.'; });
}

// A pipe whose `child` end Chrome inherits. Large, so that output the test
// doesn't read can't block Chrome.
struct Pipe {
  Handle ours;
  Handle child;
};

Pipe MakePipe(bool child_reads) {
  HANDLE read = nullptr;
  HANDLE write = nullptr;
  ::CreatePipe(&read, &write, nullptr, 1 << 20);
  Pipe pipe;
  pipe.child = Handle(child_reads ? read : write);
  pipe.ours = Handle(child_reads ? write : read);
  ::SetHandleInformation(pipe.child.get(), HANDLE_FLAG_INHERIT,
                         HANDLE_FLAG_INHERIT);
  return pipe;
}

}  // namespace

void Handle::Reset(HANDLE handle) {
  if (handle_ && handle_ != INVALID_HANDLE_VALUE) {
    ::CloseHandle(handle_);
  }
  handle_ = handle;
}

bool ChromeProcess::IsBrowser() const {
  return GetSwitchValue(command_line.c_str(), L"--portable") &&
         !GetSwitchValue(command_line.c_str(), L"--type");
}

std::optional<std::string> TestChrome::SkipReason() {
  const std::optional<fs::path> source = SourceDir();
  if (!source || source->empty()) {
    return "Set CHROME_PLUS_TEST_CHROME to the folder of chrome.exe to run "
           "the browser tests.";
  }
  return std::nullopt;
}

std::string TestChrome::MakeCopy() {
  const fs::path source = *SourceDir();
  if (!fs::exists(source / L"chrome.exe")) {
    return std::format("No chrome.exe in {}", source.string());
  }
  DWORD type = 0;
  if (::GetBinaryTypeW((source / L"chrome.exe").c_str(), &type) &&
      (type == SCS_64BIT_BINARY) != (sizeof(void*) == 8)) {
    return "The Chrome in CHROME_PLUS_TEST_CHROME can't load this "
           "architecture's version.dll.";
  }
  KillProcessesIn(CopyDir());
  if (!RemoveAll(CopyDir())) {
    return std::format("Can't replace {}", CopyDir().string());
  }
  const fs::path copy = ChromeCopy();
  std::string error = LinkFile(source, copy, L"chrome.exe");
  for (const fs::directory_entry& entry : fs::directory_iterator(source)) {
    if (error.empty() && IsVersionDir(entry)) {
      error = LinkTree(source, copy, entry.path().filename());
    }
  }
  return error;
}

void TestChrome::RemoveCopy() {
  KillProcessesIn(CopyDir());
  RemoveAll(CopyDir());
}

TestChrome::TestChrome(std::wstring_view test_name) : dir_(NewDir(test_name)) {}

TestChrome::~TestChrome() {
  KillProcessesIn(dir_);
  RemoveAll(dir_);
}

std::string TestChrome::Install() const {
  if (std::string error = LinkTree(ChromeCopy(), app(), L""); !error.empty()) {
    return error;
  }
  if (!::CopyFileW((ExeDir() / L"version.dll").c_str(),
                   (app() / L"version.dll").c_str(), TRUE)) {
    return std::format("Can't install version.dll: error {}", ::GetLastError());
  }
  // Without Chrome++, Chrome puts its profile under LOCALAPPDATA
  // (`GetDefaultUserDataDirectory` in chrome/install_static/user_data_dir.cc).
  // A DLL that fails to load must not open the profile of the person at this
  // computer.
  const fs::path local = dir_ / L"LocalAppData";
  fs::create_directories(local);
  ::SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str());
  return {};
}

void TestChrome::WriteIni(std::wstring_view lines) const {
  // GetPrivateProfileString reads UTF-16 LE with a BOM, as the shipped ini is.
  const std::wstring text =
      std::format(L"\xFEFF[general]\r\ndebug_log=1\r\n{}", lines);
  std::ofstream(app() / L"chrome++.ini", std::ios::binary)
      .write(reinterpret_cast<const char*>(text.data()),
             static_cast<std::streamsize>(text.size() * sizeof(wchar_t)));
}

void TestChrome::UseShippedIni() const {
  fs::copy_file(ExeDir() / L"chrome++.ini", app() / L"chrome++.ini",
                fs::copy_options::overwrite_existing);
}

Launched TestChrome::Launch(std::wstring_view args,
                            Client client,
                            WORD show) const {
  // A child process exits when the browser doesn't answer it within 15 s
  // (`ChildThreadImpl::EnsureConnected` in content/child/child_thread_impl.cc).
  // A CI runner can stall for longer. Chrome then logs "Network service
  // crashed", and the first page may never load.
  std::wstring command_line = std::format(
      LR"("{}" --no-first-run --no-default-browser-check)"
      LR"( --ipc-connection-timeout=120)",
      (app() / L"chrome.exe").wstring());
  STARTUPINFOW startup{.cb = sizeof(startup),
                       .dwFlags = STARTF_USESHOWWINDOW,
                       .wShowWindow = show};
  std::vector<BYTE> crt;
  Pipe to_chrome;
  Pipe from_chrome;
  Handle null;
  switch (client) {
    case Client::kNone:
      break;
    case Client::kCrtPipes: {
      to_chrome = MakePipe(true);
      from_chrome = MakePipe(false);
      // What the C runtime reads from `lpReserved2`: the descriptor count, a
      // flag byte per descriptor, then a handle per descriptor.
      constexpr int kCount = 5;
      constexpr BYTE kOpenPipe = 0x01 | 0x08;  // FOPEN | FPIPE
      const BYTE flags[kCount] = {0, 0, 0, kOpenPipe, kOpenPipe};
      const HANDLE handles[kCount] = {
          INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE,
          to_chrome.child.get(), from_chrome.child.get()};
      crt.resize(sizeof(int) + sizeof(flags) + sizeof(handles));
      std::memcpy(crt.data(), &kCount, sizeof(int));
      std::memcpy(crt.data() + sizeof(int), flags, sizeof(flags));
      std::memcpy(crt.data() + sizeof(int) + sizeof(flags), handles,
                  sizeof(handles));
      startup.cbReserved2 = static_cast<WORD>(crt.size());
      startup.lpReserved2 = crt.data();
      break;
    }
    case Client::kRawPipes:
      to_chrome = MakePipe(true);
      from_chrome = MakePipe(false);
      command_line += std::format(
          L" --remote-debugging-pipe --remote-debugging-io-pipes={},{}",
          HandleToULong(to_chrome.child.get()),
          HandleToULong(from_chrome.child.get()));
      break;
    case Client::kStderr: {
      from_chrome = MakePipe(false);
      SECURITY_ATTRIBUTES inherit{.nLength = sizeof(inherit),
                                  .bInheritHandle = TRUE};
      null = Handle(::CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                                  OPEN_EXISTING, 0, nullptr));
      startup.dwFlags |= STARTF_USESTDHANDLES;
      startup.hStdInput = null.get();
      startup.hStdOutput = null.get();
      startup.hStdError = from_chrome.child.get();
      break;
    }
  }
  command_line.push_back(L' ');
  command_line.append(args);
  PROCESS_INFORMATION info{};
  if (!::CreateProcessW(nullptr, command_line.data(), nullptr, nullptr,
                        client != Client::kNone, 0, nullptr, nullptr, &startup,
                        &info)) {
    return {};
  }
  ::CloseHandle(info.hThread);
  Launched launched;
  launched.process = Handle(info.hProcess);
  launched.pid = info.dwProcessId;
  launched.to_chrome = std::move(to_chrome.ours);
  launched.from_chrome = std::move(from_chrome.ours);
  return launched;
}

std::vector<ChromeProcess> TestChrome::Processes() const {
  return ProcessesIn(app());
}

std::vector<ChromeProcess> TestChrome::Browsers() const {
  std::vector<ChromeProcess> result = Processes();
  std::erase_if(
      result, [](const ChromeProcess& chrome) { return !chrome.IsBrowser(); });
  return result;
}

std::vector<HWND> TestChrome::Windows(DWORD pid) const {
  struct Search {
    DWORD pid;
    std::vector<HWND> windows;
  } search{pid, {}};
  ::EnumWindows(
      [](HWND hwnd, LPARAM param) -> BOOL {
        auto* search = reinterpret_cast<Search*>(param);
        DWORD owner = 0;
        ::GetWindowThreadProcessId(hwnd, &owner);
        if (owner == search->pid && ::IsWindowVisible(hwnd)) {
          search->windows.push_back(hwnd);
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&search));
  return search.windows;
}

bool TestChrome::Quit() const {
  return WaitUntil([&] {
    // Again each time: Chrome may have been opening one.
    for (const ChromeProcess& browser : Browsers()) {
      for (HWND hwnd : Windows(browser.pid)) {
        ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
      }
    }
    return Processes().empty();
  });
}

std::vector<fs::path> TestChrome::CrashDumps() const {
  std::vector<fs::path> dumps;
  for (const fs::directory_entry& entry :
       fs::recursive_directory_iterator(dir_)) {
    if (entry.path().extension() == L".dmp") {
      dumps.push_back(entry.path());
    }
  }
  return dumps;
}

std::string TestChrome::DebugLog() const {
  return ReadAll(app() / L"Chrome++_Debug.log");
}

std::wstring AppUserModelId(HWND window) {
  Microsoft::WRL::ComPtr<IPropertyStore> store;
  PROPVARIANT value;
  ::PropVariantInit(&value);
  std::wstring id;
  if (SUCCEEDED(::SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&store))) &&
      SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)) &&
      value.vt == VT_LPWSTR) {
    id = value.pwszVal;
  }
  ::PropVariantClear(&value);
  return id;
}

std::vector<fs::path> LoadedModules(DWORD pid, std::wstring_view name) {
  Handle process(
      ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid));
  HMODULE modules[1024];
  DWORD size = 0;
  std::vector<fs::path> paths;
  if (!process.get() ||
      !::EnumProcessModules(process.get(), modules, sizeof(modules), &size)) {
    return paths;
  }
  for (size_t i = 0; i < std::min<size_t>(size / sizeof(HMODULE), 1024); ++i) {
    wchar_t path[MAX_PATH]{};
    ::GetModuleFileNameExW(process.get(), modules[i], path, MAX_PATH);
    const fs::path module = path;
    if (::_wcsicmp(module.filename().c_str(), std::wstring(name).c_str()) ==
        0) {
      paths.push_back(module);
    }
  }
  return paths;
}

DWORD ExitCode(const Launched& launched) {
  DWORD code = STILL_ACTIVE;
  ::GetExitCodeProcess(launched.process.get(), &code);
  return code;
}

int LineCount(const std::filesystem::path& file) {
  std::ifstream stream(file);
  return static_cast<int>(std::count(std::istreambuf_iterator<char>(stream),
                                     std::istreambuf_iterator<char>(), '\n'));
}

std::vector<std::string> ReadLines(const std::filesystem::path& file) {
  std::ifstream stream(file);
  std::vector<std::string> lines;
  for (std::string line; std::getline(stream, line);) {
    line.erase(line.find_last_not_of(" \r") + 1);
    lines.push_back(line);
  }
  return lines;
}

std::optional<std::filesystem::path> ArtifactsDir() {
  wchar_t path[MAX_PATH];
  const DWORD size =
      ::GetEnvironmentVariableW(L"CHROME_PLUS_TEST_ARTIFACTS", path, MAX_PATH);
  if (size == 0 || size >= MAX_PATH) {
    return std::nullopt;
  }
  fs::create_directories(path);
  return path;
}

std::string ReadAll(const std::filesystem::path& file) {
  std::ifstream stream(file, std::ios::binary);
  std::ostringstream text;
  text << stream.rdbuf();
  return text.str();
}

bool WaitUntil(const std::function<bool()>& condition,
               std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!condition()) {
    if (std::chrono::steady_clock::now() >= deadline) {
      return false;
    }
    std::this_thread::sleep_for(50ms);
  }
  return true;
}
