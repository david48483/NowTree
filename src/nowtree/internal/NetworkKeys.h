/**
 * @file NetworkKeys.h
 * @brief Makes the network id and the encryption key from the name and password.
 *
 * It also saves the result, because making it is slow. It does not encrypt
 * messages, see FrameSecurity.h for that.
 */
#pragma once

#include <cstdint>

#include "../Error.h"
#include "../Interfaces.h"

namespace nowtree {
namespace internal {

/**
 * @brief PBKDF2 rounds for the network key.
 *
 * All nodes must use the same number, or they get different keys. A change
 * needs a new kProtocolVersion. More rounds make it slower to guess a password
 * and also make the first start slower.
 */
constexpr uint32_t kKeyIterations = 10000;

/// Name of the saved keys in IStorage.
constexpr char kKeysStorageKey[] = "netkeys";

/**
 * @brief The values that make a node part of a network.
 *
 * Never log this structure. Call wipe() when it is not needed any more.
 */
struct NetworkKeys {
  uint32_t networkId;      ///< Readable id at the start of every message.
  uint8_t key[kKeyBytes];  ///< Secret key of the network.

  /// Overwrites the values with zeros.
  void wipe();
};

/**
 * @brief Makes the keys. This is slow and does not use the storage.
 * @param crypto        Does the calculation.
 * @param name          Network name, with an ending zero. It is the salt.
 * @param password      Network password, with an ending zero.
 * @param[out] keys     Filled only when the result is Ok.
 * @return Error::Ok               The keys are ready.
 * @return Error::InvalidArgument  The name or the password is null or empty, or the
 *                                 name has more than 32 bytes.
 * @return Error::CryptoFailed     The calculation failed.
 */
Error deriveNetworkKeys(ICrypto& crypto, const char* name, const char* password, NetworkKeys& keys);

/**
 * @brief Loads the saved keys, or makes and saves them.
 *
 * Saved keys are used only if they were made from the same name and password.
 * A storage problem is not an error here. Then the keys are made again at the
 * next start, which only takes longer.
 *
 * @param crypto     Does the calculation.
 * @param storage    Holds the saved keys.
 * @param name       Network name, with an ending zero.
 * @param password   Network password, with an ending zero.
 * @param[out] keys  Filled only when the result is Ok.
 * @return Error::Ok               The keys are ready.
 * @return Error::InvalidArgument  The name or the password is null or empty, or the
 *                                 name has more than 32 bytes.
 * @return Error::CryptoFailed     The calculation failed.
 */
Error loadNetworkKeys(ICrypto& crypto, IStorage& storage, const char* name, const char* password,
                      NetworkKeys& keys);

}  // namespace internal
}  // namespace nowtree
