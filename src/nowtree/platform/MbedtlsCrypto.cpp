/**
 * @file MbedtlsCrypto.cpp
 * @brief Calls mbedTLS for the encryption and the key derivation.
 */
#include "MbedtlsCrypto.h"

#include <mbedtls/cipher.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/version.h>

namespace nowtree {
namespace platform {
namespace {

/// Size of an AES-128 key as mbedTLS wants it.
constexpr unsigned int kKeyBits = 128;

/**
 * @brief Translates an mbedTLS result of the key setup.
 * @param result  Value that mbedTLS returned. It is not 0.
 * @return Error::NoMemory or Error::CryptoFailed.
 */
Error toError(int result) {
  return result == MBEDTLS_ERR_CIPHER_ALLOC_FAILED ? Error::NoMemory : Error::CryptoFailed;
}

}  // namespace

MbedtlsCrypto::MbedtlsCrypto() : context_(), hasKey_(false) {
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
#if MBEDTLS_VERSION_NUMBER >= 0x03030000
  const int result =
      mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, password, passwordSize, salt, saltSize,
                                    iterations, static_cast<uint32_t>(outSize), out);
#else
  // Older versions need a prepared hash context.
  mbedtls_md_context_t hash;
  mbedtls_md_init(&hash);
  int result = mbedtls_md_setup(&hash, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1);
  if (result == 0) {
    result = mbedtls_pkcs5_pbkdf2_hmac(&hash, password, passwordSize, salt, saltSize, iterations,
                                       static_cast<uint32_t>(outSize), out);
  }
  mbedtls_md_free(&hash);
#endif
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
