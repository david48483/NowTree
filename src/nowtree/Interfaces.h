/**
 * @file
 * @brief The parts of the library that you can replace.
 *
 * The core of the library does not know the hardware. It uses the interfaces in
 * this file. The library has a ready class for each one, so most programs never
 * need this file. Write your own class to use another radio, to save data in
 * another place, or to test without a board.
 *
 * This file only describes the interfaces. It does not contain hardware code.
 *
 * An object that you give to the library must stay alive until end() returns.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "Error.h"
#include "MacAddress.h"

namespace nowtree {

/// Size of the encryption key, in bytes. The library uses AES-128.
constexpr size_t kKeyBytes = 16;

/// Size of the nonce, in bytes. A nonce is a number that is used only once.
constexpr size_t kNonceBytes = 12;

/// Size of the tag at the end of each message, in bytes.
/// The tag proves that the message was not changed.
constexpr size_t kTagBytes = 8;

/// The longest key name that IStorage must accept, without the ending zero.
constexpr size_t kMaxStorageKeyLength = 15;

/// Value for a sending power in dBm: use the most that the country allows.
constexpr int8_t kMaxTxPower = 127;

/**
 * @brief How important a log message is.
 */
enum class LogLevel : uint8_t {
  /// Something failed, and the library cannot fix it alone.
  Error,
  /// Something is wrong, but the library continues to work.
  Warning,
  /// A normal change, for example a new parent.
  Info,
  /// Details that help to find a problem in the library.
  Debug,
};

/**
 * @brief Gives the name of a log level.
 * @param level  The level to describe.
 * @return A short text in English. It is never null and stays valid forever.
 * @note Safe to call from any task.
 */
const char* toString(LogLevel level);

/**
 * @brief Receives the log messages of the library.
 *
 * The library never prints anything by itself. Without a logger it is silent.
 * Passwords and keys are never sent to the logger.
 *
 * Example:
 * @code
 * class SerialLogger : public nowtree::ILogger {
 *  public:
 *   void log(nowtree::LogLevel level, const char* message) override {
 *     Serial.printf("[%s] %s\n", nowtree::toString(level), message);
 *   }
 * };
 * @endcode
 */
class ILogger {
 public:
  virtual ~ILogger() = default;

  /**
   * @brief Handles one log message.
   *
   * The library calls this from more than one task. Return fast, because the
   * network waits until this function returns.
   *
   * @param level    How important the message is.
   * @param message  Text in English, without a line end. It is valid only until
   *                 this function returns.
   */
  virtual void log(LogLevel level, const char* message) = 0;
};

/**
 * @brief Tells the time.
 *
 * Example:
 * @code
 * class TestClock : public nowtree::IClock {
 *  public:
 *   uint64_t nowMs() const override { return timeMs; }
 *   uint64_t timeMs = 0;
 * };
 * @endcode
 */
class IClock {
 public:
  virtual ~IClock() = default;

  /**
   * @brief Gives the time since the clock started.
   *
   * The time never goes back. It has 64 bits, so it does not start again from
   * zero after 49 days. The library calls this from more than one task.
   *
   * @return Time in milliseconds.
   */
  virtual uint64_t nowMs() const = 0;
};

/**
 * @brief Makes random numbers.
 *
 * The library uses them to spread messages over time. They are not used as keys.
 *
 * Example:
 * @code
 * class TestRandom : public nowtree::IRandom {
 *  public:
 *   uint32_t next() override { return state_ = state_ * 1664525u + 1013904223u; }
 *
 *  private:
 *   uint32_t state_ = 1;
 * };
 * @endcode
 */
class IRandom {
 public:
  virtual ~IRandom() = default;

  /**
   * @brief Gives the next random number.
   *
   * Two boards that start together must get different numbers. If not, they
   * send at the same moment and disturb each other. One board must also get
   * different numbers after each restart. The message counter of a new device
   * starts at such a number.
   *
   * @return A number from 0 to 0xFFFFFFFF. Each value has the same chance.
   */
  virtual uint32_t next() = 0;
};

