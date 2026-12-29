#include "utils.h"

#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace {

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

}  // namespace
