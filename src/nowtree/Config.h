/**
 * @file
 * @brief The settings of a node and of a root.
 *
 * Only the network name and password are required. Every other setting has a
 * default that works. All settings are normal values, so you can fill them from
 * code, from saved data or from a web page.
 *
 * The library does not save these settings. begin() makes its own copy, so a
 * later change in the config object does nothing.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "Error.h"
#include "Interfaces.h"
#include "Types.h"

namespace nowtree {

/// Value for RadioConfig::channel: the library finds the channel.
constexpr uint8_t kAutoChannel = 0;

/// Value for TaskConfig::core: the system picks the processor core.
constexpr int8_t kAnyCore = -1;

/// Value for TaskConfig::stackSizeBytes and TaskConfig::priority: the library
/// picks a value that fits.
constexpr uint32_t kAutoTask = 0;

/**
 * @brief The result of validate().
 *
 * Example:
 * @code
 * nowtree::ConfigCheck check = config.validate();
 * if (!check.ok()) {
 *   Serial.printf("%s: %s\n", check.field, check.message);
 * }
 * @endcode
 */
struct ConfigCheck {
  /// Error::Ok if all settings are good, else Error::InvalidConfig.
  Error error = Error::Ok;
  /// The first wrong setting, for example "network.password". Empty if all is
  /// good. Never null, and valid forever.
  const char* field = "";
  /// What is wrong and what to do. Empty if all is good. It never contains a
  /// password. Never null, and valid forever.
  const char* message = "";

  /**
   * @brief Tells if all settings are good.
   * @return true if there is no error.
   */
  bool ok() const { return error == Error::Ok; }
};

/**
 * @brief The name and password of the network.
 *
 * Boards with the same name and password are one network. Networks with another
 * name or password do not see each other.
 */
struct NetworkConfig {
  /// Name of the network, 1 to 32 bytes. Required. A letter that is not English
  /// can take more than one byte.
  std::string name;
  /// Password of the network, 12 to 64 bytes. Required. Every node holds it, so
  /// use another password than the one of your Wi-Fi.
  std::string password;
};

/**
 * @brief The router that the root connects to.
 */
struct WifiConfig {
  /// Name of the Wi-Fi network, up to 32 bytes. Default: empty. Then the root
  /// works without a router and without internet.
  std::string ssid;
  /// Password of the Wi-Fi network, 8 to 64 bytes. Leave it empty for a Wi-Fi
  /// network without a password. Default: empty.
  std::string password;
};

/**
 * @brief The version of ESP-NOW that a board uses.
 */
enum class EspNowVersion : uint8_t {
  /// Messages up to 250 bytes. Works on every board.
  V1,
  /// Messages up to 1470 bytes. Needs ESP-IDF 5.4 or newer (Arduino core 3.2 or
  /// newer). On an older version, begin() returns Error::NotSupported.
  V2,
};

/**
 * @brief How the radio works.
 */
struct RadioConfig {
  /// The channel, 1 to 13, or kAutoChannel. Default: kAutoChannel. With a fixed
  /// channel the board never leaves it. Then all boards must use the same one,
  /// and the root can only use a router on that channel. Channels 12 and 13
  /// need a country that allows them.
  uint8_t channel = kAutoChannel;
  /// The version of ESP-NOW. Default: V1. V1 and V2 boards can be in the same
  /// network, but a large status only passes through V2 boards.
  EspNowVersion espNowVersion = EspNowVersion::V1;
  /// Two capital letters of the country, for example "IL". Default: "01". It is
  /// safe everywhere and allows channels 1 to 11. A router on channel 12 or 13
  /// needs the real country.
  std::string countryCode = "01";
  /// Highest sending power, 2 to 20 dBm, or kMaxTxPower. Default: kMaxTxPower,
  /// the most that the country allows.
  int8_t txPowerDbm = kMaxTxPower;
};

/**
 * @brief How the tree is built. Use the same values on all boards.
 */
struct TreeConfig {
  /// The longest path to the root, 1 to 16 hops. Default: 8. Each hop sends the
  /// message again, so long paths use more radio time.
  uint8_t maxHops = 8;
  /// Number of children that a board accepts, 1 to 64. Default: 16.
  uint8_t maxChildren = 16;
  /// The weakest signal of a parent, -95 to -50 dBm. Default: -85. A higher
  /// value gives better links but shorter ones, so more hops are needed.
  int8_t minRssi = -85;
  /// A board is gone after this many rounds without a message, 2 to 10.
  /// Default: 3. A low value reacts faster, but lost messages can look like a
  /// board that is gone.
  uint8_t missedRounds = 3;
};

/**
 * @brief How the root sends commands.
 */
struct DeliveryConfig {
  /// How many more times the root sends a command that was not confirmed, 0 to
  /// 10. Default: 3. Each try uses radio time on every hop.
  uint8_t commandRetries = 3;
};

/**
 * @brief How a node looks for other parts of the network.
 */
struct ChannelConfig {
  /// Time between two scans of the other channels, 15 to 3600 seconds. Default:
  /// 60. Only a temporary leader scans. A short time joins separate parts
  /// faster, but the leader does not hear its own channel during a scan.
  uint16_t scanIntervalSeconds = 60;
};

/**
 * @brief The queue of a node for commands that wait for your program.
 */
