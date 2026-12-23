#include "green.h"

#include <windows.h>

#include <processthreadsapi.h>

#include "detours.h"

#include "config.h"
#include "utils.h"

namespace {

auto RawUpdateProcThreadAttribute = UpdateProcThreadAttribute;
auto RawCryptProtectData = CryptProtectData;
auto RawCryptUnprotectData = CryptUnprotectData;
auto RawGetVolumeInformationW = GetVolumeInformationW;

BOOL WINAPI FakeGetComputerName(_Out_ LPTSTR lpBuffer,
                                _Inout_ LPDWORD lpnSize) {
  return false;
}

// This function checks if the lpVolumeSerialNumber parameter is provided.
// If lpVolumeSerialNumber is not null, the function returns false. This
// behavior is implemented for portability reasons, as seen in the following
// reference:
// https://source.chromium.org/chromium/chromium/src/+/main:rlz/win/lib/machine_id_win.cc;l=41;drc=3dd5eb19b88fb0246061e21fc6098830bead0edb
//
// If lpVolumeSerialNumber is null, the function calls RawGetVolumeInformationW
// and returns its result. This is necessary because other parts of the codebase
// may require the actual volume information, such as the
// lpMaximumComponentLength parameter, as seen in the following reference:
// https://source.chromium.org/chromium/chromium/src/+/main:base/files/file_util_win.cc;drc=5b01e9f5bff328ba66e415103ca50ae940328fde;l=1071
//
// Returns:
// - FALSE if lpVolumeSerialNumber is not null.
// - The result of RawGetVolumeInformationW otherwise.
BOOL WINAPI FakeGetVolumeInformation(_In_opt_ LPCTSTR lpRootPathName,
                                     _Out_opt_ LPTSTR lpVolumeNameBuffer,
                                     _In_ DWORD nVolumeNameSize,
                                     _Out_opt_ LPDWORD lpVolumeSerialNumber,
                                     _Out_opt_ LPDWORD lpMaximumComponentLength,
                                     _Out_opt_ LPDWORD lpFileSystemFlags,
                                     _Out_opt_ LPTSTR lpFileSystemNameBuffer,
                                     _In_ DWORD nFileSystemNameSize) {
  if (lpVolumeSerialNumber != nullptr) {
    return false;
  } else {
    return RawGetVolumeInformationW(
        lpRootPathName, lpVolumeNameBuffer, nVolumeNameSize,
        lpVolumeSerialNumber, lpMaximumComponentLength, lpFileSystemFlags,
        lpFileSystemNameBuffer, nFileSystemNameSize);
  }
}

BOOL WINAPI MyUpdateProcThreadAttribute(
    __inout LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList,
    __in DWORD dwFlags,
    __in DWORD_PTR Attribute,
    __in_bcount_opt(cbSize) PVOID lpValue,
    __in SIZE_T cbSize,
    __out_bcount_opt(cbSize) PVOID lpPreviousValue,
    __in_opt PSIZE_T lpReturnSize) {
  if (Attribute == PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY &&
      cbSize >= sizeof(DWORD64)) {
    // https://source.chromium.org/chromium/chromium/src/+/main:sandbox/win/src/process_mitigations.cc;l=362;drc=4c2fec5f6699ffeefd93137d2bf8c03504c6664c
    PDWORD64 policy_value_1 = &(static_cast<PDWORD64>(lpValue))[0];
    // This DLL has nothing to do in a child process, and one that allows only
    // Microsoft's DLLs can't load it. The child still needs the import that
    // loads it into the browser, so Windows' DLL of the same name takes its
    // place: version.dll, or the lz32.dll setdll adds.
    *policy_value_1 &= ~static_cast<DWORD64>(
        PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_PREFER_SYSTEM32_MASK);
    *policy_value_1 |= static_cast<DWORD64>(
        PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_PREFER_SYSTEM32_ALWAYS_ON);
    if (config.IsWin32K()) {
      *policy_value_1 &= ~static_cast<DWORD64>(
          PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON);
    }
  }
  return RawUpdateProcThreadAttribute(lpAttributeList, dwFlags, Attribute,
                                      lpValue, cbSize, lpPreviousValue,
                                      lpReturnSize);
}

// Hands back `in` as it is, in a buffer the caller frees with `LocalFree`
// like one from DPAPI.
BOOL CopyBlob(const DATA_BLOB& in, DATA_BLOB& out) {
  auto* data = static_cast<BYTE*>(LocalAlloc(LMEM_FIXED, in.cbData));
  if (!data) {
    return FALSE;
  }
  memcpy(data, in.pbData, in.cbData);
  out.cbData = in.cbData;
  out.pbData = data;
  return TRUE;
}

BOOL WINAPI
MyCryptProtectData(_In_ DATA_BLOB* pDataIn,
                   _In_opt_ LPCWSTR szDataDescr,
                   _In_opt_ DATA_BLOB* pOptionalEntropy,
                   _Reserved_ PVOID pvReserved,
                   _In_opt_ CRYPTPROTECT_PROMPTSTRUCT* pPromptStruct,
                   _In_ DWORD dwFlags,
                   _Out_ DATA_BLOB* pDataOut) {
  return CopyBlob(*pDataIn, *pDataOut);
}

BOOL WINAPI
MyCryptUnprotectData(_In_ DATA_BLOB* pDataIn,
                     _Out_opt_ LPWSTR* ppszDataDescr,
                     _In_opt_ DATA_BLOB* pOptionalEntropy,
                     _Reserved_ PVOID pvReserved,
                     _In_opt_ CRYPTPROTECT_PROMPTSTRUCT* pPromptStruct,
                     _In_ DWORD dwFlags,
                     _Out_ DATA_BLOB* pDataOut) {
  if (RawCryptUnprotectData(pDataIn, ppszDataDescr, pOptionalEntropy,
                            pvReserved, pPromptStruct, dwFlags, pDataOut)) {
    return true;
  }
  return CopyBlob(*pDataIn, *pDataOut);
}

}  // namespace

void MakeGreen() {
  auto RawGetComputerNameW = GetComputerNameW;

  DetourTransactionBegin();
  DetourUpdateThread(GetCurrentThread());

  // kernel32.dll
  DetourAttach(&RawGetComputerNameW, FakeGetComputerName);
  DetourAttach(&RawGetVolumeInformationW, FakeGetVolumeInformation);
  DetourAttach(&RawUpdateProcThreadAttribute, MyUpdateProcThreadAttribute);

  // components/os_crypt/os_crypt_win.cc
  // crypt32.dll
  DetourAttach(&RawCryptProtectData, MyCryptProtectData);
  DetourAttach(&RawCryptUnprotectData, MyCryptUnprotectData);

  auto status = DetourTransactionCommit();
  if (status != NO_ERROR) {
    DebugLog(L"Portable hooks failed: {}", status);
  }
}
