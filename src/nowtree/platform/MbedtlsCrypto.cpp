/**
 * @file MbedtlsCrypto.cpp
 * @brief Calls mbedTLS for the encryption and the key derivation.
 */
#include "MbedtlsCrypto.h"

#include <mbedtls/platform_util.h>
#if MBEDTLS_VERSION_MAJOR < 4
#include <mbedtls/cipher.h>
#include <mbedtls/md.h>
#endif

#include <cstring>

namespace nowtree {
namespace platform {
namespace {

#if MBEDTLS_VERSION_MAJOR < 4
/// Size of an AES-128 key as mbedTLS wants it.
constexpr unsigned int kKeyBits = 128;
#endif

/// Bytes of one SHA-256 result.
constexpr size_t kHashBytes = 32;

/// Rounds between two pauses. On a slow board they take well below a second.
constexpr uint32_t kRoundsPerPause = 250;

#if MBEDTLS_VERSION_MAJOR >= 4

/// AES-CCM with the short tag of the library.
constexpr psa_algorithm_t kCipher = PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, kTagBytes);

/**
 * @brief Gives a key to mbedTLS.
 * @param type       Kind of the key.
 * @param algorithm  What the key is for.
 * @param usage      What the key may do.
 * @param key        The bytes.
 * @param size       Number of bytes.
 * @param[out] id    Gets the number of the key.
 * @return The result of mbedTLS.
 */
psa_status_t importKey(psa_key_type_t type, psa_algorithm_t algorithm, psa_key_usage_t usage,
                       const uint8_t* key, size_t size, psa_key_id_t& id) {
  const psa_status_t status = psa_crypto_init();
  if (status != PSA_SUCCESS) {
    return status;
  }
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attributes, type);
  psa_set_key_algorithm(&attributes, algorithm);
  psa_set_key_usage_flags(&attributes, usage);
  return psa_import_key(&attributes, key, size, &id);
}

/**
 * @brief HMAC-SHA256 with one key and many messages.
 */
class Hmac {
 public:
  /**
   * @brief Prepares the key.
   * @param key   The key.
   * @param size  Number of bytes.
   */
  Hmac(const uint8_t* key, size_t size)
      : key_(PSA_KEY_ID_NULL), operation_(psa_mac_operation_init()), isGood_(false) {
    isGood_ = importKey(PSA_KEY_TYPE_HMAC, PSA_ALG_HMAC(PSA_ALG_SHA_256),
                        PSA_KEY_USAGE_SIGN_MESSAGE, key, size, key_) == PSA_SUCCESS;
  }
  ~Hmac() {
    static_cast<void>(psa_mac_abort(&operation_));
    static_cast<void>(psa_destroy_key(key_));
  }
  Hmac(const Hmac&) = delete;             ///< Not allowed: it holds a key.
  Hmac& operator=(const Hmac&) = delete;  ///< Not allowed: it holds a key.
  Hmac(Hmac&&) = delete;                  ///< Not allowed: it holds a key.
  Hmac& operator=(Hmac&&) = delete;       ///< Not allowed: it holds a key.

  /// Starts a message.
  void start() {
    isGood_ = isGood_ &&
              psa_mac_sign_setup(&operation_, key_, PSA_ALG_HMAC(PSA_ALG_SHA_256)) == PSA_SUCCESS;
  }

  /**
   * @brief Adds bytes to the message.
   * @param data  The bytes.
   * @param size  Number of bytes.
   */
  void add(const uint8_t* data, size_t size) {
    isGood_ = isGood_ && psa_mac_update(&operation_, data, size) == PSA_SUCCESS;
  }

  /**
   * @brief Ends the message.
   * @param[out] hash  Gets the result.
   */
  void finish(uint8_t (&hash)[kHashBytes]) {
    size_t size = 0;
    isGood_ = isGood_ &&
              psa_mac_sign_finish(&operation_, hash, sizeof(hash), &size) == PSA_SUCCESS &&
              size == sizeof(hash);
  }

  /**
   * @brief Tells if every step worked until now.
   * @return false after the first failure.
   */
  bool isGood() const { return isGood_; }

