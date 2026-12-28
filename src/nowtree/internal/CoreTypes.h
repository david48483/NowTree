/**
 * @file CoreTypes.h
 * @brief What the core needs from its user, and what it tells back.
 *
 * It only holds settings and interfaces. The network logic is in MeshCore.h.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "../Config.h"
#include "../Interfaces.h"
#include "../Types.h"

namespace nowtree {
namespace internal {

/// Distance in a BEACON of a node that lost its way to the root.
constexpr uint8_t kNoPath = 0xFF;

/// Bit in JoinMessage::capabilities: the board accepts messages above 250 bytes.
constexpr uint16_t kCapabilityLargeMessages = 0x0001;

/// Every board sends a CHANNEL_MOVE this many times, because nobody confirms it.
constexpr uint8_t kMoveCopies = 3;

/// The copies of all neighbors are spread over this time.
constexpr uint32_t kMoveSpreadMs = 300;

/// Value for a time that never comes.
constexpr uint64_t kNever = UINT64_MAX;

/**
 * @brief All settings of the core, for a node and for a root.
 *
 * They are already checked. See NodeConfig::validate() and RootConfig::validate().
 */
struct CoreSettings {
  bool isRoot = false;                          ///< True for a board that was set up as root.
  const char* networkName = "";                 ///< Used only in begin().
  const char* networkPassword = "";             ///< Used only in begin().
  uint8_t channel = kAutoChannel;               ///< A fixed channel, or kAutoChannel.
  char countryCode[3] = {'0', '1', '\0'};       ///< See RadioSettings::countryCode.
  int8_t txPowerDbm = kMaxTxPower;              ///< See RadioSettings::txPowerDbm.
  bool largeMessages = false;                   ///< True with ESP-NOW V2.
  TreeConfig tree;                              ///< How the tree is built.
  GroupMask groups = kNoGroups;                 ///< Groups of a node.
  uint32_t scanIntervalMs = 60000;              ///< Longest time between two scans of a leader.
  bool hasRouter = false;                       ///< True if the root connects to a router.
  Round round = Round::Seconds5;                ///< Round of a root, or the first guess of a node.
  uint16_t maxNodes = 32;                       ///< Most nodes that a root accepts.
  uint8_t commandRetries = 3;                   ///< Extra tries for a command.
  uint16_t maxStatusBytes = kMaxStatusBytesV1;  ///< Largest status that a root accepts.
};

/**
 * @brief The boards and services that the core works with.
 *
 * All of them must live longer than the core.
 */
struct CoreParts {
  IRadio* radio;      ///< Sends and receives.
  IStorage* storage;  ///< Keeps data after a restart.
  ICrypto* crypto;    ///< Encrypts messages.
  IClock* clock;      ///< Tells the time.
  IRandom* random;    ///< Spreads messages over time.
};

/**
 * @brief Gets everything that the core has to tell to the program.
 *
 * The core calls it in the middle of its work. So an implementation only saves
 * the event, and does not call the core.
 */
class ICoreEvents {
 public:
  virtual ~ICoreEvents() = default;

  /**
   * @brief Tells that the root got a status.
   * @param from  The node.
   * @param data  The bytes. Valid only during the call.
   * @param size  Number of bytes, 1 or more.
   */
  virtual void onStatus(const MacAddress& from, const uint8_t* data, size_t size) = 0;

  /**
   * @brief Tells that this node got a command.
   * @param groups  Groups of the command, or kNoGroups.
   * @param data    The bytes. Valid only during the call.
   * @param size    Number of bytes.
   * @return false if there is no room for it. Then it is not confirmed.
   */
  virtual bool onCommand(GroupMask groups, const uint8_t* data, size_t size) = 0;

  /**
   * @brief Tells that a node came online or went offline.
   * @param event  The change.
   */
  virtual void onNodeState(const NodeEvent& event) = 0;

  /**
   * @brief Tells that a node changed its power source.
   * @param event  The change.
   */
  virtual void onNodePower(const NodePowerEvent& event) = 0;

  /**
   * @brief Tells about a change in the network.
   * @param event  The change, with its reason.
   */
  virtual void onDiagnostic(const DiagnosticEvent& event) = 0;

  /**
   * @brief Gives the result of a command to one node.
   * @param handle  The number that MeshCore::sendCommand() gave.
   * @param result  How it ended.
   */
  virtual void onCommandDone(uint32_t handle, Delivery result) = 0;

  /**
   * @brief Gives the result of a command to groups.
   * @param handle  The number that MeshCore::sendGroupCommand() gave.
   * @param result  How it ended.
   */
  virtual void onGroupCommandDone(uint32_t handle, const GroupDelivery& result) = 0;
};

/**
 * @brief The Wi-Fi connection of a root. The core decides when to use it.
 *
 * No function waits. Each answer comes later, through a function of MeshCore.
 */
class IRouterLink {
 public:
  virtual ~IRouterLink() = default;

  /**
   * @brief Looks for the router on one channel.
   *
   * The radio leaves its channel until MeshCore::routerLookDone() is called.
   *
   * @param channel  Where to look, from 1 to 13.
   */
  virtual void lookOn(uint8_t channel) = 0;

  /**
   * @brief Connects to the router. MeshCore::routerConnectDone() gets the result.
   * @param channel  The channel of the router. The radio is on it already.
   */
  virtual void connect(uint8_t channel) = 0;

  /**
   * @brief Closes the connection, and does not connect again by itself.
   *
   * It also cancels a connect() without a result.
   */
  virtual void disconnect() = 0;
};

/**
 * @brief Gives a random time.
 * @param random   Makes the number.
 * @param spanMs   The end of the range.
 * @return A time from 0 to spanMs - 1, or 0 if spanMs is 0.
 */
inline uint32_t randomBelow(IRandom& random, uint32_t spanMs) {
  return static_cast<uint32_t>((static_cast<uint64_t>(random.next()) * spanMs) >> 32U);
}

}  // namespace internal
}  // namespace nowtree
