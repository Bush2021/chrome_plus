#include "ini.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "gtest/gtest.h"

namespace {

std::wstring TempIniPath() {
  return (std::filesystem::temp_directory_path() /
          (L"chrome_plus_ini_test_" + std::to_wstring(::GetCurrentProcessId()) +
           L".ini"))
      .wstring();
}

// People's ini files were read with `GetPrivateProfileString` and
// `GetPrivateProfileInt`, so every value has to come out as from those.
TEST(IniSectionTest, ReadsValuesAsWindowsDoes) {
  const std::wstring path = TempIniPath();
  std::ofstream(std::filesystem::path(path), std::ios::binary)
      << "before=1\r\n"
         "[tabs]\r\n"
         "one=1\r\n"
         "zero=0\r\n"
         "  spaces \t =  \t 2  \t \r\n"
         "CASE=3\r\n"
         "twice=4\r\n"
         "twice=5\r\n"
         "minus=-6\r\n"
         "plus=+7\r\n"
         "empty=\r\n"
         "blank=   \r\n"
         "text=on\r\n"
         "number_then_text=8px\r\n"
         "remark=9 ; nine\r\n"
         "remark_only=;10\r\n"
         "; commented=11\r\n"
         ";commented=12\r\n"
         "hex=0x1f\r\n"
         "minus_hex=-0x1f\r\n"
         "capital_hex=0X1F\r\n"
         "octal=0o17\r\n"
         "binary=0b112\r\n"
         "leading_zero=017\r\n"
         "long=99999999999\r\n"
         "max=2147483648\r\n"
         "fraction=1.5\r\n"
         "quoted=\"13\"\r\n"
         "quoted_space_number=\" 13\"\r\n"
         "space_after_sign=- 13\r\n"
         "single_quoted='14'\r\n"
         "quoted_spaces=\"  a b  \"\r\n"
         "two_quoted=\"a\" \"b\"\r\n"
         "open_quote=\"a\r\n"
         "end_quote=a\"\r\n"
         "mixed_quotes=\"a'\r\n"
         "lone_quote=\"\r\n"
         "no_text=\"\"\r\n"
         "nested_quotes=\"'a'\"\r\n"
         "equals=a=b\r\n"
         "no equals\r\n"
         "=no key\r\n"
         "\r\n"
         "after_a_gap=15\r\n"
         "chinese=\xd6\xd0\xce\xc4\r\n"
         "[Other]\r\n"
         "other=16\r\n"
         "[tabs]\r\n"
         "in_a_second_section=17\r\n";

  for (const wchar_t* section : {L"tabs", L"TABS", L"other", L"missing"}) {
    const IniSection ini(section, path);
    for (const wchar_t* key : {L"before",
                               L"one",
                               L"ONE",
                               L"zero",
                               L"spaces",
                               L"case",
                               L"twice",
                               L"minus",
                               L"plus",
                               L"empty",
                               L"blank",
                               L"text",
                               L"number_then_text",
                               L"remark",
                               L"remark_only",
                               L"commented",
                               L"hex",
                               L"minus_hex",
                               L"capital_hex",
                               L"octal",
                               L"binary",
                               L"leading_zero",
                               L"long",
                               L"max",
                               L"fraction",
                               L"quoted",
                               L"quoted_space_number",
                               L"space_after_sign",
                               L"single_quoted",
                               L"quoted_spaces",
                               L"two_quoted",
                               L"open_quote",
                               L"end_quote",
                               L"mixed_quotes",
                               L"lone_quote",
                               L"no_text",
                               L"nested_quotes",
                               L"equals",
                               L"no equals",
                               L"after_a_gap",
                               L"chinese",
                               L"other",
                               L"in_a_second_section",
                               L"missing"}) {
      SCOPED_TRACE(std::filesystem::path(section).string() + " " +
                   std::filesystem::path(key).string());
      wchar_t value[256] = {};
      ::GetPrivateProfileStringW(section, key, L"", value, 256, path.c_str());
      EXPECT_EQ(ini.GetString(key), value);
      constexpr int kDefault = 42;
      EXPECT_EQ(ini.GetInt(key, kDefault),
                static_cast<int>(::GetPrivateProfileIntW(section, key, kDefault,
                                                         path.c_str())));
    }
  }
  std::filesystem::remove(path);
}

TEST(IniSectionTest, ReadsALongSectionToItsEnd) {
  const std::wstring path = TempIniPath();
  std::string text = "[tabs]\r\n";
  constexpr int kLines = 3000;
  for (int i = 0; i < kLines; ++i) {
    text += "a_key_that_nobody_reads" + std::to_string(i) + "=some text\r\n";
  }
  std::ofstream(std::filesystem::path(path), std::ios::binary)
      << text << "last=1\r\n";
  const IniSection ini(L"tabs", path);
  EXPECT_EQ(ini.entries().size(), size_t{kLines} + 1);
  EXPECT_TRUE(ini.GetBool(L"last", false));
  std::filesystem::remove(path);
}

}  // namespace
