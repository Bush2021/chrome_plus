#include "hooks.h"

#include <windows.h>

#include <initializer_list>
#include <string_view>

#include "detours.h"

#include "debuglog.h"

void InstallHooks(std::wstring_view purpose,
                  std::initializer_list<Hook> hooks) {
  for (const Hook& hook : hooks) {
    if (hook.module) {
      const HMODULE module =
          ::LoadLibraryExW(hook.module, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
      *hook.original = reinterpret_cast<void*>(
          module ? ::GetProcAddress(module, hook.name) : nullptr);
    }
  }
  ::DetourTransactionBegin();
  ::DetourUpdateThread(::GetCurrentThread());
  for (const Hook& hook : hooks) {
    ::DetourAttach(hook.original, hook.replacement);
  }
  const LONG error = ::DetourTransactionCommit();
  if (error != NO_ERROR) {
    DebugLog("{} hooks failed: {}", purpose, error);
  }
}