 private:
  psa_key_id_t key_;               ///< Number of the key.
  psa_mac_operation_t operation_;  ///< The present message.
  bool isGood_;                    ///< False after a failure.
};

#else

/**
 * @brief HMAC-SHA256 with one key and many messages.
 */
class Hmac {
 public:
  /**
   * @brief Prepares the key.
   * @param key   The key.
   * @param size  Number of bytes.
   */
  Hmac(const uint8_t* key, size_t size) : context_(), isGood_(false) {
    mbedtls_md_init(&context_);
    isGood_ = mbedtls_md_setup(&context_, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1) == 0 &&
              mbedtls_md_hmac_starts(&context_, key, size) == 0;
  }
  ~Hmac() { mbedtls_md_free(&context_); }
  Hmac(const Hmac&) = delete;             ///< Not allowed: it holds a key.
  Hmac& operator=(const Hmac&) = delete;  ///< Not allowed: it holds a key.
  Hmac(Hmac&&) = delete;                  ///< Not allowed: it holds a key.
  Hmac& operator=(Hmac&&) = delete;       ///< Not allowed: it holds a key.

  /// Starts a message.
  void start() { isGood_ = isGood_ && mbedtls_md_hmac_reset(&context_) == 0; }

  /**
   * @brief Adds bytes to the message.
   * @param data  The bytes.
   * @param size  Number of bytes.
   */
  void add(const uint8_t* data, size_t size) {
    isGood_ = isGood_ && mbedtls_md_hmac_update(&context_, data, size) == 0;
  }

  /**
   * @brief Ends the message.
   * @param[out] hash  Gets the result.
   */
  void finish(uint8_t (&hash)[kHashBytes]) {
    isGood_ = isGood_ && mbedtls_md_hmac_finish(&context_, hash) == 0;
  }

  /**
   * @brief Tells if every step worked until now.
   * @return false after the first failure.
   */
  bool isGood() const { return isGood_; }

 private:
  mbedtls_md_context_t context_;  ///< The key and the present message.
  bool isGood_;                   ///< False after a failure.
};

#endif

/**
 * @brief Calculates one block of PBKDF2, as RFC 8018 section 5.2 describes it.
 *
 * mbedTLS has a function for the whole calculation, but it cannot pause.
 *
 * @param hmac        Has the password already.
 * @param salt        The salt bytes.
 * @param saltSize    Number of salt bytes.
 * @param iterations  Number of rounds, 1 or more.
 * @param number      Number of the block. The first one is 1.
 * @param pause       Called again and again, or null.
 * @param[out] block  Gets the result, if hmac is still good.
 */
void deriveBlock(Hmac& hmac, const uint8_t* salt, size_t saltSize, uint32_t iterations,
                 uint32_t number, void (*pause)(), uint8_t (&block)[kHashBytes]) {
  const uint8_t numberBytes[4] = {static_cast<uint8_t>(number >> 24U),
                                  static_cast<uint8_t>(number >> 16U),
                                  static_cast<uint8_t>(number >> 8U), static_cast<uint8_t>(number)};
  uint8_t round[kHashBytes] = {0};
  hmac.start();
  hmac.add(salt, saltSize);
  hmac.add(numberBytes, sizeof(numberBytes));
  hmac.finish(round);
  std::memcpy(block, round, sizeof(block));
  for (uint32_t i = 1; i < iterations && hmac.isGood(); ++i) {
    hmac.start();
    hmac.add(round, sizeof(round));
    hmac.finish(round);
    for (size_t k = 0; k < sizeof(block); ++k) {
      block[k] = static_cast<uint8_t>(block[k] ^ round[k]);
    }
    if (pause != nullptr && i % kRoundsPerPause == 0) {
      pause();
    }
  }
}

#if MBEDTLS_VERSION_MAJOR < 4
/**
 * @brief Translates an mbedTLS result of the key setup.
 * @param result  Value that mbedTLS returned. It is not 0.
 * @return Error::NoMemory or Error::CryptoFailed.
 */
Error toError(int result) {
  return result == MBEDTLS_ERR_CIPHER_ALLOC_FAILED ? Error::NoMemory : Error::CryptoFailed;
}
#endif

}  // namespace

Error MbedtlsCrypto::deriveKey(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                               size_t saltSize, uint32_t iterations, uint8_t* out, size_t outSize) {
  if (iterations == 0 || outSize == 0 || outSize > UINT32_MAX) {
    return Error::CryptoFailed;
  }
  Hmac hmac(password, passwordSize);
  uint8_t block[kHashBytes] = {0};
  uint32_t number = 1;
  for (size_t done = 0; done < outSize && hmac.isGood(); done += kHashBytes) {
    deriveBlock(hmac, salt, saltSize, iterations, number, pause_, block);
    const size_t left = outSize - done;
    std::memcpy(out + done, block, left < kHashBytes ? left : kHashBytes);
    ++number;
  }
  mbedtls_platform_zeroize(block, sizeof(block));
  return hmac.isGood() ? Error::Ok : Error::CryptoFailed;
}

