#ifndef CHROME_PLUS_SRC_LOCALEPAK_H_
#define CHROME_PLUS_SRC_LOCALEPAK_H_

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// Returns `pak`, one of Chrome's locale paks, with `html` in front of the
// license text of the about page, or nothing when it has no such text.
// Format:
// https://chromium.googlesource.com/chromium/src/+/main/ui/base/resource/data_pack.cc
std::vector<uint8_t> AddToLicenseText(std::span<const uint8_t> pak,
                                      std::string_view html);

#endif  // CHROME_PLUS_SRC_LOCALEPAK_H_
