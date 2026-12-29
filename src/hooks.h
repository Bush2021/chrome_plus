#ifndef CHROME_PLUS_SRC_HOOKS_H_
#define CHROME_PLUS_SRC_HOOKS_H_

#include <windows.h>

#include <initializer_list>
#include <string_view>
#include <type_traits>

// Sends the calls of a function to `replacement`, and has `original` point to
// what still calls the function itself.
struct Hook {
  // Hooks the function that `original` points to.
  template <typename Function>
  Hook(Function*& original, std::type_identity_t<Function>* replacement)
      : original(reinterpret_cast<void**>(&original)),
        replacement(reinterpret_cast<void*>(replacement)) {}

  // Hooks `name` of `module`, one of the DLLs that load on first use. The
  // address of such a function is a stub in this DLL, which only this DLL
  // calls.
  template <typename Function>
  Hook(const wchar_t* module,
       const char* name,
       Function*& original,
       std::type_identity_t<Function>* replacement)
      : Hook(original, replacement) {
    this->module = module;
    this->name = name;
  }

  const wchar_t* module = nullptr;
  const char* name = nullptr;
  void** original;
  void* replacement;
};

// Installs all of `hooks` or none. `purpose` names them in the debug log.
void InstallHooks(std::wstring_view purpose, std::initializer_list<Hook> hooks);

#endif  // CHROME_PLUS_SRC_HOOKS_H_
