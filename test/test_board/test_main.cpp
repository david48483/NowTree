/**
 * @file test_main.cpp
 * @brief Tests that run on a real ESP32 board. CONTRIBUTING.md tells how.
 *
 * They also measure times, and print them between the test results. Nothing else
 * has to be near the board. The tests do not change the network keys and the counter
 * that a program saved on this board.
 */
#include <Arduino.h>
#include <NowTree.h>
#include <unity.h>

#include "nowtree/internal/NetworkKeys.h"
#include "nowtree/platform/MbedtlsCrypto.h"
#include "nowtree/platform/NvsStorage.h"

namespace {

constexpr char kStorageName[] = "nowtree_test";
constexpr char kNetworkName[] = "board test";
constexpr char kNetworkPassword[] = "only for this test";
constexpr int kCycles = 100;
// Small changes of the free memory are normal. If each cycle loses 6 bytes, the test fails.
constexpr int32_t kAllowedLoss = 512;

/** @brief Lets the watchdog task run. */
void shortBreak() {
  vTaskDelay(1);
}

/** @brief Deletes everything that these tests save. */
void clearStorage() {
  nvs_handle_t handle = 0;
  TEST_ASSERT_EQUAL(ESP_OK, nvs_open(kStorageName, NVS_READWRITE, &handle));
  TEST_ASSERT_EQUAL(ESP_OK, nvs_erase_all(handle));
  TEST_ASSERT_EQUAL(ESP_OK, nvs_commit(handle));
  nvs_close(handle);
}

/** @brief Fills the settings that a node and a root share. */
void fillConfig(nowtree::CommonConfig& config, nowtree::IStorage& storage) {
  config.network.name = kNetworkName;
  config.network.password = kNetworkPassword;
  config.platform.storage = &storage;
}

/** @brief Starts and stops an object many times, and checks that no memory is lost. */
template <typename Device, typename Config>
void startAndStop(const Config& config) {
  Device device;
  // The first starts take some memory that ESP-IDF keeps.
  for (int i = 0; i < 5; ++i) {
    TEST_ASSERT_EQUAL(nowtree::Error::Ok, device.begin(config));
    device.end();
  }
  delay(200);
  const int32_t before = static_cast<int32_t>(ESP.getFreeHeap());
  const uint32_t start = millis();
  for (int i = 0; i < kCycles; ++i) {
    TEST_ASSERT_EQUAL(nowtree::Error::Ok, device.begin(config));
    delay(20);
    device.end();
  }
  const uint32_t duration = millis() - start;
  delay(200);
  const int32_t after = static_cast<int32_t>(ESP.getFreeHeap());
  Serial.printf("MEASURED %d starts and stops: %u ms, free memory %d -> %d bytes\n", kCycles,
                static_cast<unsigned>(duration), static_cast<int>(before), static_cast<int>(after));
  TEST_ASSERT_GREATER_OR_EQUAL_INT32(before - kAllowedLoss, after);
}

}  // namespace

void setUp() {}
void tearDown() {}

/** @brief The encryption library of the board must give the known result. */
void test_key_derivation_is_correct() {
  nowtree::platform::MbedtlsCrypto crypto(&shortBreak);
  const uint8_t password[] = {'p', 'a', 's', 's', 'w', 'o', 'r', 'd'};
  const uint8_t salt[] = {'s', 'a', 'l', 't'};
  const uint8_t expected[] = {0xc5, 0xe4, 0x78, 0xd5, 0x92, 0x88, 0xc8, 0x41,
                              0xaa, 0x53, 0x0d, 0xb6, 0x84, 0x5c, 0x4c, 0x8d};
  uint8_t result[sizeof(expected)] = {};
  TEST_ASSERT_EQUAL(nowtree::Error::Ok,
                    crypto.deriveKey(password, sizeof(password), salt, sizeof(salt), 4096, result,
                                     sizeof(result)));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, result, sizeof(expected));
}

/** @brief Measures how long the first start and the next starts need for the key. */
void test_time_to_make_the_key() {
  const uint32_t normalMhz = getCpuFrequencyMhz();
  const uint32_t speeds[] = {80, 160, 240};
  for (const uint32_t mhz : speeds) {
    if (!setCpuFrequencyMhz(mhz) || getCpuFrequencyMhz() != mhz) {
      continue;  // Not every chip has 240 MHz.
    }
    clearStorage();
    nowtree::platform::NvsStorage storage(kStorageName);
    nowtree::platform::MbedtlsCrypto crypto(&shortBreak);
    nowtree::internal::NetworkKeys made = {};
    nowtree::internal::NetworkKeys loaded = {};
    uint32_t start = millis();
    const nowtree::Error first =
        nowtree::internal::loadNetworkKeys(crypto, storage, kNetworkName, kNetworkPassword, made);
    const uint32_t firstMs = millis() - start;
    start = millis();
    const nowtree::Error second =
        nowtree::internal::loadNetworkKeys(crypto, storage, kNetworkName, kNetworkPassword, loaded);
    const uint32_t secondMs = millis() - start;
    Serial.printf("MEASURED key at %u MHz: first start %u ms, next starts %u ms\n",
                  static_cast<unsigned>(mhz), static_cast<unsigned>(firstMs),
                  static_cast<unsigned>(secondMs));
    TEST_ASSERT_EQUAL(nowtree::Error::Ok, first);
    TEST_ASSERT_EQUAL(nowtree::Error::Ok, second);
    TEST_ASSERT_EQUAL_HEX32(made.networkId, loaded.networkId);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(made.key, loaded.key, sizeof(made.key));
    TEST_ASSERT_LESS_THAN_UINT32(firstMs, secondMs);
  }
  setCpuFrequencyMhz(normalMhz);
}

