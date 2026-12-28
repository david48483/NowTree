/**
 * @file
 * @brief Compares and prints MAC addresses. It does not talk to the radio.
 */
#include "MacAddress.h"

#include <cstring>

namespace nowtree {

bool MacAddress::isZero() const {
  for (uint8_t byte : bytes) {
    if (byte != 0) {
      return false;
    }
  }
  return true;
}

void MacAddress::toText(char (&text)[kMacTextBytes]) const {
  static const char kDigits[] = "0123456789ABCDEF";
  char* out = text;
  for (uint8_t byte : bytes) {
    *out++ = kDigits[byte >> 4];
    *out++ = kDigits[byte & 0x0F];
    *out++ = ':';
  }
  // The last colon is one too many. The ending zero takes its place.
  text[kMacTextBytes - 1] = '\0';
}

bool operator==(const MacAddress& a, const MacAddress& b) {
  return std::memcmp(a.bytes, b.bytes, kMacBytes) == 0;
}

bool operator!=(const MacAddress& a, const MacAddress& b) {
  return !(a == b);
}

bool operator<(const MacAddress& a, const MacAddress& b) {
  return std::memcmp(a.bytes, b.bytes, kMacBytes) < 0;
}

}  // namespace nowtree
