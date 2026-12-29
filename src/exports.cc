// The functions of Windows' version.dll that src/exports.def can't take from
// kernelbase.dll. Chrome doesn't call them, so they load that DLL when used.

#include <windows.h>

#include <string>

namespace {

template <typename Function>
Function FindInWindowsVersionDll(const char* name) {
  // The name alone would find this DLL.
  wchar_t directory[MAX_PATH];
  const UINT length = ::GetSystemDirectoryW(directory, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return nullptr;
  }
  const std::wstring path = std::wstring(directory, length) + L"\\version.dll";
  const HMODULE dll = ::LoadLibraryW(path.c_str());
  return dll ? reinterpret_cast<Function>(::GetProcAddress(dll, name))
             : nullptr;
}

}  // namespace

// MSVC's linker wants a definition even of what exports.def only forwards, and
// for this one no library has any. Nothing exports or calls it.
extern "C" void GetFileVersionInfoByHandle() {}

DWORD APIENTRY VerInstallFileA(DWORD flags,
                               LPCSTR source_name,
                               LPCSTR target_name,
                               LPCSTR source_dir,
                               LPCSTR target_dir,
                               LPCSTR current_dir,
                               LPSTR temp_name,
                               PUINT temp_name_size) {
  const auto install =
      FindInWindowsVersionDll<decltype(&VerInstallFileA)>("VerInstallFileA");
  return install ? install(flags, source_name, target_name, source_dir,
                           target_dir, current_dir, temp_name, temp_name_size)
                 : VIF_OUTOFMEMORY;
}

DWORD APIENTRY VerInstallFileW(DWORD flags,
                               LPCWSTR source_name,
                               LPCWSTR target_name,
                               LPCWSTR source_dir,
                               LPCWSTR target_dir,
                               LPCWSTR current_dir,
                               LPWSTR temp_name,
                               PUINT temp_name_size) {
  const auto install =
      FindInWindowsVersionDll<decltype(&VerInstallFileW)>("VerInstallFileW");
  return install ? install(flags, source_name, target_name, source_dir,
                           target_dir, current_dir, temp_name, temp_name_size)
                 : VIF_OUTOFMEMORY;
}
