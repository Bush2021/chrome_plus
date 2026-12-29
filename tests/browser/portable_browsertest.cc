#include <windows.h>

#include <propkey.h>
#include <psapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wincrypt.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "detours.h"

#include "chrome_test.h"
#include "command_line.h"
#include "devtools.h"
#include "gtest/gtest.h"
#include "test_chrome.h"

using namespace std::chrono_literals;

namespace {

class PortableTest : public ChromeTest {
 protected:
  std::vector<ChromeProcess> WaitForRenderers() const {
    std::vector<ChromeProcess> renderers;
    WaitUntil([&] {
      renderers = chrome_->Processes();
      std::erase_if(renderers, [](const ChromeProcess& chrome) {
        return !chrome.command_line.contains(L"--type=renderer");
      });
      return !renderers.empty();
    });
    return renderers;
  }
};

std::string FromBase64(const std::string& text) {
  DWORD size = 0;
  ::CryptStringToBinaryA(text.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &size,
                         nullptr, nullptr);
  std::string bytes(size, '\0');
  ::CryptStringToBinaryA(text.c_str(), 0, CRYPT_STRING_BASE64,
                         reinterpret_cast<BYTE*>(bytes.data()), &size, nullptr,
                         nullptr);
  return bytes;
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

std::optional<bool> IsWin32kBlocked(DWORD pid) {
  Handle process(::OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid));
  PROCESS_MITIGATION_SYSTEM_CALL_DISABLE_POLICY policy{};
  if (!process.get() || !::GetProcessMitigationPolicy(
                            process.get(), ProcessSystemCallDisablePolicy,
                            &policy, sizeof(policy))) {
    return std::nullopt;
  }
  return policy.DisallowWin32kSystemCalls != 0;
}

// The files called `name` that `pid` has loaded.
std::vector<std::filesystem::path> LoadedModules(DWORD pid,
                                                 std::wstring_view name) {
  Handle process(
      ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid));
  HMODULE modules[1024];
  DWORD size = 0;
  std::vector<std::filesystem::path> paths;
  if (!process.get() ||
      !::EnumProcessModules(process.get(), modules, sizeof(modules), &size)) {
    return paths;
  }
  for (size_t i = 0; i < std::min<size_t>(size / sizeof(HMODULE), 1024); ++i) {
    wchar_t path[MAX_PATH]{};
    ::GetModuleFileNameExW(process.get(), modules[i], path, MAX_PATH);
    const std::filesystem::path module = path;
    if (::_wcsicmp(module.filename().c_str(), std::wstring(name).c_str()) ==
        0) {
      paths.push_back(module);
    }
  }
  return paths;
}

// Makes `exe` import the first function of `dll`, as setdll does.
bool AddImport(const std::filesystem::path& exe, std::string dll) {
  const std::filesystem::path original = exe.wstring() + L".original";
  // Windows can hold on to the file for a moment after Chrome has left.
  if (!WaitUntil([&] {
        std::error_code error;
        std::filesystem::rename(exe, original, error);
        return !error;
      })) {
    return false;
  }
  Handle source(::CreateFileW(original.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, 0, nullptr));
  Handle target(::CreateFileW(exe.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                              nullptr, CREATE_NEW, 0, nullptr));
  const PDETOUR_BINARY binary = ::DetourBinaryOpen(source.get());
  if (!binary) {
    return false;
  }
  const auto add_once = [](PVOID name, LPCSTR file, LPCSTR* added) -> BOOL {
    auto& dll = *static_cast<const char**>(name);
    if (!file && dll) {
      *added = std::exchange(dll, nullptr);
    }
    return TRUE;
  };
  const char* name = dll.c_str();
  const bool done = ::DetourBinaryEditImports(binary, &name, add_once, nullptr,
                                              nullptr, nullptr) &&
                    ::DetourBinaryWrite(binary, target.get());
  ::DetourBinaryClose(binary);
  return done;
}

