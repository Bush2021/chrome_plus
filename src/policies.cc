#include "policies.h"

#include <windows.h>

#include "config.h"
#include "hooks.h"
#include "utils.h"

namespace {

decltype(&RegOpenKeyExW) RawRegOpenKeyExW;

bool IsPolicyKey(LPCWSTR lpSubKey) {
  if (!lpSubKey) {
    return false;
  }
  return ContainsIgnoreCase(lpSubKey, L"Policies\\Google\\Chrome") ||
         ContainsIgnoreCase(lpSubKey, L"Policies\\Microsoft\\Edge") ||
         ContainsIgnoreCase(lpSubKey, L"Policies\\Chromium") ||
         ContainsIgnoreCase(lpSubKey, L"Policies\\BraveSoftware\\Brave");
}

LSTATUS APIENTRY MyRegOpenKeyExW(HKEY hKey,
                                 LPCWSTR lpSubKey,
                                 DWORD ulOptions,
                                 REGSAM samDesired,
                                 PHKEY phkResult) {
  // It is `HKEY_LOCAL_MACHINE` on my computer, but just in case.
  if ((hKey == HKEY_LOCAL_MACHINE || hKey == HKEY_CURRENT_USER) &&
      IsPolicyKey(lpSubKey)) {
    return ERROR_FILE_NOT_FOUND;
  }
  return RawRegOpenKeyExW(hKey, lpSubKey, ulOptions, samDesired, phkResult);
}

}  // namespace

void IgnorePolicies() {
  if (!GetConfig().ignore_policies) {
    return;
  }

  InstallHooks(L"Policy", {{L"advapi32.dll", "RegOpenKeyExW", RawRegOpenKeyExW,
                            MyRegOpenKeyExW}});
}
