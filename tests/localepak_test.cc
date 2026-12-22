#include "localepak.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"

namespace {

using Bytes = std::vector<uint8_t>;

constexpr std::string_view kLicense =
    R"(Made possible by <a href="$1">Chromium</a> and <a href="$2">others</a>)";
constexpr std::string_view kHtml = "<div>line</div>";

template <typename T>
void Append(Bytes& bytes, T value) {
  const auto* data = reinterpret_cast<const uint8_t*>(&value);
  bytes.insert(bytes.end(), data, data + sizeof(value));
}

// A pak with `texts` as resources 100, 101 and so on, and resource 200 as
// another name for the last one.
Bytes MakePak(const std::vector<std::string_view>& texts) {
  Bytes pak;
  Append<uint32_t>(pak, 5);
  Append<uint32_t>(pak, 1);
  Append(pak, static_cast<uint16_t>(texts.size()));
  Append<uint16_t>(pak, 1);
  auto offset = static_cast<uint32_t>(pak.size() + 6 * (texts.size() + 1) + 4);
  uint16_t id = 100;
  for (std::string_view text : texts) {
    Append(pak, id++);
    Append(pak, offset);
    offset += static_cast<uint32_t>(text.size());
  }
  Append<uint16_t>(pak, 0);
  Append(pak, offset);
  Append<uint16_t>(pak, 200);
  Append(pak, static_cast<uint16_t>(texts.size() - 1));
  for (std::string_view text : texts) {
    pak.insert(pak.end(), text.begin(), text.end());
  }
  return pak;
}

TEST(AddToLicenseTextTest, KeepsTheOtherTexts) {
  EXPECT_EQ(AddToLicenseText(MakePak({"before", kLicense, "", "after"}), kHtml),
            MakePak({"before", std::string(kHtml) + std::string(kLicense), "",
                     "after"}));
}

TEST(AddToLicenseTextTest, LeavesAPakWithoutTheText) {
  EXPECT_TRUE(AddToLicenseText(MakePak({"before", "Chromium", "after"}), kHtml)
                  .empty());
}

// A language with grammatical genders has a pak without texts for each.
TEST(AddToLicenseTextTest, LeavesAnEmptyPak) {
  Bytes pak;
  Append<uint32_t>(pak, 5);
  Append<uint32_t>(pak, 1);
  Append<uint32_t>(pak, 0);
  Append<uint16_t>(pak, 0);
  Append<uint32_t>(pak, 18);
  EXPECT_TRUE(AddToLicenseText(pak, kHtml).empty());
}

TEST(AddToLicenseTextTest, LeavesABrokenPak) {
  const Bytes pak = MakePak({"before", kLicense});
  EXPECT_TRUE(AddToLicenseText({}, kHtml).empty());
  // Ends in the header, in the index and in the text.
  for (size_t size : {size_t{4}, size_t{20}, pak.size() - 1}) {
    EXPECT_TRUE(AddToLicenseText(std::span(pak).first(size), kHtml).empty());
  }
  Bytes other_version = pak;
  other_version[0] = 6;
  EXPECT_TRUE(AddToLicenseText(other_version, kHtml).empty());
}

}  // namespace
