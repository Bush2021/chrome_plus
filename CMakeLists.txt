cmake_minimum_required(VERSION 3.29)

set(
  CMAKE_MSVC_RUNTIME_LIBRARY
  "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
set(CMAKE_C_FLAGS_MINSIZEREL "/O1 /Ob2 /DNDEBUG")
set(CMAKE_CXX_FLAGS_MINSIZEREL "/O1 /Ob2 /DNDEBUG")

project(chrome_plus LANGUAGES C CXX RC)

if(NOT WIN32)
  message(FATAL_ERROR "Chrome++ Next only supports Windows.")
endif()

if(NOT MSVC)
  message(
    FATAL_ERROR
    "Chrome++ Next requires an MSVC-compatible compiler frontend."
  )
endif()

# CMake picks ThinLTO, which leaves the DLL about 8% larger.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  set(CMAKE_CXX_COMPILE_OPTIONS_IPO -flto=full)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_VS_PLATFORM_NAME)
  string(TOLOWER "${CMAKE_VS_PLATFORM_NAME}" CHROME_PLUS_ARCH)
  if(CHROME_PLUS_ARCH STREQUAL "win32")
    set(CHROME_PLUS_ARCH x86)
  endif()
else()
  set(CHROME_PLUS_ARCH "" CACHE STRING "Target architecture")
  set_property(CACHE CHROME_PLUS_ARCH PROPERTY STRINGS x86 x64 arm64)
endif()

if(NOT CHROME_PLUS_ARCH MATCHES "^(x86|x64|arm64)$")
  message(FATAL_ERROR "CHROME_PLUS_ARCH must be x86, x64, or arm64.")
endif()

set(
  CHROME_PLUS_BUILD_VERSION
  ""
  CACHE STRING
  "Override the embedded build version"
)
set(
  CHROME_PLUS_EFFECTIVE_BUILD_VERSION
  "${CHROME_PLUS_BUILD_VERSION}"
)

if(NOT CHROME_PLUS_EFFECTIVE_BUILD_VERSION)
  find_package(Git QUIET)
  if(Git_FOUND AND EXISTS "${CMAKE_SOURCE_DIR}/.git")
    execute_process(
      COMMAND
        "${GIT_EXECUTABLE}" -C "${CMAKE_SOURCE_DIR}"
        rev-parse --short=7 HEAD
      RESULT_VARIABLE CHROME_PLUS_GIT_RESULT
      OUTPUT_VARIABLE CHROME_PLUS_GIT_COMMIT
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
    )
    if(CHROME_PLUS_GIT_RESULT EQUAL 0)
      set(
        CHROME_PLUS_EFFECTIVE_BUILD_VERSION
        "alpha-${CHROME_PLUS_GIT_COMMIT}"
      )
    endif()
  endif()
endif()

if(CHROME_PLUS_EFFECTIVE_BUILD_VERSION)
  if(
    NOT "${CHROME_PLUS_EFFECTIVE_BUILD_VERSION}"
      MATCHES "^[0-9A-Za-z][0-9A-Za-z.-]*$"
  )
    message(
      FATAL_ERROR
      "Invalid build version: "
      "${CHROME_PLUS_EFFECTIVE_BUILD_VERSION}"
    )
  endif()
endif()

add_compile_definitions(
  UNICODE
  _UNICODE
  $<$<CONFIG:Debug>:_DEBUG>
)

add_compile_options(
  $<$<COMPILE_LANGUAGE:C,CXX>:/W3>
  $<$<COMPILE_LANGUAGE:C,CXX>:/source-charset:utf-8>
  $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release,RelWithDebInfo,MinSizeRel>>:/EHs-c->
  $<$<COMPILE_LANGUAGE:CXX>:/GR->
  $<$<AND:$<COMPILE_LANG_AND_ID:CXX,Clang>,$<CONFIG:MinSizeRel>>:/clang:-Oz>
)

add_library(detours STATIC
  detours/src/detours.cpp
  detours/src/disasm.cpp
  detours/src/image.cpp
  detours/src/modules.cpp
)

target_include_directories(detours PUBLIC detours/src)
target_compile_options(detours PRIVATE
  $<$<COMPILE_LANG_AND_ID:CXX,Clang>:-Wno-unknown-pragmas>
  $<$<COMPILE_LANG_AND_ID:CXX,Clang>:-Wno-reorder-ctor>
  $<$<COMPILE_LANG_AND_ID:CXX,Clang>:-Wno-unused-local-typedef>
)

if(CHROME_PLUS_ARCH STREQUAL "x86")
  target_compile_definitions(detours PRIVATE _X86_)
  target_sources(detours PRIVATE detours/src/disolx86.cpp)
elseif(CHROME_PLUS_ARCH STREQUAL "x64")
  target_compile_definitions(detours PRIVATE _AMD64_)
  target_sources(detours PRIVATE detours/src/disolx64.cpp)
else()
  target_compile_definitions(detours PRIVATE _ARM64_)
  target_sources(detours PRIVATE detours/src/disolarm64.cpp)
endif()

add_library(chrome_plus SHARED
  src/aboutpage.cc
  src/appid.cc
  src/chrome++.cc
  src/chrome++.rc
  src/chromewindow.cc
  src/command_line.cc
  src/config.cc
  src/crt.cc
  src/debuglog.cc
  src/delayload.cc
  src/diagnostics.cc
  src/exports.cc
  src/gesture.cc
  src/gesturevisual.cc
  src/exports.def
  src/green.cc
  src/hooks.cc
  src/hotkey.cc
  src/hovertab.cc
  src/ini.cc
  src/inputhook.cc
  src/keycombo.cc
  src/keymapping.cc
  src/localepak.cc
  src/mousegesture.cc
  src/policies.cc
  src/portable.cc
  src/postkey.cc
  src/superdrag.cc
  src/tabbookmark.cc
  src/tabstrip.cc
  src/trailsmooth.cc
  src/uia_bookmark.cc
  src/uia_log.cc
  src/uia_omnibox.cc
  src/uia_session.cc
  src/uia_tabs.cc
  src/uia_tree.cc
  src/update.cc
  src/upgradenotification.cc
  src/userdatadir.cc
  src/utils.cc
)

if(CHROME_PLUS_EFFECTIVE_BUILD_VERSION)
  set(
    CHROME_PLUS_VERSION_DEFINITIONS
    "RELEASE_VER_STR=\"${CHROME_PLUS_EFFECTIVE_BUILD_VERSION}\""
  )
  if(
    "${CHROME_PLUS_EFFECTIVE_BUILD_VERSION}"
      MATCHES
      "^([0-9]+)[.]([0-9]+)[.]([0-9]+)(-[0-9A-Za-z][0-9A-Za-z.-]*)?$"
  )
    list(
      APPEND
      CHROME_PLUS_VERSION_DEFINITIONS
      "RELEASE_VER_MAIN=${CMAKE_MATCH_1}"
      "RELEASE_VER_SUB=${CMAKE_MATCH_2}"
      "RELEASE_VER_FIX=${CMAKE_MATCH_3}"
    )
  endif()
  target_compile_definitions(
    chrome_plus PRIVATE ${CHROME_PLUS_VERSION_DEFINITIONS}
  )
  message(
    STATUS
    "Chrome++ build version: "
    "${CHROME_PLUS_EFFECTIVE_BUILD_VERSION}"
  )
endif()

target_link_libraries(chrome_plus PRIVATE
  onecore
  ole32
  uuid
  propsys
  gdiplus
  detours
)

target_link_options(chrome_plus PRIVATE
  LINKER:/DYNAMICBASE
  LINKER:/MANIFEST:NO
)

# chrome.exe itself takes only a few system DLLs. These load when they are first
# used, so the launcher and Chrome's crash handler go without them. A hook names
# the DLL of a function in one of them (`Hook` in src/hooks.h).
foreach(dll advapi32 crypt32 gdiplus ole32 oleaut32 shell32 user32)
  target_link_options(chrome_plus PRIVATE LINKER:/DELAYLOAD:${dll}.dll)
endforeach()

# The Hybrid CRT: the Universal CRT comes from Windows 10, and only the rest of
# the runtime, which Windows lacks, is linked in.
# https://github.com/microsoft/WindowsAppSDK/blob/main/docs/Coding-Guidelines/HybridCRT.md
target_link_options(chrome_plus PRIVATE
  $<$<NOT:$<CONFIG:Debug>>:LINKER:/NODEFAULTLIB:libucrt.lib>
  $<$<NOT:$<CONFIG:Debug>>:LINKER:/DEFAULTLIB:ucrt.lib>
)
# Drops the STL's SSE and AVX2 searches, about 20 KB that only long inputs gain
# from.
target_compile_definitions(chrome_plus PRIVATE _USE_STD_VECTOR_ALGORITHMS=0)
# The STL then calls the functions in src/crt.cc instead of throwing.
target_compile_definitions(chrome_plus PRIVATE _HAS_EXCEPTIONS=0)

set_target_properties(chrome_plus PROPERTIES OUTPUT_NAME version)

set_property(
  TARGET detours chrome_plus
  PROPERTY INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL TRUE
)

# `build test` builds and runs the tests; other builds leave them out.
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
add_subdirectory(googletest EXCLUDE_FROM_ALL)
# GoogleTest sets its own flags, which conflict with this project's.
set_property(TARGET gtest gtest_main PROPERTY COMPILE_OPTIONS "")

add_executable(chrome_plus_tests EXCLUDE_FROM_ALL
  src/command_line.cc
  src/gesture.cc
  src/ini.cc
  src/keycombo.cc
  src/localepak.cc
  src/tabstrip.cc
  src/trailsmooth.cc
  src/utils.cc
  tests/appid_test.cc
  tests/command_line_test.cc
  tests/gesture_test.cc
  tests/ini_test.cc
  tests/trailsmooth_test.cc
  tests/keycombo_test.cc
  tests/localepak_test.cc
  tests/tabstrip_test.cc
  tests/utils_test.cc
)
target_include_directories(chrome_plus_tests PRIVATE src)
target_link_libraries(chrome_plus_tests PRIVATE
  gtest_main
  shell32
)

# What the tests that start Chrome share.
add_library(chrome_plus_test_support STATIC EXCLUDE_FROM_ALL
  src/command_line.cc
  tests/support/chrome_test.cc
  tests/support/devtools.cc
  tests/support/test_chrome.cc
)
target_include_directories(chrome_plus_test_support PUBLIC src tests/support)
target_link_libraries(chrome_plus_test_support PUBLIC
  gtest_main
  shell32
  winhttp
)

add_executable(chrome_plus_browser_tests EXCLUDE_FROM_ALL
  tests/browser/about_page_browsertest.cc
  tests/browser/launcher_browsertest.cc
  tests/browser/portable_browsertest.cc
  tests/browser/update_browsertest.cc
)
target_link_libraries(chrome_plus_browser_tests PRIVATE
  chrome_plus_test_support
  crypt32
  detours
  ole32
)

add_executable(chrome_plus_interactive_tests EXCLUDE_FROM_ALL
  tests/interactive/chrome_ui.cc
  tests/interactive/idm_interactivetest.cc
  tests/interactive/interactive_test.cc
  tests/interactive/keys_interactivetest.cc
  tests/interactive/mousegesture_interactivetest.cc
  tests/interactive/superdrag_interactivetest.cc
  tests/interactive/open_in_new_tab_interactivetest.cc
  tests/interactive/page_interactivetest.cc
  tests/interactive/policies_interactivetest.cc
  tests/interactive/programs_interactivetest.cc
  tests/interactive/tabs_interactivetest.cc
  tests/interactive/window_interactivetest.cc
)
target_link_libraries(chrome_plus_interactive_tests PRIVATE
  chrome_plus_test_support
  dwmapi
  ole32
  oleaut32
  ws2_32
)

# Both install what a release ships: the version.dll built beside them and
# chrome++.ini.
foreach(tests chrome_plus_browser_tests chrome_plus_interactive_tests)
  add_dependencies(${tests} chrome_plus)
  add_custom_command(TARGET ${tests} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${CMAKE_SOURCE_DIR}/src/chrome++.ini" "$<TARGET_FILE_DIR:${tests}>"
  )
endforeach()
