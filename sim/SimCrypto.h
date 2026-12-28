/**
 * @file
 * @brief A fast replacement for the real encryption, for large simulations.
 *
 * It is NOT secure. It only behaves like the real one: a wrong key, a changed
 * byte or a wrong nonce gives a wrong tag. Tests of the security use the real
 * encryption.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "nowtree/Interfaces.h"

namespace nowtree {
namespace sim {

/** @brief Mixes bytes instead of encrypting them. */
class SimCrypto : public ICrypto {
 public:
  /** @brief Creates an object without a key. */
  SimCrypto() : key_(0), hasKey_(false) {}

  Error deriveKey(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                  size_t saltSize, uint32_t iterations, uint8_t* out, size_t outSize) override;
  Error setKey(const uint8_t (&key)[kKeyBytes]) override;
  void clearKey() override { hasKey_ = false; }
  Error encrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header, size_t headerSize,
                uint8_t* data, size_t dataSize, uint8_t (&tag)[kTagBytes]) override;
  Error decrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header, size_t headerSize,
                uint8_t* data, size_t dataSize, const uint8_t (&tag)[kTagBytes],
                bool& authentic) override;

 private:
  /**
   * @brief Calculates the tag of a message.
   * @param nonce       The nonce.
   * @param header      The readable bytes.
   * @param headerSize  Number of header bytes.
   * @param data        The content, before it is mixed.
   * @param dataSize    Number of content bytes.
   * @return The tag as a number.
   */
  uint64_t makeTag(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header, size_t headerSize,
                   const uint8_t* data, size_t dataSize) const;

  /**
   * @brief Makes the content unreadable, or readable again.
   * @param nonce     The nonce.
   * @param data      The content. It is changed in place.
   * @param dataSize  Number of content bytes.
   */
  void mixData(const uint8_t (&nonce)[kNonceBytes], uint8_t* data, size_t dataSize) const;

  uint64_t key_; /**< The key, as one number. */
  bool hasKey_;  /**< true after setKey(). */
};

}  // namespace sim
}  // namespace nowtree
