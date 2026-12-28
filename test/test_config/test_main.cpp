/**
 * @file test_main.cpp
 * @brief Checks validate(): each setting with good values, below its range and above it.
 */
#include <NowTree.h>
#include <string.h>
#include <unity.h>

#include <string>

using nowtree::ConfigCheck;
using nowtree::Error;
using nowtree::NodeConfig;
using nowtree::RootConfig;

void setUp() {}
void tearDown() {}

namespace {

/** @brief Makes a config with only the required settings. */
template <typename Config>
Config minimal() {
  Config config;
  config.network.name = "home";
  config.network.password = "example-password";
  return config;
}

/** @brief Fails the test if the config is not accepted. */
template <typename Config>
void expectGood(const Config& config, int line) {
  const ConfigCheck check = config.validate();
  UNITY_TEST_ASSERT_EQUAL_STRING("", check.field, line, check.message);
  UNITY_TEST_ASSERT_EQUAL_STRING("", check.message, line, NULL);
  UNITY_TEST_ASSERT(check.ok(), line, "ok() must be true");
}

/** @brief Fails the test if the config is accepted, or if another setting is blamed. */
template <typename Config>
void expectWrong(const Config& config, const char* field, int line) {
  const ConfigCheck check = config.validate();
  UNITY_TEST_ASSERT_EQUAL_STRING(field, check.field, line, NULL);
  UNITY_TEST_ASSERT(check.error == Error::InvalidConfig, line, "wrong error code");
  UNITY_TEST_ASSERT(!check.ok(), line, "ok() must be false");
  UNITY_TEST_ASSERT(strlen(check.message) > 0, line, "the message is empty");
}

}  // namespace

// Sets one setting in an otherwise good config and checks the result.
#define GOOD(Config, setting, value)    \
  do {                                  \
    Config config = minimal<Config>();  \
    config.setting = value;             \
    expectGood(config, __LINE__);       \
  } while (0)
