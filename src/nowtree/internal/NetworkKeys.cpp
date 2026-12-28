/**
 * @file NetworkKeys.cpp
 * @brief Key derivation and the saved copy of the keys.
 *
 * The derivation is part of the protocol. See docs/PROTOCOL.md, section "Keys".
 */
#include "NetworkKeys.h"

#include <cstddef>
#include <cstring>

#include "ByteIo.h"

namespace nowtree {
namespace internal {
namespace {

/// Bytes of the derived output that become the network id.
constexpr size_t kNetworkIdBytes = 4;
/// Size of the value that tells if saved keys fit the name and password.
constexpr size_t kFingerprintBytes = 16;
/// Layout number of the saved keys. Another number means: make them again.
constexpr uint8_t kRecordVersion = 1;
/// Size of the saved keys: version, fingerprint, network id and key.
constexpr size_t kRecordBytes = 1 + kFingerprintBytes + kNetworkIdBytes + kKeyBytes;
/// PBKDF2 rounds for the fingerprint. Fewer rounds would let a thief of the
/// board test passwords much faster than with the key itself.
constexpr uint32_t kFingerprintIterations = 1000;
/// Longest network name in bytes. NodeConfig and RootConfig have the same limit.
constexpr size_t kMaxNameBytes = 32;

/**
 * @brief Overwrites secret bytes.
 *
 * The compiler may remove a normal memset() of memory that is not read again.
 * It must keep volatile writes.
 *
 * @param data  Bytes to overwrite.
 * @param size  Number of bytes.
 */
void wipeBytes(uint8_t* data, size_t size) {
  volatile uint8_t* bytes = data;
  for (size_t i = 0; i < size; ++i) {
    bytes[i] = 0;
  }
}

/**
 * @brief Tells if a text has at least one character.
 * @param text  Text with an ending zero, or null.
 * @return true if it is usable.
 */
bool hasText(const char* text) {
  return text != nullptr && text[0] != '\0';
}

/**
 * @brief Runs PBKDF2 with the password.
 * @param crypto      Does the calculation.
 * @param password    Password with an ending zero.
 * @param salt        The salt bytes.
 * @param saltSize    Number of salt bytes.
 * @param iterations  Number of rounds.
 * @param[out] out    Gets the result.
 * @param outSize     Number of bytes to make.
 * @return Error::Ok or Error::CryptoFailed.
 */
Error derive(ICrypto& crypto, const char* password, const uint8_t* salt, size_t saltSize,
             uint32_t iterations, uint8_t* out, size_t outSize) {
  return crypto.deriveKey(reinterpret_cast<const uint8_t*>(password), std::strlen(password), salt,
                          saltSize, iterations, out, outSize);
}

/**
 * @brief Makes a value that changes when the name or the password changes.
 * @param crypto            Does the calculation.
 * @param name              Network name.
 * @param password          Network password.
 * @param[out] fingerprint  Gets the value.
 * @return Error::Ok or Error::CryptoFailed.
 */
Error makeFingerprint(ICrypto& crypto, const char* name, const char* password,
                      uint8_t (&fingerprint)[kFingerprintBytes]) {
  // The label keeps this salt different from the salt of the key.
  static const char kLabel[] = "NowTree saved keys:";
  uint8_t salt[sizeof(kLabel) - 1 + kMaxNameBytes] = {0};
  ByteWriter writer(salt, sizeof(salt));
  writer.bytes(kLabel, sizeof(kLabel) - 1);
  writer.bytes(name, std::strlen(name));
  if (!writer.ok()) {
    return Error::InvalidArgument;
  }
  return derive(crypto, password, salt, writer.size(), kFingerprintIterations, fingerprint,
                sizeof(fingerprint));
}

/**
 * @brief Reads the saved keys, if they fit.
 * @param storage      Holds the saved keys.
 * @param fingerprint  Value of the wanted name and password.
 * @param[out] keys    Filled only when the result is true.
 * @return true if the saved keys can be used.
 */
bool readSaved(IStorage& storage, const uint8_t (&fingerprint)[kFingerprintBytes],
               NetworkKeys& keys) {
  uint8_t record[kRecordBytes] = {0};
  size_t size = 0;
  bool usable = storage.read(kKeysStorageKey, record, sizeof(record), size) == Error::Ok &&
                size == sizeof(record);
  if (usable) {
    ByteReader reader(record, sizeof(record));
    usable = reader.u8() == kRecordVersion &&
             std::memcmp(reader.take(kFingerprintBytes), fingerprint, kFingerprintBytes) == 0;
    if (usable) {
      keys.networkId = reader.u32();
      std::memcpy(keys.key, reader.take(kKeyBytes), kKeyBytes);
    }
  }
  wipeBytes(record, sizeof(record));
  return usable;
}

/**
 * @brief Saves the keys for the next start.
 * @param storage      Where to save.
 * @param fingerprint  Value of the name and password of the keys.
 * @param keys         The keys.
 */
void save(IStorage& storage, const uint8_t (&fingerprint)[kFingerprintBytes],
          const NetworkKeys& keys) {
  uint8_t record[kRecordBytes] = {0};
  ByteWriter writer(record, sizeof(record));
  writer.u8(kRecordVersion);
  writer.bytes(fingerprint, sizeof(fingerprint));
  writer.u32(keys.networkId);
  writer.bytes(keys.key, sizeof(keys.key));
  // The saved copy only saves time. Without it, the next start is slower.
  static_cast<void>(storage.write(kKeysStorageKey, record, writer.size()));
  wipeBytes(record, sizeof(record));
}

}  // namespace

void NetworkKeys::wipe() {
  networkId = 0;
  wipeBytes(key, sizeof(key));
}

Error deriveNetworkKeys(ICrypto& crypto, const char* name, const char* password,
                        NetworkKeys& keys) {
  if (!hasText(name) || !hasText(password)) {
    return Error::InvalidArgument;
  }
  uint8_t raw[kNetworkIdBytes + kKeyBytes] = {0};
  const Error error = derive(crypto, password, reinterpret_cast<const uint8_t*>(name),
                             std::strlen(name), kKeyIterations, raw, sizeof(raw));
  if (error == Error::Ok) {
    ByteReader reader(raw, sizeof(raw));
    keys.networkId = reader.u32();
    std::memcpy(keys.key, reader.take(kKeyBytes), kKeyBytes);
  }
  wipeBytes(raw, sizeof(raw));
  return error;
}

Error loadNetworkKeys(ICrypto& crypto, IStorage& storage, const char* name, const char* password,
                      NetworkKeys& keys) {
  if (!hasText(name) || !hasText(password)) {
    return Error::InvalidArgument;
  }
  uint8_t fingerprint[kFingerprintBytes] = {0};
  Error error = makeFingerprint(crypto, name, password, fingerprint);
  if (error != Error::Ok) {
    return error;
  }
  if (readSaved(storage, fingerprint, keys)) {
    return Error::Ok;
  }
  error = deriveNetworkKeys(crypto, name, password, keys);
  if (error == Error::Ok) {
    save(storage, fingerprint, keys);
  }
  return error;
}

}  // namespace internal
}  // namespace nowtree
