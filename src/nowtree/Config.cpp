/**
 * @file
 * @brief Checks the settings. It does not change them and does not apply them.
 */
#include "Config.h"

namespace nowtree {
namespace {

/// The highest channel in the countries that do not allow 12 and 13.
constexpr uint8_t kLastChannelEverywhere = 11;

/// The highest channel that ESP-NOW can use in any country.
constexpr uint8_t kLastChannel = 13;

/**
 * @brief Makes the result for a wrong setting.
 * @param field    Name of the setting.
 * @param message  What is wrong and what to do.
 * @return A result with Error::InvalidConfig.
 */
ConfigCheck wrong(const char* field, const char* message) {
  ConfigCheck check;
  check.error = Error::InvalidConfig;
  check.field = field;
  check.message = message;
  return check;
}

/**
 * @brief Tells if a value is in a range. Both ends belong to the range.
 * @param value    The value to check.
 * @param lowest   The lowest good value.
 * @param highest  The highest good value.
 * @return true if the value is good.
 */
bool inRange(long value, long lowest, long highest) {
  return value >= lowest && value <= highest;
}

/**
 * @brief Tells if a text can be a country code.
 * @param code  The text to check.
 * @return true for "01" and for two capital letters.
 */
bool isCountryCode(const std::string& code) {
  if (code == "01") {
    return true;
  }
  return code.size() == 2 && inRange(code[0], 'A', 'Z') && inRange(code[1], 'A', 'Z');
}

/**
 * @brief Tells if a country allows channels 12 and 13.
 * @param code  A valid country code.
 * @return false if the country is known to stop at channel 11.
 */
bool allowsChannels12And13(const std::string& code) {
  // From the regulatory table of ESP-IDF: every country whose 2.4 GHz range ends at 2472 MHz.
  static const char* const kElevenChannels[] = {"01", "US", "AS", "BM", "DM", "DO", "FM", "GD",
                                                "GU", "HT", "MH", "MP", "NI", "PR", "PW", "VI"};
  for (const char* country : kElevenChannels) {
    if (code == country) {
      return false;
    }
  }
  return true;
}

/**
 * @brief Checks the settings that a node and a root share.
 * @param config  The settings to check.
 * @return The first problem that was found, or a result with Error::Ok.
 */
ConfigCheck checkCommon(const CommonConfig& config) {
  if (config.network.name.empty()) {
    return wrong("network.name", "The network name is missing. Use 1 to 32 bytes.");
  }
  if (config.network.name.size() > 32) {
    return wrong("network.name", "The network name is too long. Use 1 to 32 bytes.");
  }
  if (config.network.password.size() < 12) {
    return wrong("network.password", "The password is too short. Use 12 to 64 bytes.");
  }
  if (config.network.password.size() > 64) {
    return wrong("network.password", "The password is too long. Use 12 to 64 bytes.");
  }

  // The country comes before the channel, because the channel depends on it.
  if (!isCountryCode(config.radio.countryCode)) {
    return wrong("radio.countryCode", "Use two capital letters, for example IL, or 01.");
  }
  if (config.radio.channel != kAutoChannel) {
    if (!inRange(config.radio.channel, 1, kLastChannel)) {
      return wrong("radio.channel", "Use a channel from 1 to 13, or kAutoChannel.");
    }
    if (config.radio.channel > kLastChannelEverywhere &&
        !allowsChannels12And13(config.radio.countryCode)) {
      return wrong("radio.channel",
                   "This country code does not allow channels 12 and 13. Set radio.countryCode "
                   "to your country, or use a channel from 1 to 11.");
    }
  }
  if (config.radio.espNowVersion != EspNowVersion::V1 &&
      config.radio.espNowVersion != EspNowVersion::V2) {
    return wrong("radio.espNowVersion", "Use EspNowVersion::V1 or EspNowVersion::V2.");
  }
  if (config.radio.txPowerDbm != kMaxTxPower && !inRange(config.radio.txPowerDbm, 2, 20)) {
    return wrong("radio.txPowerDbm", "Use 2 to 20 dBm, or kMaxTxPower.");
  }

  if (!inRange(config.tree.maxHops, 1, 16)) {
    return wrong("tree.maxHops", "Use 1 to 16 hops.");
  }
  if (!inRange(config.tree.maxChildren, 1, 64)) {
    return wrong("tree.maxChildren", "Use 1 to 64 children.");
  }
  if (!inRange(config.tree.minRssi, -95, -50)) {
    return wrong("tree.minRssi", "Use -95 to -50 dBm.");
  }
  if (!inRange(config.tree.missedRounds, 2, 10)) {
    return wrong("tree.missedRounds", "Use 2 to 10 rounds.");
  }

  if (config.task.stackSizeBytes != kAutoTask &&
      (config.task.stackSizeBytes < 2048 || config.task.stackSizeBytes > 32768)) {
    return wrong("task.stackSizeBytes", "Use 2048 to 32768 bytes, or kAutoTask.");
  }
  // 24 is the highest priority in the default FreeRTOS setup of Espressif.
  if (config.task.priority != kAutoTask && config.task.priority > 24) {
    return wrong("task.priority", "Use a priority from 1 to 24, or kAutoTask.");
  }
  if (config.task.core != kAnyCore && !inRange(config.task.core, 0, 1)) {
    return wrong("task.core", "Use core 0 or 1, or kAnyCore.");
  }
  return ConfigCheck();
}

/**
 * @brief Checks the settings of the router.
 * @param wifi  The settings to check.
 * @return The first problem that was found, or a result with Error::Ok.
 */
ConfigCheck checkWifi(const WifiConfig& wifi) {
  if (wifi.ssid.size() > 32) {
    return wrong("wifi.ssid", "The Wi-Fi name is too long. Use up to 32 bytes.");
  }
  if (wifi.password.empty()) {
    return ConfigCheck();
  }
  if (wifi.ssid.empty()) {
    return wrong("wifi.ssid", "There is a Wi-Fi password but no Wi-Fi name. Set both or none.");
  }
  if (!inRange(static_cast<long>(wifi.password.size()), 8, 64)) {
    return wrong("wifi.password", "Use 8 to 64 bytes, or leave it empty for an open Wi-Fi.");
  }
  return ConfigCheck();
}

/**
 * @brief Tells if a round is one of the values in the enum.
 *
 * A program can turn any number into a Round, for example from saved data.
 *
 * @param round  The value to check.
 * @return true if the value has a name.
 */
bool isKnownRound(Round round) {
  switch (round) {
    case Round::Seconds5:
    case Round::Seconds10:
    case Round::Seconds15:
    case Round::Seconds30:
    case Round::Seconds60:
      return true;
  }
  return false;
}

/**
 * @brief Checks the length of a queue.
 * @param length  Number of places.
 * @return A problem, or a result with Error::Ok.
 */
ConfigCheck checkQueueLength(uint16_t length) {
  if (!inRange(length, 1, 256)) {
    return wrong("receive.queueLength", "Use 1 to 256 places.");
  }
  return ConfigCheck();
}

}  // namespace

ConfigCheck NodeConfig::validate() const {
  const ConfigCheck common = checkCommon(*this);
  if (!common.ok()) {
    return common;
  }
  if (!inRange(channel.scanIntervalSeconds, 15, 3600)) {
    return wrong("channel.scanIntervalSeconds", "Use 15 to 3600 seconds.");
  }
  return checkQueueLength(receive.queueLength);
}

ConfigCheck RootConfig::validate() const {
  const ConfigCheck common = checkCommon(*this);
  if (!common.ok()) {
    return common;
  }
  const ConfigCheck router = checkWifi(wifi);
  if (!router.ok()) {
    return router;
  }
  if (!isKnownRound(roundInterval)) {
    return wrong("roundInterval", "Use one of the values of Round: 5, 10, 15, 30 or 60 seconds.");
  }
  if (!inRange(maxNodes, 1, 512)) {
    return wrong("maxNodes", "Use 1 to 512 nodes.");
  }
  if (!inRange(delivery.commandRetries, 0, 10)) {
    return wrong("delivery.commandRetries", "Use 0 to 10 retries.");
  }
  if (!inRange(receive.maxStatusBytes, 1, kMaxStatusBytesV2)) {
    return wrong("receive.maxStatusBytes", "Use 1 to 211 bytes with V1, or 1 to 1431 with V2.");
  }
  if (radio.espNowVersion == EspNowVersion::V1 && receive.maxStatusBytes > kMaxStatusBytesV1) {
    return wrong("receive.maxStatusBytes",
                 "V1 allows up to 211 bytes. Use a lower value, or set radio.espNowVersion to V2.");
  }
  return checkQueueLength(receive.queueLength);
}

}  // namespace nowtree