#define WRONG(Config, setting, value)           \
  do {                                          \
    Config config = minimal<Config>();          \
    config.setting = value;                     \
    expectWrong(config, #setting, __LINE__);    \
  } while (0)
// The same for a setting that nodes and roots share.
#define GOOD_BOTH(setting, value)      \
  do {                                 \
    GOOD(NodeConfig, setting, value);  \
    GOOD(RootConfig, setting, value);  \
  } while (0)
#define WRONG_BOTH(setting, value)      \
  do {                                  \
    WRONG(NodeConfig, setting, value);  \
    WRONG(RootConfig, setting, value);  \
  } while (0)

void test_only_name_and_password_are_required() {
  expectGood(minimal<NodeConfig>(), __LINE__);
  expectGood(minimal<RootConfig>(), __LINE__);
  expectWrong(NodeConfig(), "network.name", __LINE__);
  expectWrong(RootConfig(), "network.name", __LINE__);
}

void test_defaults() {
  const RootConfig root;
  const NodeConfig node;
  TEST_ASSERT_EQUAL_UINT32(nowtree::kNoGroups, node.groups);
  TEST_ASSERT_EQUAL_UINT16(60, node.channel.scanIntervalSeconds);
  TEST_ASSERT_EQUAL_UINT16(32, node.receive.queueLength);
  TEST_ASSERT_TRUE(root.wifi.ssid.empty());
  TEST_ASSERT_TRUE(root.roundInterval == nowtree::Round::Seconds5);
  TEST_ASSERT_EQUAL_UINT16(32, root.maxNodes);
  TEST_ASSERT_EQUAL_UINT8(3, root.delivery.commandRetries);
  TEST_ASSERT_EQUAL_UINT16(32, root.receive.queueLength);
  TEST_ASSERT_EQUAL_UINT16(211, root.receive.maxStatusBytes);
  TEST_ASSERT_EQUAL_UINT8(nowtree::kAutoChannel, root.radio.channel);
  TEST_ASSERT_TRUE(root.radio.espNowVersion == nowtree::EspNowVersion::V1);
  TEST_ASSERT_EQUAL_STRING("01", root.radio.countryCode.c_str());
  TEST_ASSERT_EQUAL_INT8(nowtree::kMaxTxPower, root.radio.txPowerDbm);
  TEST_ASSERT_EQUAL_UINT8(8, root.tree.maxHops);
  TEST_ASSERT_EQUAL_UINT8(16, root.tree.maxChildren);
  TEST_ASSERT_EQUAL_INT8(-85, root.tree.minRssi);
  TEST_ASSERT_EQUAL_UINT8(3, root.tree.missedRounds);
  TEST_ASSERT_EQUAL_UINT32(nowtree::kAutoTask, root.task.stackSizeBytes);
  TEST_ASSERT_EQUAL_UINT32(nowtree::kAutoTask, root.task.priority);
  TEST_ASSERT_EQUAL_INT8(nowtree::kAnyCore, root.task.core);
  TEST_ASSERT_NULL(root.logger);
}

void test_network_name() {
  GOOD_BOTH(network.name, "a");
  GOOD_BOTH(network.name, std::string(32, 'a'));
  WRONG_BOTH(network.name, "");
  WRONG_BOTH(network.name, std::string(33, 'a'));
}

void test_network_password() {
  GOOD_BOTH(network.password, std::string(12, 'a'));
  GOOD_BOTH(network.password, std::string(64, 'a'));
  WRONG_BOTH(network.password, "");
  WRONG_BOTH(network.password, std::string(11, 'a'));
  WRONG_BOTH(network.password, std::string(65, 'a'));
}

void test_message_does_not_contain_the_password() {
  NodeConfig config = minimal<NodeConfig>();
  config.network.password = "qzxw";
  TEST_ASSERT_NULL(strstr(config.validate().message, "qzxw"));
}

void test_groups_accept_every_mask() {
  GOOD(NodeConfig, groups, nowtree::kNoGroups);
  GOOD(NodeConfig, groups, nowtree::group(0) | nowtree::group(31));
  GOOD(NodeConfig, groups, 0xFFFFFFFFu);
}

void test_wifi_ssid() {
  GOOD(RootConfig, wifi.ssid, "");
  GOOD(RootConfig, wifi.ssid, "a");
  GOOD(RootConfig, wifi.ssid, std::string(32, 'a'));
  WRONG(RootConfig, wifi.ssid, std::string(33, 'a'));
}

void test_wifi_password() {
  RootConfig config = minimal<RootConfig>();
  config.wifi.ssid = "router";
  config.wifi.password = std::string(8, 'a');
  expectGood(config, __LINE__);
  config.wifi.password = std::string(64, 'a');
  expectGood(config, __LINE__);
  config.wifi.password = std::string(7, 'a');
  expectWrong(config, "wifi.password", __LINE__);
  config.wifi.password = std::string(65, 'a');
  expectWrong(config, "wifi.password", __LINE__);
  config.wifi.password = std::string(8, 'a');
  config.wifi.ssid = "";
  expectWrong(config, "wifi.ssid", __LINE__);
}

void test_round_interval() {
  GOOD(RootConfig, roundInterval, nowtree::Round::Seconds5);
  GOOD(RootConfig, roundInterval, nowtree::Round::Seconds10);
  GOOD(RootConfig, roundInterval, nowtree::Round::Seconds15);
  GOOD(RootConfig, roundInterval, nowtree::Round::Seconds30);
  GOOD(RootConfig, roundInterval, nowtree::Round::Seconds60);
  WRONG(RootConfig, roundInterval, static_cast<nowtree::Round>(4));
  WRONG(RootConfig, roundInterval, static_cast<nowtree::Round>(7));
  WRONG(RootConfig, roundInterval, static_cast<nowtree::Round>(61));
}

void test_max_nodes() {
  GOOD(RootConfig, maxNodes, 1);
  GOOD(RootConfig, maxNodes, 512);
  WRONG(RootConfig, maxNodes, 0);
  WRONG(RootConfig, maxNodes, 513);
}

void test_radio_channel() {
  GOOD_BOTH(radio.channel, nowtree::kAutoChannel);
  GOOD_BOTH(radio.channel, 1);
  GOOD_BOTH(radio.channel, 11);
  WRONG_BOTH(radio.channel, 14);
  // There is no value below the range, because 0 means automatic.
}

void test_radio_channel_must_fit_the_country() {
  // "01" is the default country, and it stops at channel 11.
  WRONG_BOTH(radio.channel, 12);
  WRONG_BOTH(radio.channel, 13);

  NodeConfig config = minimal<NodeConfig>();
  config.radio.channel = 13;
  config.radio.countryCode = "IL";
  expectGood(config, __LINE__);
  config.radio.countryCode = "US";
  expectWrong(config, "radio.channel", __LINE__);
  config.radio.countryCode = "IL";
  config.radio.channel = 14;
  expectWrong(config, "radio.channel", __LINE__);
}

void test_radio_esp_now_version() {
  GOOD_BOTH(radio.espNowVersion, nowtree::EspNowVersion::V1);
  GOOD_BOTH(radio.espNowVersion, nowtree::EspNowVersion::V2);
  WRONG_BOTH(radio.espNowVersion, static_cast<nowtree::EspNowVersion>(2));
}

void test_radio_country_code() {
  GOOD_BOTH(radio.countryCode, "01");
  GOOD_BOTH(radio.countryCode, "IL");
  WRONG_BOTH(radio.countryCode, "");
  WRONG_BOTH(radio.countryCode, "I");
  WRONG_BOTH(radio.countryCode, "ILL");
  WRONG_BOTH(radio.countryCode, "il");
  WRONG_BOTH(radio.countryCode, "02");
}

void test_radio_tx_power() {
  GOOD_BOTH(radio.txPowerDbm, nowtree::kMaxTxPower);
  GOOD_BOTH(radio.txPowerDbm, 2);
  GOOD_BOTH(radio.txPowerDbm, 20);
  WRONG_BOTH(radio.txPowerDbm, 1);
  WRONG_BOTH(radio.txPowerDbm, 21);
}

void test_tree_max_hops() {
  GOOD_BOTH(tree.maxHops, 1);
  GOOD_BOTH(tree.maxHops, 16);
  WRONG_BOTH(tree.maxHops, 0);
  WRONG_BOTH(tree.maxHops, 17);
}

void test_tree_max_children() {
  GOOD_BOTH(tree.maxChildren, 1);
  GOOD_BOTH(tree.maxChildren, 64);
  WRONG_BOTH(tree.maxChildren, 0);
  WRONG_BOTH(tree.maxChildren, 65);
}

void test_tree_min_rssi() {
  GOOD_BOTH(tree.minRssi, -95);
  GOOD_BOTH(tree.minRssi, -50);
  WRONG_BOTH(tree.minRssi, -96);
  WRONG_BOTH(tree.minRssi, -49);
}

void test_tree_missed_rounds() {
  GOOD_BOTH(tree.missedRounds, 2);
  GOOD_BOTH(tree.missedRounds, 10);
  WRONG_BOTH(tree.missedRounds, 1);
  WRONG_BOTH(tree.missedRounds, 11);
}

void test_delivery_command_retries() {
  GOOD(RootConfig, delivery.commandRetries, 0);
  GOOD(RootConfig, delivery.commandRetries, 10);
  WRONG(RootConfig, delivery.commandRetries, 11);
  // There is no value below the range, because it starts at 0.
}

void test_channel_scan_interval() {
  GOOD(NodeConfig, channel.scanIntervalSeconds, 15);
  GOOD(NodeConfig, channel.scanIntervalSeconds, 3600);
  WRONG(NodeConfig, channel.scanIntervalSeconds, 14);
  WRONG(NodeConfig, channel.scanIntervalSeconds, 3601);
}

void test_receive_queue_length() {
  GOOD_BOTH(receive.queueLength, 1);
  GOOD_BOTH(receive.queueLength, 256);
  WRONG_BOTH(receive.queueLength, 0);
  WRONG_BOTH(receive.queueLength, 257);
}

void test_receive_max_status_bytes_with_v1() {
  GOOD(RootConfig, receive.maxStatusBytes, 1);
  GOOD(RootConfig, receive.maxStatusBytes, 211);
  WRONG(RootConfig, receive.maxStatusBytes, 0);
  WRONG(RootConfig, receive.maxStatusBytes, 212);
}

void test_receive_max_status_bytes_with_v2() {
  RootConfig config = minimal<RootConfig>();
  config.radio.espNowVersion = nowtree::EspNowVersion::V2;
  config.receive.maxStatusBytes = 1;
  expectGood(config, __LINE__);
  config.receive.maxStatusBytes = 1431;
  expectGood(config, __LINE__);
  config.receive.maxStatusBytes = 0;
  expectWrong(config, "receive.maxStatusBytes", __LINE__);
  config.receive.maxStatusBytes = 1432;
  expectWrong(config, "receive.maxStatusBytes", __LINE__);
}

void test_task_stack_size() {
  GOOD_BOTH(task.stackSizeBytes, nowtree::kAutoTask);
  GOOD_BOTH(task.stackSizeBytes, 2048);
  GOOD_BOTH(task.stackSizeBytes, 32768);
  WRONG_BOTH(task.stackSizeBytes, 2047);
  WRONG_BOTH(task.stackSizeBytes, 32769);
  WRONG_BOTH(task.stackSizeBytes, 0xFFFFFFFFu);
}

void test_task_priority() {
  GOOD_BOTH(task.priority, nowtree::kAutoTask);
  GOOD_BOTH(task.priority, 1);
  GOOD_BOTH(task.priority, 24);
  WRONG_BOTH(task.priority, 25);
  // There is no value below the range, because 0 means automatic.
}

void test_task_core() {
  GOOD_BOTH(task.core, nowtree::kAnyCore);
  GOOD_BOTH(task.core, 0);
  GOOD_BOTH(task.core, 1);
  WRONG_BOTH(task.core, -2);
  WRONG_BOTH(task.core, 2);
}

void test_logger_can_be_set() {
  class SilentLogger : public nowtree::ILogger {
   public:
    void log(nowtree::LogLevel, const char*) override {}
  };
  SilentLogger logger;
  GOOD_BOTH(logger, nullptr);
  GOOD_BOTH(logger, &logger);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_only_name_and_password_are_required);
  RUN_TEST(test_defaults);
  RUN_TEST(test_network_name);
  RUN_TEST(test_network_password);
  RUN_TEST(test_message_does_not_contain_the_password);
  RUN_TEST(test_groups_accept_every_mask);
  RUN_TEST(test_wifi_ssid);
  RUN_TEST(test_wifi_password);
  RUN_TEST(test_round_interval);
  RUN_TEST(test_max_nodes);
  RUN_TEST(test_radio_channel);
  RUN_TEST(test_radio_channel_must_fit_the_country);
  RUN_TEST(test_radio_esp_now_version);
  RUN_TEST(test_radio_country_code);
  RUN_TEST(test_radio_tx_power);
  RUN_TEST(test_tree_max_hops);
  RUN_TEST(test_tree_max_children);
  RUN_TEST(test_tree_min_rssi);
  RUN_TEST(test_tree_missed_rounds);
  RUN_TEST(test_delivery_command_retries);
  RUN_TEST(test_channel_scan_interval);
  RUN_TEST(test_receive_queue_length);
  RUN_TEST(test_receive_max_status_bytes_with_v1);
  RUN_TEST(test_receive_max_status_bytes_with_v2);
  RUN_TEST(test_task_stack_size);
  RUN_TEST(test_task_priority);
  RUN_TEST(test_task_core);
  RUN_TEST(test_logger_can_be_set);
  return UNITY_END();
}
