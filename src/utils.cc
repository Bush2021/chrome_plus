#include "utils.h"

#include <windows.h>

#include <cstring>
#include <filesystem>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

std::wstring GetExePath() {
  // With long paths enabled the path can pass MAX_PATH, up to the 32767
  // characters of the `\\?\` form.
  constexpr DWORD kMaxLength = 32768;
  for (DWORD size = 512; size <= kMaxLength; size *= 2) {
    std::wstring path(size, L'\0');
    const DWORD length = ::GetModuleFileNameW(nullptr, path.data(), size);
    if (length == 0) {
      return L"";
    }
    if (length < size) {
      path.resize(length);
      return path;
    }
  }
  return L"";
}

const std::wstring& GetAppDir() {
  static std::wstring app_dir =
      std::filesystem::path(GetExePath()).parent_path().wstring();
  return app_dir;
}

std::wstring_view TrimSpaces(std::wstring_view text) {
  const auto begin = text.find_first_not_of(L" \t");
  return begin == std::wstring_view::npos
             ? std::wstring_view()
             : text.substr(begin, text.find_last_not_of(L" \t") - begin + 1);
}

std::vector<std::wstring> StringSplit(std::wstring_view str,
                                      const wchar_t delim,
                                      std::wstring_view enclosure) {
  std::vector<std::wstring> result;
  auto parts = std::views::split(str, delim);
  for (const auto& part : parts) {
    std::wstring_view part_sv(part);
    if (!enclosure.empty()) {
      part_sv = TrimSpaces(part_sv);
      if (!part_sv.empty() && part_sv.front() == enclosure.front()) {
        part_sv.remove_prefix(1);
      }
      if (!part_sv.empty() && part_sv.back() == enclosure.back()) {
        part_sv.remove_suffix(1);
      }
    }
    result.emplace_back(part_sv);
  }
  return result;
}

bool ReplaceStringInPlace(std::wstring& subject,
                          std::wstring_view search,
                          std::wstring_view replace) {
  bool find = false;
  size_t pos = 0;
  while ((pos = subject.find(search, pos)) != std::wstring::npos) {
    subject.replace(pos, search.length(), replace);
    pos += replace.length();
    find = true;
  }
  return find;
}

std::wstring GetAbsolutePath(const std::wstring& path) {
  const DWORD size = ::GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
  if (size == 0) {
    return path;
  }
  std::wstring buffer(size, L'\0');
  const DWORD length =
      ::GetFullPathNameW(path.c_str(), size, buffer.data(), nullptr);
  if (length == 0 || length >= size) {
    return path;
  }
  buffer.resize(length);
  return buffer;
}

std::wstring ExpandEnvironmentPath(const std::wstring& path) {
  std::vector<wchar_t> buffer(MAX_PATH);
  size_t ExpandedLength = ::ExpandEnvironmentStrings(
      path.c_str(), &buffer[0], static_cast<DWORD>(buffer.size()));
  if (ExpandedLength > buffer.size()) {
    buffer.resize(ExpandedLength);
    ExpandedLength = ::ExpandEnvironmentStrings(
        path.c_str(), &buffer[0], static_cast<DWORD>(buffer.size()));
  }
  return std::wstring(&buffer[0], 0, ExpandedLength);
}

// `GetFileVersionInfoW` would go through this DLL's own forwarding exports,
// so read the resource directly. `VS_FIXEDFILEINFO` is DWORD-aligned inside
// it and starts with a fixed signature.
// https://learn.microsoft.com/en-us/windows/win32/menurc/vs-versioninfo
std::wstring GetModuleVersion(HMODULE module) {
  if (!module) {
    return L"";
  }
  const HRSRC resource =
      ::FindResourceW(module, MAKEINTRESOURCEW(VS_VERSION_INFO), RT_VERSION);
  if (!resource) {
    return L"";
  }
  const DWORD size = ::SizeofResource(module, resource);
  const HGLOBAL loaded = ::LoadResource(module, resource);
  const auto* data =
      loaded ? static_cast<const BYTE*>(::LockResource(loaded)) : nullptr;
  if (!data) {
    return L"";
  }
  for (DWORD offset = 0; offset + sizeof(VS_FIXEDFILEINFO) <= size;
       offset += sizeof(DWORD)) {
    VS_FIXEDFILEINFO info;
    memcpy(&info, data + offset, sizeof(info));
    if (info.dwSignature != VS_FFI_SIGNATURE) {
      continue;
    }
    if (info.dwFileVersionMS == 0 && info.dwFileVersionLS == 0) {
      return L"";
    }
    return std::to_wstring(HIWORD(info.dwFileVersionMS)) + L"." +
           std::to_wstring(LOWORD(info.dwFileVersionMS)) + L"." +
           std::to_wstring(HIWORD(info.dwFileVersionLS)) + L"." +
           std::to_wstring(LOWORD(info.dwFileVersionLS));
  }
  return L"";
}
