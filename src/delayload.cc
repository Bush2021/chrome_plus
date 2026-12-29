// Loads the DLLs that CMakeLists.txt leaves for their first use. The helper in
// delayimp.lib does the same in about 3 KB more, and would also take a DLL from
// Chrome's folder.
// https://learn.microsoft.com/en-us/cpp/build/reference/understanding-the-helper-function

#include <windows.h>

#include <delayimp.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

template <typename T>
T* FromRva(RVA rva) {
  return reinterpret_cast<T*>(reinterpret_cast<BYTE*>(&__ImageBase) + rva);
}

}  // namespace

// Chrome's threads may get here at once: each then stores the same address.
extern "C" FARPROC WINAPI __delayLoadHelper2(PCImgDelayDescr descriptor,
                                             FARPROC* address) {
  const HMODULE module =
      ::LoadLibraryExA(FromRva<const char>(descriptor->rvaDLLName), nullptr,
                       LOAD_LIBRARY_SEARCH_SYSTEM32);
  const auto index = address - FromRva<FARPROC>(descriptor->rvaIAT);
  const IMAGE_THUNK_DATA& import =
      FromRva<const IMAGE_THUNK_DATA>(descriptor->rvaINT)[index];
  const char* const name =
      IMAGE_SNAP_BY_ORDINAL(import.u1.Ordinal)
          ? MAKEINTRESOURCEA(IMAGE_ORDINAL(import.u1.Ordinal))
          : FromRva<const IMAGE_IMPORT_BY_NAME>(
                static_cast<RVA>(import.u1.AddressOfData))
                ->Name;
  const FARPROC function = module ? ::GetProcAddress(module, name) : nullptr;
  if (!function) {
    __fastfail(FAST_FAIL_FATAL_APP_EXIT);
  }
  *address = function;
  return function;
}