/**
 * @brief Saves small pieces of data that stay after a restart.
 *
 * The library saves the network key and the message counter here. Both must be
 * kept private. The counter must never go back, because the same counter value
 * must not be used twice with the same key. So a class that loses data without
 * an error makes the network less secure.
 *
 * The library does not call one storage object from two tasks at the same time.
 *
 * Example:
 * @code
 * nowtree::Error error = storage.write("counter", &value, sizeof(value));
 * @endcode
 */
class IStorage {
 public:
  virtual ~IStorage() = default;

  /**
   * @brief Reads one value.
   *
   * A key that does not exist is not an error. Then the result is Error::Ok and
   * size is 0. This is different from a read that failed.
   *
   * @param key        Name of the value, from 1 to kMaxStorageKeyLength characters.
   * @param[out] data  Gets the bytes of the value.
   * @param capacity   Number of bytes that fit in data.
   * @param[out] size  Gets the number of bytes in the value, or 0 if the key does
   *                   not exist. If the call fails, it gets 0.
   * @return Error::Ok               The value was read, or the key does not exist.
   * @return Error::PayloadTooLarge  The value does not fit in data.
   * @return Error::StorageFailed    The value may exist, but it could not be read.
   */
  virtual Error read(const char* key, void* data, size_t capacity, size_t& size) = 0;

  /**
   * @brief Saves one value. It replaces the old value of the same key.
   *
   * Return Error::Ok only when the value is safe, even if the power goes off
   * right after. If the power goes off during the call, a later read must give
   * the old value or the new value, and never a mix.
   *
   * @param key   Name of the value, from 1 to kMaxStorageKeyLength characters.
   * @param data  The bytes to save.
   * @param size  Number of bytes, 1 or more.
   * @return Error::Ok             The value is saved.
   * @return Error::StorageFailed  The value was not saved.
   */
  virtual Error write(const char* key, const void* data, size_t size) = 0;

  /**
   * @brief Deletes one value.
   * @param key  Name of the value, from 1 to kMaxStorageKeyLength characters.
   * @return Error::Ok             The key does not exist any more, or never existed.
   * @return Error::StorageFailed  The value could not be deleted.
   */
  virtual Error remove(const char* key) = 0;
};

/**
 * @brief Encrypts messages and makes the network key.
 *
 * The object holds one key. This way the key is prepared one time in begin(),
 * and not again for each message.
 *
 * The library does not call one object from two tasks at the same time.
 *
 * Example:
 * @code
 * crypto.setKey(key);
 * crypto.encrypt(nonce, header, headerSize, data, dataSize, tag);
 * @endcode
 */
class ICrypto {
 public:
  virtual ~ICrypto() = default;

  /**
   * @brief Makes key bytes from a password, with PBKDF2-HMAC-SHA256.
   *
   * This is slow on purpose, so that guessing a password is slow too.
   *
   * @param password      The password bytes.
   * @param passwordSize  Number of password bytes.
   * @param salt          The salt bytes.
   * @param saltSize      Number of salt bytes.
   * @param iterations    Number of rounds, 1 or more.
   * @param[out] out      Gets the key bytes.
   * @param outSize       Number of bytes to make, 1 or more.
   * @return Error::Ok            The bytes are ready.
   * @return Error::CryptoFailed  The bytes could not be made. Do not use out.
   */
  virtual Error deriveKey(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                          size_t saltSize, uint32_t iterations, uint8_t* out, size_t outSize) = 0;

  /**
   * @brief Sets the key for encrypt() and decrypt(). It replaces the old key.
   *
   * All memory that encrypt() and decrypt() need is taken here.
   *
   * @param key  The key. The object keeps its own copy.
   * @return Error::Ok            The key is ready.
   * @return Error::NoMemory      There is not enough free memory.
   * @return Error::CryptoFailed  The key could not be set.
   */
  virtual Error setKey(const uint8_t (&key)[kKeyBytes]) = 0;

  /**
   * @brief Deletes the key from memory and frees what setKey() took.
   *
   * It is safe to call this when no key is set.
   */
  virtual void clearKey() = 0;

