#include "aboutpage.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "detours.h"

#include "localepak.h"
#include "utils.h"
#include "version.h"

namespace {

auto RawCreateFileMappingW = CreateFileMappingW;
auto RawGetFileSizeEx = GetFileSizeEx;

// The browser process reads the license text from its locale pak and puts it in
// the page's template as raw HTML (`$i18nRaw{aboutProductLicense}` in
// chrome/browser/resources/settings/about_page/about_page.html.ts), so a style
// there reaches the whole page. The rest of the page comes from resources.pak,
// which the page's own process reads: changing that takes this DLL in every
// renderer.
constexpr std::string_view kHtml =
    "<style>#updateStatusMessage,.icon-container{display:none}"
    ".cr-row:has(>.icon-container){min-height:var(--cr-section-min-height)}"
    "</style>"
    R"(<div class="info-section">Powered by <a target="_blank" )"
    R"(href="https://github.com/Bush2021/chrome_plus">Chrome++ Next</a> )" RELEASE_VER_STR BUILD_ARCH
    "</div>";

// The locale pak Chrome is loading. `base::MemoryMappedFile` creates the
// file's mapping, asks for the file's size and maps a view, and `ui::DataPack`
// rejects a pak whose index passes that size. So the mapping it gets has room
// for the longer pak but holds the original until Chrome asks for the size.
struct PendingPak {
  uint8_t* view = nullptr;
  int64_t original_size = 0;
  std::vector<uint8_t> patched;
};
PendingPak pending_pak;
// Set last, since any thread can ask for a file's size.
std::atomic<HANDLE> pending_file = nullptr;
std::atomic<bool> is_done = false;

bool IsLocalePak(HANDLE file) {
  if (!file || file == INVALID_HANDLE_VALUE) {
    return false;
  }
  alignas(FILE_NAME_INFO)
      BYTE buffer[sizeof(FILE_NAME_INFO) + MAX_PATH * 2 * sizeof(wchar_t)];
  auto* info = reinterpret_cast<FILE_NAME_INFO*>(buffer);
  if (!GetFileInformationByHandleEx(file, FileNameInfo, info, sizeof(buffer))) {
    return false;
  }
  const std::wstring_view name(info->FileName,
                               info->FileNameLength / sizeof(wchar_t));
  return name.contains(L"\\Locales\\") && name.ends_with(L".pak");
}

// Returns the mapping Chrome gets for the locale pak in `original`, or nothing
// when that stays as it is.
HANDLE MapWithRoom(HANDLE file, HANDLE original) {
  LARGE_INTEGER size{};
  if (!RawGetFileSizeEx(file, &size)) {
    return nullptr;
  }
  const void* pak = MapViewOfFile(original, FILE_MAP_READ, 0, 0, 0);
  if (!pak) {
    return nullptr;
  }
  const std::span<const uint8_t> bytes(static_cast<const uint8_t*>(pak),
                                       static_cast<size_t>(size.QuadPart));
  std::vector<uint8_t> patched = AddToLicenseText(bytes, kHtml);
  HANDLE mapping = nullptr;
  uint8_t* view = nullptr;
  if (!patched.empty()) {
    mapping =
        RawCreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                              static_cast<DWORD>(patched.size()), nullptr);
  }
  if (mapping) {
    view =
        static_cast<uint8_t*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, 0));
  }
  if (view) {
    std::memcpy(view, bytes.data(), bytes.size());
  } else if (mapping) {
    CloseHandle(mapping);
    mapping = nullptr;
  }
  UnmapViewOfFile(pak);
  if (mapping) {
    pending_pak = {view, size.QuadPart, std::move(patched)};
    pending_file = file;
  }
  return mapping;
}

HANDLE WINAPI MyCreateFileMappingW(HANDLE file,
                                   LPSECURITY_ATTRIBUTES attributes,
                                   DWORD protect,
                                   DWORD size_high,
                                   DWORD size_low,
                                   LPCWSTR name) {
  const HANDLE original = RawCreateFileMappingW(file, attributes, protect,
                                                size_high, size_low, name);
  if (is_done || !original || !IsLocalePak(file)) {
    return original;
  }
  const HANDLE mapping = MapWithRoom(file, original);
  if (!mapping) {
    // Also an empty pak: a language with grammatical genders has three.
    DebugLog(L"About page: no license text in this locale pak");
    return original;
  }
  is_done = true;
  CloseHandle(original);
  return mapping;
}

BOOL WINAPI MyGetFileSizeEx(HANDLE file, PLARGE_INTEGER size) {
  if (!RawGetFileSizeEx(file, size)) {
    return FALSE;
  }
  if (file && file == pending_file &&
      size->QuadPart == pending_pak.original_size) {
    pending_file = nullptr;
    const PendingPak pak = std::exchange(pending_pak, {});
    std::memcpy(pak.view, pak.patched.data(), pak.patched.size());
    UnmapViewOfFile(pak.view);
    size->QuadPart = static_cast<LONGLONG>(pak.patched.size());
    DebugLog(L"About page: added Chrome++ Next to the license text");
  }
  return TRUE;
}

}  // namespace

void PatchAboutPage() {
  DetourTransactionBegin();
  DetourUpdateThread(GetCurrentThread());
  DetourAttach(&RawCreateFileMappingW, MyCreateFileMappingW);
  DetourAttach(&RawGetFileSizeEx, MyGetFileSizeEx);
  const auto status = DetourTransactionCommit();
  if (status != NO_ERROR) {
    DebugLog(L"About page hooks failed: {}", status);
  }
}
