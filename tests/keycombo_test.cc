#include "keycombo.h"

#include <windows.h>

#include <optional>
#include <ostream>

#include "gtest/gtest.h"

void PrintTo(const KeyCombo& combo, std::ostream* out) {
  *out << "vk " << combo.vk << ", modifiers " << combo.modifiers;
}

bool operator==(const KeyCombo& a, const KeyCombo& b) {
  return a.vk == b.vk && a.modifiers == b.modifiers;
}

namespace {

TEST(ParseKeyComboTest, ReadsModifiersInAnyCase) {
  EXPECT_EQ(ParseKeyCombo(L"ctrl+SHIFT+Alt+Win+a"),
            (KeyCombo{'A', MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_WIN}));
  EXPECT_EQ(ParseKeyCombo(L"Control+1"), (KeyCombo{'1', MOD_CONTROL}));
}

TEST(ParseKeyComboTest, ReadsNamedKeys) {
  EXPECT_EQ(ParseKeyCombo(L"F1"), (KeyCombo{VK_F1}));
  EXPECT_EQ(ParseKeyCombo(L"f24"), (KeyCombo{VK_F24}));
  EXPECT_EQ(ParseKeyCombo(L"PgUp"), (KeyCombo{VK_PRIOR}));
  EXPECT_EQ(ParseKeyCombo(L"Alt+→"), (KeyCombo{VK_RIGHT, MOD_ALT}));
}

TEST(ParseKeyComboTest, IgnoresSpacesAroundKeys) {
  EXPECT_EQ(ParseKeyCombo(L" Ctrl + Shift + B "),
            (KeyCombo{'B', MOD_CONTROL | MOD_SHIFT}));
}

TEST(ParseKeyComboTest, RefusesWhatIsNoKey) {
  EXPECT_EQ(ParseKeyCombo(L"Ctrll+B"), std::nullopt);
  EXPECT_EQ(ParseKeyCombo(L"F25"), std::nullopt);
  EXPECT_EQ(ParseKeyCombo(L"Ctrl+Shift"), std::nullopt);
  EXPECT_EQ(ParseKeyCombo(L""), std::nullopt);
}

}  // namespace