// Chrome loads this DLL in place of Windows' own.
TEST(ExportsTest, HasTheFunctionsOfWindowsVersionDll) {
  wchar_t path[MAX_PATH];
  ::GetModuleFileNameW(nullptr, path, MAX_PATH);
  const HMODULE ours = ::LoadLibraryW(
      std::filesystem::path(path).replace_filename(L"version.dll").c_str());
  ASSERT_TRUE(ours);
  ::GetSystemDirectoryW(path, MAX_PATH);
  const HMODULE windows =
      ::LoadLibraryW((std::filesystem::path(path) / L"version.dll").c_str());
  ASSERT_TRUE(windows);
  ASSERT_NE(ours, windows);

  std::vector<std::string> names;
  ::DetourEnumerateExports(
      windows, &names, [](PVOID names, ULONG, LPCSTR name, PVOID) -> BOOL {
        if (name) {
          static_cast<std::vector<std::string>*>(names)->emplace_back(name);
        }
        return TRUE;
      });
  EXPECT_GE(names.size(), 17u);
  for (const std::string& name : names) {
    EXPECT_TRUE(::GetProcAddress(ours, name.c_str())) << name;
  }

  // This one has to find the DLL of Windows by itself.
  const auto install = [](HMODULE dll) {
    const auto function = reinterpret_cast<decltype(&::VerInstallFileW)>(
        ::GetProcAddress(dll, "VerInstallFileW"));
    wchar_t temp_name[MAX_PATH]{};
    UINT size = MAX_PATH;
    return function(0, L"missing.dll", L"missing.dll", L"C:\\", L"C:\\", L"",
                    temp_name, &size);
  };
  EXPECT_EQ(install(ours), install(windows));
  EXPECT_TRUE(install(ours) & VIF_CANNOTREADSRC);
}

TEST_F(PortableTest, ShippedIniKeepsDataBesideTheAppFolder) {
  chrome_->UseShippedIni();
  chrome_->Launch(L"about:blank");
  const std::optional<ChromeProcess> browser = WaitForBrowser();
  ASSERT_TRUE(browser);
  const wchar_t* command_line = browser->command_line.c_str();
  EXPECT_EQ(GetSwitchValue(command_line, L"--user-data-dir"),
            chrome_->data().wstring());
  EXPECT_EQ(GetSwitchValue(command_line, L"--disk-cache-dir"),
            chrome_->cache().wstring());
  EXPECT_TRUE(WaitUntil([&] {
    return std::filesystem::exists(chrome_->data() / L"Local State");
  }));
  EXPECT_FALSE(
      std::filesystem::exists(chrome_->dir() / L"LocalAppData" / L"Google"));
  EXPECT_FALSE(std::filesystem::exists(chrome_->app() / L"Chrome++_Debug.log"));
}

// Windows drops the first and the last quotation mark of a value.
TEST_F(PortableTest, CommandLineKeepsItsQuotationMarks) {
  for (const wchar_t* configured :
       {LR"("--test-a=a b" "--test-b=c d")", LR"("--test-a=a b --test-b=c d")",
        LR"("--test-a="a b" --test-b="c d"")"}) {
    chrome_->WriteIni(std::format(L"command_line={}\r\n", configured));
    chrome_->Launch(L"about:blank");
    const std::optional<ChromeProcess> browser = WaitForBrowser();
    ASSERT_TRUE(browser);
    const wchar_t* command_line = browser->command_line.c_str();
    EXPECT_EQ(GetSwitchValue(command_line, L"--test-a"), L"a b");
    EXPECT_EQ(GetSwitchValue(command_line, L"--test-b"), L"c d");
    ASSERT_TRUE(chrome_->Quit());
  }
}

TEST_F(PortableTest, KeepsAnOversizedDebugLogAsThePreviousOne) {
  chrome_->WriteIni(L"");
  const std::filesystem::path log = chrome_->app() / L"Chrome++_Debug.log";
  const std::filesystem::path old = chrome_->app() / L"Chrome++_Debug.old.log";
  constexpr size_t kSize = 1100 * 1024;
  std::ofstream(log) << std::string(kSize, 'a');
  chrome_->Launch(L"about:blank");
  ASSERT_TRUE(WaitForBrowser());
  EXPECT_EQ(std::filesystem::file_size(old), kSize);
  EXPECT_LT(std::filesystem::file_size(log), kSize);
}