struct NodeReceiveConfig {
  /// Number of commands that can wait, 1 to 256. Default: 32. Each place takes
  /// about kMaxCommandBytes of memory. When the queue is full, a new command is
  /// not confirmed, and the root sends it again.
  uint16_t queueLength = 32;
};

/**
 * @brief The queue of a root for statuses that wait for your program.
 */
struct RootReceiveConfig {
  /// Number of statuses that can wait, 1 to 256. Default: 32. When the queue is
  /// full, a new status replaces an old one of the same node. If there is none,
  /// the oldest status is deleted and Stats::droppedEvents goes up.
  uint16_t queueLength = 32;
  /// The largest status that the root accepts, in bytes. 1 to kMaxStatusBytesV1
  /// with V1, and 1 to kMaxStatusBytesV2 with V2. Default: kMaxStatusBytesV1.
  /// The queue takes about queueLength times this size of memory. A larger
  /// status also uses more radio time.
  uint16_t maxStatusBytes = kMaxStatusBytesV1;
};

/**
 * @brief The task that runs the network. Most programs do not change this.
 */
struct TaskConfig {
  /// Stack size, 2048 to 32768 bytes, or kAutoTask. Default: kAutoTask.
  uint32_t stackSizeBytes = kAutoTask;
  /// Priority of the task, 1 to 24, or kAutoTask. Default: kAutoTask. A higher
  /// number runs first.
  uint32_t priority = kAutoTask;
  /// The processor core, 0 or 1, or kAnyCore. Default: kAnyCore. On a chip with
  /// one core, begin() returns Error::NotSupported for core 1.
  int8_t core = kAnyCore;
};

/**
 * @brief Your own classes instead of the ready ones. Most programs leave it empty.
 *
 * Null means the ready class of the library. An object that you give here must
 * stay alive until end() returns.
 */
struct PlatformConfig {
  /// Sends and receives frames. Default: null, ESP-NOW.
  IRadio* radio = nullptr;
  /// Saves the key and the counter. Default: null, the flash memory of the board.
  IStorage* storage = nullptr;
  /// Encrypts messages. Default: null, the encryption library of the board.
  ICrypto* crypto = nullptr;
  /// Tells the time. Default: null, the timer of the board.
  IClock* clock = nullptr;
  /// Makes random numbers. Default: null, the random generator of the board.
  IRandom* random = nullptr;
};

/**
 * @brief The settings that a node and a root share.
 *
 * Do not use it directly. Use NodeConfig or RootConfig.
 */
struct CommonConfig {
  /// Name and password of the network. Required.
  NetworkConfig network;
  /// How the radio works.
  RadioConfig radio;
  /// How the tree is built.
  TreeConfig tree;
  /// The task that runs the network.
  TaskConfig task;
  /// Gets the log messages. Default: null, no log. The object must stay alive
  /// until end() returns, or until setLogger() replaces it.
  ILogger* logger = nullptr;
  /// Your own classes instead of the ready ones.
  PlatformConfig platform;
};

/**
 * @brief All settings of a node.
 *
 * Example:
 * @code
 * nowtree::NodeConfig config;
 * config.network.name = "home";
 * config.network.password = MESH_PASSWORD;
 * config.groups = nowtree::group(2) | nowtree::group(7);
 * @endcode
 */
struct NodeConfig : CommonConfig {
  /// The groups of this node. Default: kNoGroups. Node::setGroups() changes them
  /// later.
  GroupMask groups = kNoGroups;
  /// How the node looks for other parts of the network.
  ChannelConfig channel;
  /// The queue for commands.
  NodeReceiveConfig receive;

  /**
   * @brief Checks all settings. begin() calls this too.
   *
   * It checks each range, and that the settings fit together. It does not check
   * what the board supports. Only begin() knows that.
   *
   * @return The first problem that was found, or a result with Error::Ok.
   *
   * @note Safe to call from any task, if no other task changes the config.
   */
  ConfigCheck validate() const;
};

/**
 * @brief All settings of a root.
 *
 * Example:
 * @code
 * nowtree::RootConfig config;
 * config.network.name = "home";
 * config.network.password = MESH_PASSWORD;
 * config.wifi.ssid = WIFI_SSID;
 * config.wifi.password = WIFI_PASSWORD;
 * config.roundInterval = nowtree::Round::Seconds10;
 * @endcode
 */
struct RootConfig : CommonConfig {
  /// The router. Default: no router.
  WifiConfig wifi;
  /// Time between two status reports of each node. Default: 5 seconds. The root
  /// tells it to all nodes. Half the time means twice the radio time.
  Round roundInterval = Round::Seconds5;
  /// The most nodes in the network, 1 to 512. Default: 32. begin() takes memory
  /// for all of them. Every 8 nodes also add one byte to a message that each
  /// board sends once per round.
  uint16_t maxNodes = 32;
  /// How the root sends commands.
  DeliveryConfig delivery;
  /// The queue for statuses.
  RootReceiveConfig receive;

  /**
   * @brief Checks all settings. begin() calls this too.
   *
   * It checks each range, and that the settings fit together. It does not check
   * what the board supports. Only begin() knows that.
   *
   * @return The first problem that was found, or a result with Error::Ok.
   *
   * @note Safe to call from any task, if no other task changes the config.
   */
  ConfigCheck validate() const;
};

}  // namespace nowtree