/** @brief Encrypts and opens a message of 200 bytes, and measures the time. */
void test_encryption() {
  constexpr int kRepeats = 200;
  const uint8_t key[nowtree::kKeyBytes] = {1, 2, 3};
  const uint8_t nonce[nowtree::kNonceBytes] = {4, 5, 6};
  const uint8_t header[16] = {7, 8, 9};
  uint8_t data[200] = {};
  uint8_t tag[nowtree::kTagBytes] = {};
  nowtree::platform::MbedtlsCrypto crypto;
  TEST_ASSERT_EQUAL(nowtree::Error::Ok, crypto.setKey(key));
  uint32_t encryptUs = 0;
  uint32_t decryptUs = 0;
  bool authentic = false;
  for (int i = 0; i < kRepeats; ++i) {
    memset(data, 0x5a, sizeof(data));
    uint32_t start = micros();
    TEST_ASSERT_EQUAL(nowtree::Error::Ok,
                      crypto.encrypt(nonce, header, sizeof(header), data, sizeof(data), tag));
    encryptUs += micros() - start;
    start = micros();
    TEST_ASSERT_EQUAL(nowtree::Error::Ok, crypto.decrypt(nonce, header, sizeof(header), data,
                                                         sizeof(data), tag, authentic));
    decryptUs += micros() - start;
    TEST_ASSERT_TRUE(authentic);
    TEST_ASSERT_EACH_EQUAL_HEX8(0x5a, data, sizeof(data));
  }
  Serial.printf("MEASURED message of 200 bytes at %u MHz: encrypt %u us, open %u us\n",
                static_cast<unsigned>(getCpuFrequencyMhz()),
                static_cast<unsigned>(encryptUs / kRepeats),
                static_cast<unsigned>(decryptUs / kRepeats));
  TEST_ASSERT_EQUAL(nowtree::Error::Ok,
                    crypto.encrypt(nonce, header, sizeof(header), data, sizeof(data), tag));
  // One wrong bit in the tag.
  tag[0] ^= 1;
  TEST_ASSERT_EQUAL(nowtree::Error::Ok, crypto.decrypt(nonce, header, sizeof(header), data,
                                                       sizeof(data), tag, authentic));
  TEST_ASSERT_FALSE(authentic);
}

/** @brief A saved value must be there for a new object, until it is deleted. */
void test_storage() {
  clearStorage();
  const uint32_t value = 0x12345678;
  uint32_t copy = 0;
  size_t size = 1;
  {
    nowtree::platform::NvsStorage storage(kStorageName);
    TEST_ASSERT_EQUAL(nowtree::Error::Ok, storage.read("value", &copy, sizeof(copy), size));
    TEST_ASSERT_EQUAL_UINT(0, size);
    TEST_ASSERT_EQUAL(nowtree::Error::Ok, storage.write("value", &value, sizeof(value)));
  }
  nowtree::platform::NvsStorage storage(kStorageName);
  TEST_ASSERT_EQUAL(nowtree::Error::Ok, storage.read("value", &copy, sizeof(copy), size));
  TEST_ASSERT_EQUAL_UINT(sizeof(value), size);
  TEST_ASSERT_EQUAL_HEX32(value, copy);
  TEST_ASSERT_EQUAL(nowtree::Error::PayloadTooLarge, storage.read("value", &copy, 1, size));
  TEST_ASSERT_EQUAL(nowtree::Error::Ok, storage.remove("value"));
  TEST_ASSERT_EQUAL(nowtree::Error::Ok, storage.remove("value"));
  TEST_ASSERT_EQUAL(nowtree::Error::Ok, storage.read("value", &copy, sizeof(copy), size));
  TEST_ASSERT_EQUAL_UINT(0, size);
}

/** @brief A node can start and stop again and again. */
void test_node_starts_and_stops() {
  nowtree::platform::NvsStorage storage(kStorageName);
  nowtree::NodeConfig config;
  fillConfig(config, storage);
  startAndStop<nowtree::Node>(config);
}

/** @brief A root without a router can start and stop again and again. */
void test_root_starts_and_stops() {
  nowtree::platform::NvsStorage storage(kStorageName);
  nowtree::RootConfig config;
  fillConfig(config, storage);
  startAndStop<nowtree::Root>(config);
}

void setup() {
  Serial.begin(115200);
  delay(2000);  // PlatformIO needs time to open the port.
  Serial.printf("MEASURED on %s, ESP-IDF %s\n", ESP.getChipModel(), ESP.getSdkVersion());
  UNITY_BEGIN();
  RUN_TEST(test_key_derivation_is_correct);
  RUN_TEST(test_time_to_make_the_key);
  RUN_TEST(test_encryption);
  RUN_TEST(test_storage);
  RUN_TEST(test_node_starts_and_stops);
  RUN_TEST(test_root_starts_and_stops);
  UNITY_END();
}

void loop() {}
