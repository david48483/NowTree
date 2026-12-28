/**
 * @file
 * @brief The 6 byte address that identifies a node.
 *
 * This file only holds and prints addresses. It does not read the address of
 * the board, see IRadio::address() for that.
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace nowtree {

/// Number of bytes in a MAC address.
constexpr size_t kMacBytes = 6;

/// Buffer size for MacAddress::toText(), with the ending zero.
constexpr size_t kMacTextBytes = 18;

/**
 * @brief A MAC address. The library uses it as the id of a node.
 *
 * It is a plain value. You can copy it, compare it, and use it as a map key.
 *
 * Example:
 * @code
 * const nowtree::MacAddress kitchen = {{0x24, 0x6F, 0x28, 0x01, 0x02, 0x03}};
 * if (event.from == kitchen) {
 *   char text[nowtree::kMacTextBytes];
 *   event.from.toText(text);
 *   Serial.println(text);  // 24:6F:28:01:02:03
 * }
 * @endcode
 */
struct MacAddress {
  /// The bytes, in the order in which people write them.
  uint8_t bytes[kMacBytes];

  /**
   * @brief Tells if all bytes are zero. This means "no node".
   * @return true if all bytes are zero.
   */
  bool isZero() const;

  /**
   * @brief Writes the address as text, like 24:6F:28:01:02:03.
   * @param[out] text  Gets 17 characters and an ending zero.
   */
  void toText(char (&text)[kMacTextBytes]) const;
};

/**
 * @brief Compares two addresses.
 * @param a  The first address.
 * @param b  The second address.
 * @return true if all bytes are equal.
 */
bool operator==(const MacAddress& a, const MacAddress& b);

/**
 * @brief Compares two addresses.
 * @param a  The first address.
 * @param b  The second address.
 * @return true if at least one byte is different.
 */
bool operator!=(const MacAddress& a, const MacAddress& b);

/**
 * @brief Orders two addresses. The first different byte decides.
 * @param a  The first address.
 * @param b  The second address.
 * @return true if a is lower than b.
 */
bool operator<(const MacAddress& a, const MacAddress& b);

}  // namespace nowtree
