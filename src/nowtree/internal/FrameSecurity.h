/**
 * @file FrameSecurity.h
 * @brief Signs, encrypts, checks and decrypts whole messages.
 *
 * This file decides which bytes are encrypted and which bytes are only signed.
 * The encryption itself is behind ICrypto. It does not stop repeated messages,
 * see ReplayGuard.h for that.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Error.h"
#include "../Interfaces.h"
#include "Codec.h"

namespace nowtree {
namespace internal {

/**
 * @brief Protects messages with the network key.
 *
 * The header stays readable and the content is encrypted. The signature covers
 * every byte except the ttl, because each hop changes the ttl.
 */
class FrameSecurity {
 public:
  /**
   * @brief Connects to the encryption.
   * @param crypto  Must hold the network key and live longer than this object.
   */
  explicit FrameSecurity(ICrypto& crypto) : crypto_(crypto) {}

  /**
   * @brief Encrypts a message in place and writes its signature.
   *
   * The origin and the counter of the message make the nonce. Two different
   * messages with the same origin and counter would break the encryption. Take
   * every counter from MessageCounter::next(), and seal each message once.
   *
   * @param[in,out] frame  Message from an encode function.
   * @param size           Size of the message in bytes, with the signature.
   * @return Error::Ok               The message is ready to send.
   * @return Error::InvalidArgument  The bytes are not a message of this version.
   * @return Error::CryptoFailed     Encryption failed. Do not send the message.
   */
  Error seal(uint8_t* frame, size_t size);

  /**
   * @brief Checks the signature of a message and decrypts a copy of it.
   *
   * The received bytes do not change. A node that passes the message on sends
   * them again as they are.
   *
   * @param frame           Received message.
   * @param size            Size of the message in bytes.
   * @param info            Result of inspect() for the same message.
   * @param[out] plain      Gets the whole message with readable content. Its
   *                        content is all zeros if the message is not authentic.
   * @param plainCapacity   Size of plain in bytes.
   * @param[out] authentic  Gets true only if a member of the network signed
   *                        exactly this message.
   * @return Error::Ok               The signature was checked. Look at authentic.
   * @return Error::InvalidArgument  info does not fit the message, or plain is
   *                                 too small.
   * @return Error::CryptoFailed     Decryption failed. Do not use plain.
   */
  Error open(const uint8_t* frame, size_t size, const FrameInfo& info, uint8_t* plain,
             size_t plainCapacity, bool& authentic);

 private:
  ICrypto& crypto_;  ///< Holds the network key.
};

}  // namespace internal
}  // namespace nowtree
