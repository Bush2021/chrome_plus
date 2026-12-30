#include "utils.h"

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace {

TEST(ParseNumberTest, ReadsOnlyWholeNumbers) {
  EXPECT_EQ(ParseNumber(L"0"), 0);
  EXPECT_EQ(ParseNumber(L"34030"), 34030);
  for (const wchar_t* text : {L"", L"-1", L" 1", L"1a", L"0x10", L"\uFF11",
                              L"4294967297", L"99999999999999999999"}) {
    EXPECT_EQ(ParseNumber(text), std::nullopt) << text;
  }
}

TEST(StringSplitTest, KeepsEmptyParts) {
  EXPECT_EQ(StringSplit(L"", L';'), std::vector<std::wstring>());
  EXPECT_EQ(StringSplit(L"a", L';'), std::vector<std::wstring>({L"a"}));
  EXPECT_EQ(StringSplit(L";a;;b;", L';'),
            std::vector<std::wstring>({L"", L"a", L"", L"b", L""}));
}

TEST(StringSplitTest, TrimsSpacesAndOnePairOfTheEnclosure) {
  EXPECT_EQ(StringSplit(L" \"New Tab\" ,\"\"a\"\",b, ", L',', L"\""),
            std::vector<std::wstring>({L"New Tab", L"\"a\"", L"b", L""}));
}

TEST(ExpandEnvironmentPathTest, ReturnsJustTheExpandedText) {
  EXPECT_EQ(ExpandEnvironmentPath(L""), L"");
  EXPECT_EQ(ExpandEnvironmentPath(L"C:\\a b"), L"C:\\a b");
  const std::wstring value(1000, L'x');
  ::SetEnvironmentVariableW(L"CHROME_PLUS_TEST_VALUE", value.c_str());
  EXPECT_EQ(ExpandEnvironmentPath(L"%CHROME_PLUS_TEST_VALUE%\\Data"),
            value + L"\\Data");
  ::SetEnvironmentVariableW(L"CHROME_PLUS_TEST_VALUE", nullptr);
}

}  // namespace
