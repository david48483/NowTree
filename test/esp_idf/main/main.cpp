/**
 * @file main.cpp
 * @brief Tests the library in a program that has only ESP-IDF.
 *
 * It uses the NVS namespace nowtree_test, so it does not change the network keys
 * and the counter that a program saved on this board.
 */
#include <NowTree.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <nvs_flash.h>
#include <sdkconfig.h>
#include <unity.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "nowtree/internal/Os.h"
#include "nowtree/platform/MbedtlsCrypto.h"
#include "nowtree/platform/NvsStorage.h"

using nowtree::Error;
using nowtree::MacAddress;
using nowtree::platform::MbedtlsCrypto;
using nowtree::platform::NvsStorage;

namespace {

constexpr char kStorageName[] = "nowtree_test";
constexpr int kMaxRadios = 2;
constexpr size_t kMaxFrameBytes = 250;

/** @brief Lets the watchdog task run. */
void shortBreak() {
  vTaskDelay(1);
}

/**
 * @brief A radio made of memory. All radios in this program hear each other.
 *
 * One task moves the frames, like the Wi-Fi task on a real board.
 */
class MemoryRadio : public nowtree::IRadio {
 public:
  /** @brief Makes a radio with its own address. */
  explicit MemoryRadio(uint8_t number) : address_{{2, 0, 0, 0, 0, number}} {
    radios_[number] = this;
  }

  /** @brief Starts the task that moves the frames. */
  static void startAir() {
    queue_ = xQueueCreate(8, sizeof(Item));
    TEST_ASSERT_NOT_NULL(queue_);
    TEST_ASSERT_EQUAL(pdPASS, xTaskCreate(&MemoryRadio::run, "air", 4096, nullptr, 20, nullptr));
  }

  Error begin(const nowtree::RadioSettings& settings, nowtree::IRadioListener& listener) override {
    const nowtree::internal::Lock lock(mutex());
    channel_ = settings.channel;
    listener_ = &listener;
    return Error::Ok;
  }
  void end() override {
    const nowtree::internal::Lock lock(mutex());
    listener_ = nullptr;
  }
  MacAddress address() const override { return address_; }
  uint16_t allowedChannels() const override { return 0x3FFE; }
  Error setChannel(uint8_t channel) override {
    channel_ = channel;
    return Error::Ok;
  }
  uint8_t channel() const override { return channel_; }
  Error send(const MacAddress& to, const uint8_t* data, size_t size) override {
    return put(to, false, data, size);
  }
  Error broadcast(const uint8_t* data, size_t size) override {
    return put(MacAddress(), true, data, size);
  }

 private:
  struct Item {
    MemoryRadio* from;
    MacAddress to;
    bool broadcast;
    size_t size;
    uint8_t data[kMaxFrameBytes];
  };

  static nowtree::internal::Mutex& mutex() {
    static nowtree::internal::Mutex mutex;
    return mutex;
  }

  Error put(const MacAddress& to, bool broadcast, const uint8_t* data, size_t size) {
    if (size > kMaxFrameBytes) {
      return Error::PayloadTooLarge;
    }
    Item item = {this, to, broadcast, size, {}};
    memcpy(item.data, data, size);
    return xQueueSend(queue_, &item, 0) == pdTRUE ? Error::Ok : Error::QueueFull;
  }

  static void run(void*) {
    static Item item;
    while (true) {
      xQueueReceive(queue_, &item, portMAX_DELAY);
      vTaskDelay(1);
      const nowtree::internal::Lock lock(mutex());
      if (item.from->listener_ == nullptr) {
        continue;
      }
      bool delivered = item.broadcast;
      for (MemoryRadio* radio : radios_) {
        if (radio == nullptr || radio == item.from || radio->listener_ == nullptr ||
            radio->channel_ != item.from->channel_ ||
            (!item.broadcast && !(radio->address_ == item.to))) {
          continue;
        }
        nowtree::RadioFrame frame = {};
        frame.from = item.from->address_;
        frame.broadcast = item.broadcast;
        frame.data = item.data;
        frame.size = item.size;
        frame.rssi = -40;
        frame.channel = radio->channel_;
        radio->listener_->onFrame(frame);
        delivered = true;
      }
      item.from->listener_->onSendDone(delivered);
    }
  }