// Chrome encrypts its cookies and passwords with a key that Windows ties to
// this computer and user. Chrome++ keeps the key as it is, so the data folder
// opens on another computer.
TEST_F(PortableTest, DataFolderOpensOnAnotherComputer) {
  chrome_->Launch(L"about:blank");
  std::string key;
  ASSERT_TRUE(WaitUntil([&] {
    key =
        JsonString(ReadAll(chrome_->data() / L"Local State"), "encrypted_key");
    return !key.empty();
  }));
  // `OSCryptImpl::Init` in components/os_crypt/sync/os_crypt_win.cc
  const std::string bytes = FromBase64(key);
  EXPECT_TRUE(bytes.starts_with("DPAPI"));
  EXPECT_EQ(bytes.size(), 5u + 32u);
}

// Regression: #224
TEST_F(PortableTest, WindowsShareATaskbarGroupOfTheirOwn) {
  chrome_->Launch(L"about:blank");
  const std::optional<ChromeProcess> browser = WaitForBrowser();
  ASSERT_TRUE(browser);
  std::wstring id;
  EXPECT_TRUE(WaitUntil([&] {
    for (HWND window : chrome_->Windows(browser->pid)) {
      id = AppUserModelId(window);
      if (!id.empty()) {
        return true;
      }
    }
    return false;
  }));
  EXPECT_TRUE(id.starts_with(L"ChromePlusNext."))
      << std::string(id.begin(), id.end());
}

// Regression: #76
TEST_F(PortableTest, RenderersDontLoadChromePlus) {
  // The import Chrome has, then the one setdll adds to a browser without it.
  for (const std::wstring name : {L"version.dll", L"lz32.dll"}) {
    if (name == L"lz32.dll") {
      std::filesystem::rename(chrome_->app() / L"version.dll",
                              chrome_->app() / name);
      ASSERT_TRUE(AddImport(chrome_->app() / L"chrome.exe", "lz32.dll"));
    }
    const Launched launcher = chrome_->Launch(
        L"--remote-debugging-pipe about:blank", Client::kCrtPipes);
    DevToolsPipe devtools(launcher.to_chrome.get(), launcher.from_chrome.get());
    const std::string page = devtools.OpenTab("data:text/html,renderer");
    ASSERT_FALSE(page.empty());
    EXPECT_TRUE(WaitUntil([&] {
      return devtools.Evaluate(page, "document.body.textContent") == "renderer";
    }));
    const std::vector<ChromeProcess> renderers = WaitForRenderers();
    ASSERT_FALSE(renderers.empty());
    for (const ChromeProcess& renderer : renderers) {
      std::vector<std::filesystem::path> modules;
      ASSERT_TRUE(WaitUntil([&] {
        modules = LoadedModules(renderer.pid, name);
        return !modules.empty();
      }));
      ASSERT_EQ(modules.size(), 1u);
      EXPECT_FALSE(std::filesystem::equivalent(modules[0].parent_path(),
                                               chrome_->app()));
    }
    ASSERT_TRUE(chrome_->Quit());
  }
}

// Regression: #68
// Regression: d697555 fix: clear win32k lockdown mitigation bit correctly
TEST_F(PortableTest, Win32kSettingLetsRenderersUseWin32k) {
  for (const bool allow : {false, true}) {
    chrome_->WriteIni(allow ? L"win32k=1\r\n" : L"");
    chrome_->Launch(L"data:text/html,renderer");
    const std::vector<ChromeProcess> renderers = WaitForRenderers();
    ASSERT_FALSE(renderers.empty());
    EXPECT_EQ(IsWin32kBlocked(renderers.front().pid), !allow);
    ASSERT_TRUE(chrome_->Quit());
  }
}

}  // namespace
