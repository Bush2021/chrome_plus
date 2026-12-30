#include "keycombo.h"

#include <windows.h>

#include <algorithm>
#include <optional>
#include <ostream>
#include <vector>

#include "gtest/gtest.h"

void PrintTo(const KeyCombo& combo, std::ostream* out) {
  *out << "vk " << combo.vk << ", modifiers " << combo.modifiers;
}

bool operator==(const KeyCombo& a, const KeyCombo& b) {
  return a.vk == b.vk && a.modifiers == b.modifiers;
}

namespace {

std::vector<HKL> LoadedKeyboardLayouts() {
  std::vector<HKL> layouts(::GetKeyboardLayoutList(0, nullptr));
  ::GetKeyboardLayoutList(static_cast<int>(layouts.size()), layouts.data());
  return layouts;
}

// Gives this thread the keyboard layout `id` until it goes out of scope.
class ScopedKeyboardLayout {
 public:
  explicit ScopedKeyboardLayout(const wchar_t* id)
      : layout_(::LoadKeyboardLayoutW(id, KLF_NOTELLSHELL)) {
    ::ActivateKeyboardLayout(layout_, 0);
  }
  ScopedKeyboardLayout(const ScopedKeyboardLayout&) = delete;
  ScopedKeyboardLayout& operator=(const ScopedKeyboardLayout&) = delete;
  ~ScopedKeyboardLayout() {
    ::ActivateKeyboardLayout(previous_, 0);
    if (!std::ranges::contains(loaded_before_, layout_)) {
      ::UnloadKeyboardLayout(layout_);
    }
  }

  bool IsActive() const { return layout_ && ::GetKeyboardLayout(0) == layout_; }

 private:
  const HKL previous_ = ::GetKeyboardLayout(0);
  const std::vector<HKL> loaded_before_ = LoadedKeyboardLayouts();
  const HKL layout_;
};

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

// Regression: the code of any letter was taken for a key, which it is only from
// A to Z.
TEST(ParseKeyComboTest, FindsOtherLettersOnTheKeyboard) {
  {
    const ScopedKeyboardLayout german(L"00000407");
    ASSERT_TRUE(german.IsActive());
    EXPECT_EQ(ParseKeyCombo(L"Ctrl+ü"), (KeyCombo{VK_OEM_1, MOD_CONTROL}));
    EXPECT_EQ(ParseKeyCombo(L"Ctrl+Ü"), (KeyCombo{VK_OEM_1, MOD_CONTROL}));
    EXPECT_EQ(ParseKeyCombo(L"Ctrl+z"), (KeyCombo{'Z', MOD_CONTROL}));
  }
  {
    const ScopedKeyboardLayout polish(L"00000415");
    ASSERT_TRUE(polish.IsActive());
    EXPECT_EQ(ParseKeyCombo(L"Ctrl+ą"), std::nullopt);
  }
  const ScopedKeyboardLayout us(L"00000409");
  ASSERT_TRUE(us.IsActive());
  EXPECT_EQ(ParseKeyCombo(L"Ctrl+ü"), std::nullopt);
  EXPECT_EQ(ParseKeyCombo(L"Ctrl+ф"), std::nullopt);
}

TEST(ParseKeyComboTest, RefusesWhatIsNoKey) {
  EXPECT_EQ(ParseKeyCombo(L"Ctrll+B"), std::nullopt);
  EXPECT_EQ(ParseKeyCombo(L"F25"), std::nullopt);
  EXPECT_EQ(ParseKeyCombo(L"Ctrl+Shift"), std::nullopt);
  EXPECT_EQ(ParseKeyCombo(L""), std::nullopt);
}

}  // namespace