  static MemoryRadio* radios_[kMaxRadios];
  static QueueHandle_t queue_;
  MacAddress address_;
  nowtree::IRadioListener* listener_ = nullptr;
  std::atomic<uint8_t> channel_{1};
};

MemoryRadio* MemoryRadio::radios_[kMaxRadios] = {};
QueueHandle_t MemoryRadio::queue_ = nullptr;

/** @brief Fills the settings that a node and a root share. */
void fillConfig(nowtree::CommonConfig& config, nowtree::IStorage& storage) {
  config.network.name = "board test";
  config.network.password = "only for this test";
  config.platform.storage = &storage;
}

/** @brief The encryption library of the board must give the known key. */
void test_key_derivation_is_correct() {
  MbedtlsCrypto crypto(&shortBreak);
  const uint8_t password[] = {'p', 'a', 's', 's', 'w', 'o', 'r', 'd'};
  const uint8_t salt[] = {'s', 'a', 'l', 't'};
  const uint8_t expected[] = {0xc5, 0xe4, 0x78, 0xd5, 0x92, 0x88, 0xc8, 0x41,
                              0xaa, 0x53, 0x0d, 0xb6, 0x84, 0x5c, 0x4c, 0x8d};
  uint8_t result[sizeof(expected)] = {};
  const int64_t start = esp_timer_get_time();
  TEST_ASSERT_EQUAL(Error::Ok, crypto.deriveKey(password, sizeof(password), salt, sizeof(salt),
                                                4096, result, sizeof(result)));
  printf("MEASURED 4096 rounds for a key: %d ms\n",
         static_cast<int>((esp_timer_get_time() - start) / 1000));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, result, sizeof(expected));
}

/** @brief NIST SP 800-38C, example 3. It has the same nonce and tag sizes as NowTree. */
void test_encryption_is_correct() {
  uint8_t key[nowtree::kKeyBytes];
  uint8_t nonce[nowtree::kNonceBytes];
  uint8_t header[20];
  uint8_t data[24];
  uint8_t plain[24];
  for (size_t i = 0; i < sizeof(key); ++i) {
    key[i] = static_cast<uint8_t>(0x40 + i);
  }
  for (size_t i = 0; i < sizeof(nonce); ++i) {
    nonce[i] = static_cast<uint8_t>(0x10 + i);
  }
  for (size_t i = 0; i < sizeof(header); ++i) {
    header[i] = static_cast<uint8_t>(i);
  }
  for (size_t i = 0; i < sizeof(data); ++i) {
    plain[i] = data[i] = static_cast<uint8_t>(0x20 + i);
  }
  const uint8_t expected[24] = {0xe3, 0xb2, 0x01, 0xa9, 0xf5, 0xb7, 0x1a, 0x7a,
                                0x9b, 0x1c, 0xea, 0xec, 0xcd, 0x97, 0xe7, 0x0b,
                                0x61, 0x76, 0xaa, 0xd9, 0xa4, 0x42, 0x8a, 0xa5};
  const uint8_t expectedTag[8] = {0x48, 0x43, 0x92, 0xfb, 0xc1, 0xb0, 0x99, 0x51};
  MbedtlsCrypto crypto;
  uint8_t tag[nowtree::kTagBytes];
  bool authentic = false;
  TEST_ASSERT_EQUAL(Error::Ok, crypto.setKey(key));
  TEST_ASSERT_EQUAL(Error::Ok,
                    crypto.encrypt(nonce, header, sizeof(header), data, sizeof(data), tag));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, data, sizeof(data));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expectedTag, tag, sizeof(tag));
  TEST_ASSERT_EQUAL(
      Error::Ok, crypto.decrypt(nonce, header, sizeof(header), data, sizeof(data), tag, authentic));
  TEST_ASSERT_TRUE(authentic);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(plain, data, sizeof(data));
}

/** @brief Every size must come back, and one wrong bit must be found. */
void test_changed_messages_are_rejected() {
  static uint8_t data[1470];
  const uint8_t key[nowtree::kKeyBytes] = {1, 2, 3};
  const uint8_t nonce[nowtree::kNonceBytes] = {4, 5, 6};
  const uint8_t header[16] = {7, 8, 9};
  uint8_t tag[nowtree::kTagBytes] = {};
  MbedtlsCrypto crypto;
  TEST_ASSERT_EQUAL(Error::Ok, crypto.setKey(key));
  for (const size_t size : {0, 1, 15, 16, 17, 211, 1470}) {
    bool authentic = false;
    memset(data, 0x5a, sizeof(data));
    TEST_ASSERT_EQUAL(Error::Ok, crypto.encrypt(nonce, header, sizeof(header), data, size, tag));
    TEST_ASSERT_EQUAL(Error::Ok,
                      crypto.decrypt(nonce, header, sizeof(header), data, size, tag, authentic));
    TEST_ASSERT_TRUE(authentic);
    TEST_ASSERT_EACH_EQUAL_HEX8(0x5a, data, sizeof(data));
    TEST_ASSERT_EQUAL(Error::Ok, crypto.encrypt(nonce, header, sizeof(header), data, size, tag));
    tag[7] ^= 1;
    TEST_ASSERT_EQUAL(Error::Ok,
                      crypto.decrypt(nonce, header, sizeof(header), data, size, tag, authentic));
    TEST_ASSERT_FALSE(authentic);
  }
}

