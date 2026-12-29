// What the C++ runtime calls when it is out of memory or a container is
// misused. The runtime's own versions throw, which links in about 20 KB of
// exception handling although nothing here catches. These end the process at
// the same places, so that a crash dump shows where.

#include <windows.h>

#include <cstdlib>
#include <functional>
#include <xutility>

void* operator new(size_t size) {
  void* const memory = std::malloc(size ? size : 1);
  if (!memory) {
    __fastfail(FAST_FAIL_FATAL_APP_EXIT);
  }
  return memory;
}

void operator delete(void* memory) noexcept {
  std::free(memory);
}

void operator delete(void* memory, size_t) noexcept {
  std::free(memory);
}

namespace std {

[[noreturn]] void _Xlength_error(const char*) {
  __fastfail(FAST_FAIL_FATAL_APP_EXIT);
}

[[noreturn]] void _Xout_of_range(const char*) {
  __fastfail(FAST_FAIL_FATAL_APP_EXIT);
}

[[noreturn]] void _Xbad_function_call() {
  __fastfail(FAST_FAIL_FATAL_APP_EXIT);
}

}  // namespace std
