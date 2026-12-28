/**
 * @file
 * @brief Implements the fast replacement for the encryption.
 */
#include "SimCrypto.h"

namespace nowtree {
namespace sim {

namespace {

/** First value of the FNV-1a hash. */
const uint64_t kHashStart = 14695981039346656037ULL;
/** Factor of the FNV-1a hash. */
const uint64_t kHashFactor = 1099511628211ULL;

/**
 * @brief Adds bytes to an FNV-1a hash.
 * @param hash  The hash so far.
 * @param data  The bytes.
 * @param size  Number of bytes.
 * @return The new hash.
 */
uint64_t addToHash(uint64_t hash, const uint8_t* data, size_t size) {
  for (size_t i = 0; i < size; ++i) {
    hash = (hash ^ data[i]) * kHashFactor;
  }
  return hash;
}

/**
 * @brief Spreads the last bytes over the whole hash.
 * @param hash  The hash.
 * @return The final value.
 */
uint64_t finishHash(uint64_t hash) {
  hash = (hash ^ (hash >> 33)) * 0xFF51AFD7ED558CCDULL;
  return hash ^ (hash >> 33);
}

}  // namespace

Error SimCrypto::deriveKey(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                           size_t saltSize, uint32_t iterations, uint8_t* out, size_t outSize) {
  static_cast<void>(iterations);
  uint64_t hash = addToHash(kHashStart, password, passwordSize);
  hash = addToHash(hash, salt, saltSize);
  for (size_t i = 0; i < outSize; ++i) {
    hash = finishHash(hash + i + 1);
    out[i] = static_cast<uint8_t>(hash);
  }
  return Error::Ok;
}

Error SimCrypto::setKey(const uint8_t (&key)[kKeyBytes]) {
  key_ = addToHash(kHashStart, key, sizeof(key));
  hasKey_ = true;
  return Error::Ok;
}

uint64_t SimCrypto::makeTag(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header,
                            size_t headerSize, const uint8_t* data, size_t dataSize) const {
  uint64_t hash = addToHash(key_, nonce, sizeof(nonce));
  hash = addToHash(hash, header, headerSize);
  return finishHash(addToHash(hash, data, dataSize));
}

void SimCrypto::mixData(const uint8_t (&nonce)[kNonceBytes], uint8_t* data, size_t dataSize) const {
  const uint64_t stream = finishHash(addToHash(key_, nonce, sizeof(nonce)));
  for (size_t i = 0; i < dataSize; ++i) {
    data[i] = static_cast<uint8_t>(data[i] ^ (stream >> (8 * (i % 8))));
  }
}

Error SimCrypto::encrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header,
                         size_t headerSize, uint8_t* data, size_t dataSize,
                         uint8_t (&tag)[kTagBytes]) {
  if (!hasKey_) {
    return Error::CryptoFailed;
  }
  const uint64_t value = makeTag(nonce, header, headerSize, data, dataSize);
  mixData(nonce, data, dataSize);
  for (size_t i = 0; i < kTagBytes; ++i) {
    tag[i] = static_cast<uint8_t>(value >> (8 * i));
  }
  return Error::Ok;
}

Error SimCrypto::decrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header,
                         size_t headerSize, uint8_t* data, size_t dataSize,
                         const uint8_t (&tag)[kTagBytes], bool& authentic) {
  authentic = false;
  if (!hasKey_) {
    return Error::CryptoFailed;
  }
  mixData(nonce, data, dataSize);
  const uint64_t value = makeTag(nonce, header, headerSize, data, dataSize);
  authentic = true;
  for (size_t i = 0; i < kTagBytes; ++i) {
    authentic = authentic && tag[i] == static_cast<uint8_t>(value >> (8 * i));
  }
  return Error::Ok;
}

}  // namespace sim
}  // namespace nowtree
