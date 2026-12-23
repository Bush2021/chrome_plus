#include "hooks.h"

#include <windows.h>

#include <initializer_list>
#include <string_view>

#include "detours.h"

#include "debuglog.h"

void InstallHooks(std::wstring_view purpose,
                  std::initializer_list<Hook> hooks) {
  ::DetourTransactionBegin();
  ::DetourUpdateThread(::GetCurrentThread());
  for (const Hook& hook : hooks) {
    ::DetourAttach(hook.original, hook.replacement);
  }
  const LONG error = ::DetourTransactionCommit();
  if (error != NO_ERROR) {
    DebugLog(L"{} hooks failed: {}", purpose, error);
  }
}
