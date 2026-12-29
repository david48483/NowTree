/**
 * @file MbedtlsCrypto.h
 * @brief The default encryption of the library, made with mbedTLS.
 *
 * It uses only mbedTLS and no board headers, so the same code runs on the
 * boards and in the tests on a computer. It works with mbedTLS 2.28, 3.x and 4.x.
 * Version 4 comes with ESP-IDF 6, and has only the functions of the PSA standard.
 */
#pragma once

#include <mbedtls/version.h>
#if MBEDTLS_VERSION_MAJOR >= 4
#include <psa/crypto.h>
#else
#include <mbedtls/ccm.h>
#endif

#include <cstddef>
#include <cstdint>

#include "../Interfaces.h"

namespace nowtree {
namespace platform {

/**
 * @brief ICrypto with AES-128-CCM and PBKDF2 from mbedTLS.
 */
class MbedtlsCrypto : public ICrypto {
 public:
  /**
   * @brief Creates the object without a key.
   * @param pause  Called again and again during deriveKey(), or null. On a board
   *               it lets other tasks run, because the calculation is long.
   */
  explicit MbedtlsCrypto(void (*pause)() = nullptr);
  ~MbedtlsCrypto() override;
  MbedtlsCrypto(const MbedtlsCrypto&) = delete;             ///< Not allowed: it holds a key.
  MbedtlsCrypto& operator=(const MbedtlsCrypto&) = delete;  ///< Not allowed: it holds a key.
  MbedtlsCrypto(MbedtlsCrypto&&) = delete;                  ///< Not allowed: it holds a key.
  MbedtlsCrypto& operator=(MbedtlsCrypto&&) = delete;       ///< Not allowed: it holds a key.

  Error deriveKey(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                  size_t saltSize, uint32_t iterations, uint8_t* out, size_t outSize) override;
  Error setKey(const uint8_t (&key)[kKeyBytes]) override;
  void clearKey() override;
  Error encrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header, size_t headerSize,
                uint8_t* data, size_t dataSize, uint8_t (&tag)[kTagBytes]) override;
  Error decrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header, size_t headerSize,
                uint8_t* data, size_t dataSize, const uint8_t (&tag)[kTagBytes],
                bool& authentic) override;

 private:
#if MBEDTLS_VERSION_MAJOR >= 4
  psa_key_id_t keyId_;  ///< Number of the prepared key.
#else
  mbedtls_ccm_context context_;  ///< Holds the prepared key.
#endif
  bool hasKey_;      ///< True after setKey() succeeded.
  void (*pause_)();  ///< Called during deriveKey(), or null.
};

}  // namespace platform
}  // namespace nowtree
