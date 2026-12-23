#ifndef CHROME_PLUS_SRC_HOOKS_H_
#define CHROME_PLUS_SRC_HOOKS_H_

#include <windows.h>

#include <initializer_list>
#include <string_view>
#include <type_traits>

// Sends the calls of the function `original` points to to `replacement`, and
// has `original` point to what still calls the function itself.
struct Hook {
  template <typename Function>
  Hook(Function*& original, std::type_identity_t<Function>* replacement)
      : original(reinterpret_cast<void**>(&original)),
        replacement(reinterpret_cast<void*>(replacement)) {}

  void** original;
  void* replacement;
};

// Installs all of `hooks` or none. `purpose` names them in the debug log.
void InstallHooks(std::wstring_view purpose, std::initializer_list<Hook> hooks);

#endif  // CHROME_PLUS_SRC_HOOKS_H_