/** @brief A root and a node connect. Then a status and a command arrive. */
void test_root_and_node_talk() {
  static MemoryRadio rootRadio(0);
  static MemoryRadio nodeRadio(1);
  MemoryRadio::startAir();
  NvsStorage rootStorage("nowtree_testr");
  NvsStorage nodeStorage(kStorageName);
  static nowtree::Root root;
  static nowtree::Node node;
  nowtree::RootConfig rootConfig;
  nowtree::NodeConfig nodeConfig;
  fillConfig(rootConfig, rootStorage);
  fillConfig(nodeConfig, nodeStorage);
  rootConfig.platform.radio = &rootRadio;
  nodeConfig.platform.radio = &nodeRadio;
  static std::atomic<uint32_t> command;
  command = 0;
  node.onCommand([](const nowtree::Command& received) {
    uint32_t value = 0;
    if (received.size == sizeof(value)) {
      memcpy(&value, received.data, sizeof(value));
    }
    command = value;
  });
  const uint32_t value = 0x12345678;
  TEST_ASSERT_EQUAL(Error::Ok, root.begin(rootConfig));
  TEST_ASSERT_EQUAL(Error::Ok, node.begin(nodeConfig));
  TEST_ASSERT_EQUAL(Error::Ok, node.setStatus(&value, sizeof(value)));
  static nowtree::StatusEvent event;
  TEST_ASSERT_TRUE_MESSAGE(root.receive(event, 60000), "No status arrived.");
  TEST_ASSERT_TRUE(event.from == nodeRadio.address());
  TEST_ASSERT_EQUAL_UINT(sizeof(value), event.size);
  TEST_ASSERT_EQUAL_MEMORY(&value, event.data, sizeof(value));
  TEST_ASSERT_EQUAL(Error::Ok, root.send(event.from, &value, sizeof(value)));
  for (int i = 0; i < 100 && command != value; ++i) {
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  TEST_ASSERT_EQUAL_HEX32(value, command);
  node.end();
  root.end();
}

#if CONFIG_NOWTREE_TEST_WIFI
/** @brief Starts and stops an object many times with the real Wi-Fi. No memory may be lost. */
template <typename Device, typename Config>
void startAndStop() {
  NvsStorage storage(kStorageName);
  Config config;
  fillConfig(config, storage);
  static Device device;
  uint32_t before = 0;
  for (int i = 0; i < 105; ++i) {
    if (i == 5) {  // The first starts take some memory that ESP-IDF keeps.
      vTaskDelay(pdMS_TO_TICKS(200));
      before = esp_get_free_heap_size();
    }
    TEST_ASSERT_EQUAL(Error::Ok, device.begin(config));
    vTaskDelay(pdMS_TO_TICKS(20));
    device.end();
  }
  vTaskDelay(pdMS_TO_TICKS(200));
  const uint32_t after = esp_get_free_heap_size();
  printf("MEASURED 100 starts and stops: free memory %u -> %u bytes\n",
         static_cast<unsigned>(before), static_cast<unsigned>(after));
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(before, after + 512);
}

void test_node_starts_and_stops() {
  startAndStop<nowtree::Node, nowtree::NodeConfig>();
}

void test_root_starts_and_stops() {
  startAndStop<nowtree::Root, nowtree::RootConfig>();
}
#endif

}  // namespace

extern "C" void setUp() {}
extern "C" void tearDown() {}

extern "C" void app_main() {
  printf("ESP-IDF %s\n", esp_get_idf_version());
  UNITY_BEGIN();
  RUN_TEST(test_key_derivation_is_correct);
  RUN_TEST(test_encryption_is_correct);
  RUN_TEST(test_changed_messages_are_rejected);
  RUN_TEST(test_root_and_node_talk);
#if CONFIG_NOWTREE_TEST_WIFI
  RUN_TEST(test_node_starts_and_stops);
  RUN_TEST(test_root_starts_and_stops);
#endif
  UNITY_END();
}
