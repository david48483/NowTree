/**
 * @file MbedtlsCrypto.cpp
 * @brief Calls mbedTLS for the encryption and the key derivation.
 */
#include "MbedtlsCrypto.h"

#include <mbedtls/cipher.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>

#include <cstring>

namespace nowtree {
namespace platform {
namespace {

/// Size of an AES-128 key as mbedTLS wants it.
constexpr unsigned int kKeyBits = 128;

/// Bytes of one SHA-256 result.
constexpr size_t kHashBytes = 32;

/// Rounds between two pauses. On a slow board they take well below a second.
constexpr uint32_t kRoundsPerPause = 250;

/**
 * @brief Calculates one block of PBKDF2, as RFC 8018 section 5.2 describes it.
 *
 * mbedTLS has a function for the whole calculation, but it cannot pause.
 *
 * @param hash        HMAC-SHA256 context that has the password already.
 * @param salt        The salt bytes.
 * @param saltSize    Number of salt bytes.
 * @param iterations  Number of rounds, 1 or more.
 * @param number      Number of the block. The first one is 1.
 * @param pause       Called again and again, or null.
 * @param[out] block  Gets the result.
 * @return 0, or the error of mbedTLS.
 */
int deriveBlock(mbedtls_md_context_t& hash, const uint8_t* salt, size_t saltSize,
                uint32_t iterations, uint32_t number, void (*pause)(),
                uint8_t (&block)[kHashBytes]) {
  const uint8_t numberBytes[4] = {static_cast<uint8_t>(number >> 24U),
                                  static_cast<uint8_t>(number >> 16U),
                                  static_cast<uint8_t>(number >> 8U), static_cast<uint8_t>(number)};
  uint8_t round[kHashBytes] = {0};
  int result = mbedtls_md_hmac_reset(&hash);
  result = result != 0 ? result : mbedtls_md_hmac_update(&hash, salt, saltSize);
  result = result != 0 ? result : mbedtls_md_hmac_update(&hash, numberBytes, sizeof(numberBytes));
  result = result != 0 ? result : mbedtls_md_hmac_finish(&hash, round);
  std::memcpy(block, round, sizeof(block));
  for (uint32_t i = 1; i < iterations && result == 0; ++i) {
    result = mbedtls_md_hmac_reset(&hash);
    result = result != 0 ? result : mbedtls_md_hmac_update(&hash, round, sizeof(round));
    result = result != 0 ? result : mbedtls_md_hmac_finish(&hash, round);
    for (size_t k = 0; k < sizeof(block); ++k) {
      block[k] = static_cast<uint8_t>(block[k] ^ round[k]);
    }
    if (pause != nullptr && i % kRoundsPerPause == 0) {
      pause();
    }
  }
  return result;
}

/**
 * @brief Translates an mbedTLS result of the key setup.
 * @param result  Value that mbedTLS returned. It is not 0.
 * @return Error::NoMemory or Error::CryptoFailed.
 */
Error toError(int result) {
  return result == MBEDTLS_ERR_CIPHER_ALLOC_FAILED ? Error::NoMemory : Error::CryptoFailed;
}

}  // namespace

MbedtlsCrypto::MbedtlsCrypto(void (*pause)()) : context_(), hasKey_(false), pause_(pause) {
  mbedtls_ccm_init(&context_);
}

MbedtlsCrypto::~MbedtlsCrypto() {
  mbedtls_ccm_free(&context_);
}

Error MbedtlsCrypto::deriveKey(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                               size_t saltSize, uint32_t iterations, uint8_t* out, size_t outSize) {
  if (iterations == 0 || outSize == 0 || outSize > UINT32_MAX) {
    return Error::CryptoFailed;
  }
  mbedtls_md_context_t hash;
  mbedtls_md_init(&hash);
  int result = mbedtls_md_setup(&hash, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1);
  if (result == 0) {
    result = mbedtls_md_hmac_starts(&hash, password, passwordSize);
  }
  uint8_t block[kHashBytes] = {0};
  uint32_t number = 1;
  for (size_t done = 0; done < outSize && result == 0; done += kHashBytes) {
    result = deriveBlock(hash, salt, saltSize, iterations, number, pause_, block);
    const size_t left = outSize - done;
    std::memcpy(out + done, block, left < kHashBytes ? left : kHashBytes);
    ++number;
  }
  mbedtls_platform_zeroize(block, sizeof(block));
  mbedtls_md_free(&hash);
  return result == 0 ? Error::Ok : Error::CryptoFailed;
}

Error MbedtlsCrypto::setKey(const uint8_t (&key)[kKeyBytes]) {
  clearKey();
  const int result = mbedtls_ccm_setkey(&context_, MBEDTLS_CIPHER_ID_AES, key, kKeyBits);
  if (result != 0) {
    clearKey();
    return toError(result);
  }
  hasKey_ = true;
  return Error::Ok;
}

void MbedtlsCrypto::clearKey() {
  mbedtls_ccm_free(&context_);
  mbedtls_ccm_init(&context_);
  hasKey_ = false;
}

Error MbedtlsCrypto::encrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header,
                             size_t headerSize, uint8_t* data, size_t dataSize,
                             uint8_t (&tag)[kTagBytes]) {
  if (!hasKey_) {
    return Error::CryptoFailed;
  }
  const int result = mbedtls_ccm_encrypt_and_tag(&context_, dataSize, nonce, kNonceBytes, header,
                                                 headerSize, data, data, tag, kTagBytes);
  return result == 0 ? Error::Ok : Error::CryptoFailed;
}

Error MbedtlsCrypto::decrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header,
                             size_t headerSize, uint8_t* data, size_t dataSize,
                             const uint8_t (&tag)[kTagBytes], bool& authentic) {
  authentic = false;
  if (!hasKey_) {
    return Error::CryptoFailed;
  }
  const int result = mbedtls_ccm_auth_decrypt(&context_, dataSize, nonce, kNonceBytes, header,
                                              headerSize, data, data, tag, kTagBytes);
  if (result == MBEDTLS_ERR_CCM_AUTH_FAILED) {
    return Error::Ok;
  }
  authentic = result == 0;
  return authentic ? Error::Ok : Error::CryptoFailed;
}

}  // namespace platform
}  // namespace nowtree