  /**
   * @brief Encrypts data in place and makes the tag, with AES-128-CCM.
   *
   * @param nonce       Must be different for each message with the same key.
   * @param header      Bytes that stay readable, but are protected by the tag.
   *                    Can be null if headerSize is 0.
   * @param headerSize  Number of header bytes.
   * @param[in,out] data  The bytes to encrypt. The result replaces them.
   *                      Can be null if dataSize is 0.
   * @param dataSize    Number of data bytes. The result has the same size.
   * @param[out] tag    Gets the tag.
   * @return Error::Ok            The data is encrypted.
   * @return Error::CryptoFailed  It failed, or no key is set. Do not send the data.
   */
  virtual Error encrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header,
                        size_t headerSize, uint8_t* data, size_t dataSize,
                        uint8_t (&tag)[kTagBytes]) = 0;

  /**
   * @brief Checks the tag and decrypts data in place, with AES-128-CCM.
   *
   * @param nonce       The nonce that was used to encrypt.
   * @param header      The readable bytes that the tag protects.
   *                    Can be null if headerSize is 0.
   * @param headerSize  Number of header bytes.
   * @param[in,out] data  The bytes to decrypt. The result replaces them.
   *                      Can be null if dataSize is 0.
   * @param dataSize    Number of data bytes.
   * @param tag         The tag that came with the message.
   * @param[out] authentic  Gets true only if the tag is correct. If it is false,
   *                        the message is fake or damaged. Do not use the data.
   * @return Error::Ok            The tag was checked. Look at authentic.
   * @return Error::CryptoFailed  It failed, or no key is set. Do not use the data.
   */
  virtual Error decrypt(const uint8_t (&nonce)[kNonceBytes], const uint8_t* header,
                        size_t headerSize, uint8_t* data, size_t dataSize,
                        const uint8_t (&tag)[kTagBytes], bool& authentic) = 0;
};

/**
 * @brief Settings that the library gives to the radio in IRadio::begin().
 */
struct RadioSettings {
  /// The network id. The radio drops every frame that does not start with these
  /// 4 bytes, lowest byte first. This way, messages of other networks do not
  /// wake up the library.
  uint32_t networkId = 0;
  /// The first channel, from 1 to 13. The library picks one that the country allows.
  uint8_t channel = 1;
  /// Two letters of the country, or "01" for the rules that are safe everywhere.
  char countryCode[3] = {'0', '1', '\0'};
  /// Highest sending power in dBm, or kMaxTxPower for the most that is allowed.
  int8_t txPowerDbm = kMaxTxPower;
  /// The largest frame that the radio must send and receive, in bytes.
  size_t maxFrameBytes = 0;
};

/**
 * @brief One frame that the radio received.
 */
struct RadioFrame {
  /// The board that sent this frame. It can be a node that only passes it on.
  MacAddress from;
  /// true if the frame was sent to every board, false if only to this one.
  bool broadcast;
  /// The bytes of the frame. Valid only until onFrame() returns.
  const uint8_t* data;
  /// Number of bytes in data.
  size_t size;
  /// Signal strength in dBm. A value closer to 0 is stronger.
  int8_t rssi;
  /// The channel on which the frame arrived, from 1 to 13.
  uint8_t channel;
};

/**
 * @brief Gets the events of a radio. The library implements this interface.
 *
 * A radio calls these functions from any task, but not from an interrupt. They
 * only put the event in a queue, so they return fast.
 *
 * Example:
 * @code
 * void MyRadio::frameArrived(const nowtree::RadioFrame& frame) {
 *   listener_->onFrame(frame);
 * }
 * @endcode
 */
class IRadioListener {
 public:
  virtual ~IRadioListener() = default;

  /**
   * @brief Tells that a frame arrived.
   * @param frame  The frame. The listener copies what it needs.
   */
  virtual void onFrame(const RadioFrame& frame) = 0;