#if MBEDTLS_VERSION_MAJOR >= 4

MbedtlsCrypto::MbedtlsCrypto(void (*pause)())
    : keyId_(PSA_KEY_ID_NULL), hasKey_(false), pause_(pause) {}

MbedtlsCrypto::~MbedtlsCrypto() {
  clearKey();
}

Error MbedtlsCrypto::setKey(const uint8_t (&key)[kKeyBytes]) {
  clearKey();
  const psa_status_t status =
      importKey(PSA_KEY_TYPE_AES, kCipher, PSA_KEY_USAGE_ENCRYPT | PSA_KEY_USAGE_DECRYPT, key,
                sizeof(key), keyId_);
  if (status != PSA_SUCCESS) {
    return status == PSA_ERROR_INSUFFICIENT_MEMORY ? Error::NoMemory : Error::CryptoFailed;
  }
  hasKey_ = true;
  return Error::Ok;
}

void MbedtlsCrypto::clearKey() {
  static_cast<void>(psa_destroy_key(keyId_));
  keyId_ = PSA_KEY_ID_NULL;
  hasKey_ = false;
}

Error MbedtlsCrypto::encrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header,
                             size_t headerSize, uint8_t* data, size_t dataSize,
                             uint8_t (&tag)[kTagBytes]) {
  if (!hasKey_) {
    return Error::CryptoFailed;
  }
  psa_aead_operation_t operation = psa_aead_operation_init();
  size_t size = 0;
  size_t rest = 0;
  size_t tagSize = 0;
  const bool isDone =
      psa_aead_encrypt_setup(&operation, keyId_, kCipher) == PSA_SUCCESS &&
      psa_aead_set_lengths(&operation, headerSize, dataSize) == PSA_SUCCESS &&
      psa_aead_set_nonce(&operation, nonce, kNonceBytes) == PSA_SUCCESS &&
      psa_aead_update_ad(&operation, header, headerSize) == PSA_SUCCESS &&
      psa_aead_update(&operation, data, dataSize, data, dataSize, &size) == PSA_SUCCESS &&
      psa_aead_finish(&operation, data + size, dataSize - size, &rest, tag, kTagBytes, &tagSize) ==
          PSA_SUCCESS &&
      size + rest == dataSize && tagSize == kTagBytes;
  static_cast<void>(psa_aead_abort(&operation));
  return isDone ? Error::Ok : Error::CryptoFailed;
}

Error MbedtlsCrypto::decrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header,
                             size_t headerSize, uint8_t* data, size_t dataSize,
                             const uint8_t (&tag)[kTagBytes], bool& authentic) {
  authentic = false;
  if (!hasKey_) {
    return Error::CryptoFailed;
  }
  psa_aead_operation_t operation = psa_aead_operation_init();
  size_t size = 0;
  size_t rest = 0;
  psa_status_t status = psa_aead_decrypt_setup(&operation, keyId_, kCipher);
  if (status == PSA_SUCCESS) {
    status = psa_aead_set_lengths(&operation, headerSize, dataSize);
  }
  if (status == PSA_SUCCESS) {
    status = psa_aead_set_nonce(&operation, nonce, kNonceBytes);
  }
  if (status == PSA_SUCCESS) {
    status = psa_aead_update_ad(&operation, header, headerSize);
  }
  if (status == PSA_SUCCESS) {
    status = psa_aead_update(&operation, data, dataSize, data, dataSize, &size);
  }
  if (status == PSA_SUCCESS) {
    status = psa_aead_verify(&operation, data + size, dataSize - size, &rest, tag, kTagBytes);
  }
  static_cast<void>(psa_aead_abort(&operation));
  if (status != PSA_SUCCESS) {
    // The older functions of mbedTLS also leave nothing that was not checked.
    mbedtls_platform_zeroize(data, dataSize);
  }
  if (status == PSA_ERROR_INVALID_SIGNATURE) {
    return Error::Ok;
  }
  authentic = status == PSA_SUCCESS && size + rest == dataSize;
  return authentic ? Error::Ok : Error::CryptoFailed;
}

#else

MbedtlsCrypto::MbedtlsCrypto(void (*pause)()) : context_(), hasKey_(false), pause_(pause) {
  mbedtls_ccm_init(&context_);
}

MbedtlsCrypto::~MbedtlsCrypto() {
  mbedtls_ccm_free(&context_);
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

#endif

}  // namespace platform
}  // namespace nowtree