  /**
   * @brief Tells that the last IRadio::send() is finished.
   *
   * The radio calls this exactly one time for each send() that returned
   * Error::Ok. After it, the library can send the next frame.
   *
   * @param delivered  For a frame to one board: true if that board confirmed
   * it. For a broadcast: true if the frame was sent. Nobody confirms a broadcast.
   */
  virtual void onSendDone(bool delivered) = 0;
};

/**
 * @brief Sends and receives frames.
 *
 * A radio moves bytes to boards in its range. It does not know the tree, the
 * encryption or the content of a frame.
 *
 * The library calls a radio from one task only.
 *
 * Example:
 * @code
 * MyRadio radio;
 * config.platform.radio = &radio;
 * node.begin(config);
 * @endcode
 */
class IRadio {
 public:
  virtual ~IRadio() = default;

  /**
   * @brief Starts the radio.
   *
   * @param settings  How to start. The radio copies what it needs.
   * @param listener  Gets the events until end() returns.
   * @return Error::Ok            The radio is ready to send and receive.
   * @return Error::NoMemory      There is not enough free memory.
   * @return Error::NotSupported  The radio cannot use one of the settings, for
   *                              example frames of this size.
   * @return Error::RadioFailed   The radio did not start.
   */
  virtual Error begin(const RadioSettings& settings, IRadioListener& listener) = 0;

  /**
   * @brief Stops the radio and frees what begin() took.
   *
   * After this function returns, the radio does not call the listener. A frame
   * that is still being sent gets no onSendDone(). It is safe to call this when
   * the radio is not running.
   */
  virtual void end() = 0;

  /**
   * @brief Gives the address of this board. It works before begin() too.
   * @return The address. It is the same after each restart.
   */
  virtual MacAddress address() const = 0;

  /**
   * @brief Tells which channels the country allows. Valid after begin().
   * @return One bit for each channel. Bit 1 is channel 1, and bit 13 is channel 13.
   */
  virtual uint16_t allowedChannels() const = 0;

  /**
   * @brief Moves the radio to another channel.
   *
   * The library does not call this between send() and onSendDone().
   *
   * @param channel  The new channel, from 1 to 13.
   * @return Error::Ok               The radio is on the new channel.
   * @return Error::InvalidArgument  The country does not allow this channel.
   * @return Error::NotRunning       begin() was not called.
   * @return Error::RadioFailed      The radio stayed on the old channel.
   */
  virtual Error setChannel(uint8_t channel) = 0;

  /**
   * @brief Tells on which channel the radio is.
   * @return The channel, from 1 to 13, or 0 if the radio is not running.
   */
  virtual uint8_t channel() const = 0;

  /**
   * @brief Starts to send a frame to one board, and asks it to confirm.
   *
   * The function does not wait. The result comes in onSendDone(), and never
   * before this function returns. Only one frame is sent at a time.
   *
   * @param to    The board that must get the frame. It must be in range.
   * @param data  The bytes to send. The radio copies them.
   * @param size  Number of bytes, from 1 to RadioSettings::maxFrameBytes.
   * @return Error::Ok               Sending started. onSendDone() will follow.
   * @return Error::PayloadTooLarge  The frame is too large.
   * @return Error::QueueFull        The last frame is still being sent.
   * @return Error::NotRunning       begin() was not called.
   * @return Error::RadioFailed      The radio did not accept the frame.
   */
  virtual Error send(const MacAddress& to, const uint8_t* data, size_t size) = 0;

  /**
   * @brief Starts to send a frame to every board in range. Nobody confirms it.
   *
   * The function does not wait. The result comes in onSendDone(), and never
   * before this function returns. Only one frame is sent at a time.
   *
   * @param data  The bytes to send. The radio copies them.
   * @param size  Number of bytes, from 1 to RadioSettings::maxFrameBytes.
   * @return Error::Ok               Sending started. onSendDone() will follow.
   * @return Error::PayloadTooLarge  The frame is too large.
   * @return Error::QueueFull        The last frame is still being sent.
   * @return Error::NotRunning       begin() was not called.
   * @return Error::RadioFailed      The radio did not accept the frame.
   */
  virtual Error broadcast(const uint8_t* data, size_t size) = 0;
};

}  // namespace nowtree
