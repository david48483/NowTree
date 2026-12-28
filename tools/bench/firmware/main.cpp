/**
 * @file main.cpp
 * @brief The test program for a network of real boards. All boards run the same one.
 *
 * tools/bench/bench.py on a computer talks to it over USB. It tells each board what
 * to be, and reads the results. The board saves its settings, so it does the same
 * thing again after a restart, also without a computer.
 *
 * Commands, one in each line:
 *
 *     id                  print the address and the settings
 *     set role=node       off, node, root or router
 *     set hear=MAC,MAC    use only messages of these boards. Empty: use all
 *     set poor=MAC        every third message to this board fails. Empty: none
 *     set trick=replay    replay: after each message, send an old one again. password:
 *                         use a wrong password. Empty: no trick
 *     set wifi=HEX:HEX    name and password of the router. Empty: no router
 *     set mhz=80          speed of the processor
 *     restart             the new settings work after a restart
 *     load 5              the root sends this many commands in each second
 *     report              print the state now, and the links since the last report
 *     history             print the last changes again
 *     channel 11 5        role router: go off for 5 seconds and come back on channel 11.
 *                         With 0 seconds, the change is without a break
 *     memory              measure the memory of the library. Only with role=off
 *
 * Each line of the answer starts with "NT", a word, and then name=value pairs.
 * This file is not part of the library.
 */
#ifndef PIO_UNIT_TESTING

#include <Arduino.h>
#include <NowTree.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <esp_timer.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <mutex>
#include <string>
#include <vector>

#include "nowtree/platform/Esp32Radio.h"
#include "nowtree/platform/NvsStorage.h"

namespace {

constexpr char kNetworkName[] = "nowtree bench";
// Not a secret. These boards only talk to each other during a test.
constexpr char kNetworkPassword[] = "only for this test";
constexpr char kWrongPassword[] = "another test password";
constexpr uint32_t kReportMs = 10000;
constexpr uint32_t kStatusMs = 5000;
constexpr uint32_t kReceiveMs = 20;
constexpr size_t kMaxNodes = 32;
constexpr size_t kMaxLine = 400;

/** @brief The status of a node. The root prints it, so nodes need no USB cable. */
struct BenchStatus {
  uint32_t number;       ///< Goes up by one for each new status since the start.
  uint32_t uptimeS;      ///< Seconds since the start. It goes down after a restart.
  uint32_t freeBytes;    ///< Free memory now.
  uint32_t lowestBytes;  ///< Lowest free memory since the start.
};

// ---- Output ----

// Some boards have a USB chip, which is connected to the serial pins. Others use the
// USB port of the ESP32. The program writes to both, so it does not need to know.
#if ARDUINO_USB_CDC_ON_BOOT && ARDUINO_USB_MODE
#define BENCH_HAS_USB 1
HWCDC& usbPort = Serial;
HardwareSerial& pinPort = Serial0;
#elif CONFIG_IDF_TARGET_ESP32
// This chip has no USB port of its own, so all its boards have a USB chip.
#define BENCH_HAS_USB 0
HardwareSerial& pinPort = Serial;
#else
#error "Build this program with the bench- environments of platformio.ini."
#endif

SemaphoreHandle_t printMutex = nullptr;

/** @brief Prints one line to both ports. Any task may call it. */
void print(const char* format, ...) __attribute__((format(printf, 1, 2)));

void print(const char* format, ...) {
  static char line[kMaxLine];
  xSemaphoreTake(printMutex, portMAX_DELAY);
  va_list values;
  va_start(values, format);
  const int length = vsnprintf(line, sizeof(line) - 1, format, values);
  va_end(values);
  size_t size = length < 0 ? 0 : static_cast<size_t>(length);
  size = size > sizeof(line) - 2 ? sizeof(line) - 2 : size;
  line[size++] = '\n';
  pinPort.write(reinterpret_cast<const uint8_t*>(line), size);
#if BENCH_HAS_USB
  usbPort.write(reinterpret_cast<const uint8_t*>(line), size);
#endif
  xSemaphoreGive(printMutex);
}

/** @brief A MAC address as text, for one print() call. */
struct MacText {
  explicit MacText(const nowtree::MacAddress& address) { address.toText(text); }
  char text[nowtree::kMacTextBytes];
};

unsigned long number(uint64_t value) {
  return static_cast<unsigned long>(value);
}

// ---- Settings ----

struct Settings {
  String role;
  String hear;
  String poor;
  String trick;
  String wifi;
  uint32_t mhz;
} settings;

void loadSettings() {
  Preferences saved;
  saved.begin("nowtree_bench", false);
  // A new board is a node, so it needs only power after the program is on it.
  settings.role = saved.getString("role", "node");
  settings.hear = saved.getString("hear", "");
  settings.poor = saved.getString("poor", "");
  settings.trick = saved.getString("trick", "");
  settings.wifi = saved.getString("wifi", "");
  settings.mhz = saved.getString("mhz", "160").toInt();
  saved.end();
}

bool saveSetting(const String& name, const String& value) {
  if (name != "role" && name != "hear" && name != "poor" && name != "trick" && name != "wifi" &&
      name != "mhz") {
    return false;
  }
  Preferences saved;
  saved.begin("nowtree_bench", false);
  saved.putString(name.c_str(), value);
  const bool good = saved.getString(name.c_str(), "?") == value;
  saved.end();
  return good;
}

/** @brief Turns "6869" into "hi". Names and passwords can have any character. */
std::string fromHex(const String& hex) {
  std::string text;
  for (unsigned i = 0; i + 1 < hex.length(); i += 2) {
    text += static_cast<char>(strtoul(hex.substring(i, i + 2).c_str(), nullptr, 16));
  }
  return text;
}

nowtree::MacAddress ownAddress() {
  nowtree::MacAddress address = {};
  esp_read_mac(address.bytes, ESP_MAC_WIFI_STA);
  return address;
}

// ---- Radio of the test ----

/** @brief What this board measured on the way to one other board, since the last report. */
struct Link {
  nowtree::MacAddress other;  ///< The other board.
  uint32_t heard;             ///< Frames that arrived from it.
  int32_t rssiSum;            ///< Sum of their signals, for the average.
  int8_t weakest;             ///< The weakest of these signals.
  uint32_t sent;              ///< Frames only for it. ESP-NOW confirms these.
  uint32_t failed;            ///< Those that it did not confirm, after all tries of ESP-NOW.
  uint32_t sendUs;            ///< Time until ESP-NOW knew the result.
  uint32_t oneTryUs;          ///< The same time, if one try is always enough.
};

/**
 * @brief The normal radio, but it measures each link, and can drop messages.
 *
 * ESP-NOW tries again by itself, and does not tell how often. A send with more tries
 * takes longer, so the time shows it.
 *
 * In one room all boards hear each other, so every node would choose the root as its
 * parent. With a list of boards, this radio drops the messages of all others. This makes
 * a chain: the last node does not hear the root.
 */
class BenchRadio : public nowtree::IRadio, private nowtree::IRadioListener {
 public:
  /** @brief Adds a board to the list. Call it before begin(). An empty list means all. */
  void hear(const nowtree::MacAddress& address) { allowed_.push_back(address); }

  /**
   * @brief Makes the way to one board poor, but not the way back. Call it before begin().
   *
   * Every third message goes to an address that no board has. So ESP-NOW really tries, and
   * really fails.
   */
  void makePoor(const nowtree::MacAddress& address) { poor_ = address; }

  /**
   * @brief Sends old messages again. Call it before begin().
   *
   * They come from the right board, with the right bytes. So only the protection of the
   * library against repeated messages can stop them.
   */
  void repeatOld() { repeats_ = true; }

  /** @brief Tells how many old messages were sent again. */
  uint32_t repeated() const { return repeatedCount_; }

  /** @brief Copies the links, and starts to measure again. Returns their number. */
  size_t takeLinks(Link (&links)[kMaxNodes]) {
    const std::lock_guard<std::mutex> lock(mutex_);
    const size_t count = linkCount_;
    std::copy(links_, links_ + count, links);
    linkCount_ = 0;
    return count;
  }

  nowtree::Error begin(const nowtree::RadioSettings& radioSettings,
                       nowtree::IRadioListener& listener) override {
    listener_ = &listener;
    const nowtree::Error error = radio_.startWifi();
    return error == nowtree::Error::Ok ? radio_.begin(radioSettings, *this) : error;
  }
  void end() override {
    radio_.end();
    radio_.stopWifi();
  }
  nowtree::MacAddress address() const override { return radio_.address(); }
  uint16_t allowedChannels() const override { return radio_.allowedChannels(); }
  nowtree::Error setChannel(uint8_t channel) override { return radio_.setChannel(channel); }
  uint8_t channel() const override { return radio_.channel(); }
  nowtree::Error send(const nowtree::MacAddress& to, const uint8_t* data, size_t size) override {
    // Before the send, because the result can come before send() returns.
    startSend(to, size);
    save(to, data, size);
    if (!poor_.isZero() && to == poor_ && ++poorSends_ % 3 == 0) {
      // A local address. No ESP32 has one from the factory.
      return radio_.send(nowtree::MacAddress{{0x02, 0, 0, 0, 0, 0x01}}, data, size);
    }
    return radio_.send(to, data, size);
  }
  nowtree::Error broadcast(const uint8_t* data, size_t size) override {
    startSend(nowtree::MacAddress(), size);
    save(nowtree::MacAddress(), data, size);
    return radio_.broadcast(data, size);
  }

 private:
  /** @brief Finds the link to a board, or adds it. Returns null if the table is full. */
  Link* link(const nowtree::MacAddress& other) {
    for (size_t i = 0; i < linkCount_; ++i) {
      if (links_[i].other == other) {
        return &links_[i];
      }
    }
    if (linkCount_ == kMaxNodes) {
      return nullptr;
    }
    links_[linkCount_] = Link();
    links_[linkCount_].other = other;
    return &links_[linkCount_++];
  }

  /** @brief Saves a message, to send it again later. */
  void save(const nowtree::MacAddress& to, const uint8_t* data, size_t size) {
    if (repeats_ && size <= sizeof(OldFrame::data)) {
      OldFrame& place = old_[saved_ % kOldFrames];
      place.to = to;
      place.size = size;
      memcpy(place.data, data, size);
      ++saved_;
    }
  }

  /**
   * @brief Sends an old message. The library waits for its own result in this time, so it
   * does not send.
   */
  bool sendOld() {
    if (!repeats_ || saved_ < kOldFrames) {
      return false;
    }
    // The next place holds the oldest one.
    const OldFrame& frame = old_[saved_ % kOldFrames];
    const nowtree::Error error = frame.to.isZero() ? radio_.broadcast(frame.data, frame.size)
                                                   : radio_.send(frame.to, frame.data, frame.size);
    return error == nowtree::Error::Ok;
  }

  void startSend(const nowtree::MacAddress& to, size_t size) {
    const std::lock_guard<std::mutex> lock(mutex_);
    sendTo_ = to;
    sendBytes_ = size;
    sendStartUs_ = esp_timer_get_time();
  }

  bool isAllowed(const nowtree::MacAddress& from) const {
    return allowed_.empty() || std::find(allowed_.begin(), allowed_.end(), from) != allowed_.end();
  }

  void onFrame(const nowtree::RadioFrame& frame) override {
    if (!isAllowed(frame.from)) {
      return;
    }
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      Link* const from = link(frame.from);
      if (from != nullptr) {
        from->weakest = from->heard == 0 ? frame.rssi : std::min(from->weakest, frame.rssi);
        ++from->heard;
        from->rssiSum += frame.rssi;
      }
    }
    listener_->onFrame(frame);
  }

  void onSendDone(bool delivered) override {
    if (sendsOld_) {
      sendsOld_ = false;
      ++repeatedCount_;
      listener_->onSendDone(delivered_);
      return;
    }
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      Link* const to = sendTo_.isZero() ? nullptr : link(sendTo_);
      if (to != nullptr) {
        ++to->sent;
        to->failed += delivered ? 0 : 1;
        to->sendUs += static_cast<uint32_t>(esp_timer_get_time() - sendStartUs_);
        to->oneTryUs += kEmptyFrameUs + static_cast<uint32_t>(sendBytes_) * kByteUs;
      }
    }
    delivered_ = delivered;
    sendsOld_ = true;  // Before the send, because the result can come at once.
    if (!sendOld()) {
      sendsOld_ = false;
      listener_->onSendDone(delivered);
    }
  }

  // Old messages, to send them again. 40 messages are some seconds under load.
  static constexpr size_t kOldFrames = 40;
  struct OldFrame {
    nowtree::MacAddress to;  ///< Zero for a broadcast.
    size_t size;             ///< Number of bytes.
    uint8_t data[250];       ///< The message, as it was in the air.
  };

  // ESP-NOW sends 1 Mbit/s. A frame has 43 bytes more than the data. The rest is the start
  // of the frame (192 us), the wait before it (about 360 us) and the answer (314 us).
  static constexpr uint32_t kByteUs = 8;
  static constexpr uint32_t kEmptyFrameUs = 43 * kByteUs + 192 + 360 + 314;

  nowtree::platform::Esp32Radio radio_;
  std::vector<nowtree::MacAddress> allowed_;
  nowtree::MacAddress poor_ = {};
  uint32_t poorSends_ = 0;
  bool repeats_ = false;
  std::atomic<bool> sendsOld_{false};
  bool delivered_ = false;
  std::atomic<uint32_t> repeatedCount_{0};
  size_t saved_ = 0;
  OldFrame old_[kOldFrames] = {};
  nowtree::IRadioListener* listener_ = nullptr;
  std::mutex mutex_;  // For all below. The radio calls from another task.
  Link links_[kMaxNodes] = {};
  size_t linkCount_ = 0;
  nowtree::MacAddress sendTo_ = {};
  size_t sendBytes_ = 0;
  int64_t sendStartUs_ = 0;
};

/** @brief Reads an address like 24:6F:28:00:00:01. */
bool readAddress(const String& text, nowtree::MacAddress& address) {
  unsigned part[nowtree::kMacBytes] = {};
  if (sscanf(text.c_str(), "%x:%x:%x:%x:%x:%x", &part[0], &part[1], &part[2], &part[3], &part[4],
             &part[5]) != static_cast<int>(nowtree::kMacBytes)) {
    return false;
  }
  for (size_t i = 0; i < nowtree::kMacBytes; ++i) {
    address.bytes[i] = static_cast<uint8_t>(part[i]);
  }
  return true;
}

/** @brief Reads the hear and poor settings into the radio. */
bool fillRadio(BenchRadio& radio, const String& list, const String& poor) {
  nowtree::MacAddress poorAddress = {};
  if (poor.length() > 0 && !readAddress(poor, poorAddress)) {
    return false;
  }
  radio.makePoor(poorAddress);
  for (int start = 0; start < static_cast<int>(list.length());) {
    int end = list.indexOf(',', start);
    end = end < 0 ? list.length() : end;
    nowtree::MacAddress address = {};
    if (!readAddress(list.substring(start, end), address)) {
      return false;
    }
    radio.hear(address);
    start = end + 1;
  }
  return true;
}

// ---- Router ----

/**
 * @brief Makes this board a Wi-Fi router without internet. The root connects to it.
 *
 * So a test can change the channel of the router by itself.
 */
bool startRouter(uint8_t channel) {
  const int colon = settings.wifi.indexOf(':');
  if (colon <= 0) {
    return false;
  }
  const std::string name = fromHex(settings.wifi.substring(0, colon));
  const std::string password = fromHex(settings.wifi.substring(colon + 1));
  WiFi.persistent(false);
  return WiFi.softAP(name.c_str(), password.c_str(), channel);
}

/** @brief Moves the router to another channel. */
void moveRouter(uint8_t channel, uint32_t pauseS) {
  if (pauseS > 0) {
    WiFi.softAPdisconnect(true);
    delay(pauseS * 1000);
  }
  const bool good = startRouter(channel);
  const int now = static_cast<int>(WiFi.channel());
  print("NT router ok=%d channel=%d", good && now == channel ? 1 : 0, now);
}

// ---- Network ----

BenchRadio benchRadio;
nowtree::Node node;
nowtree::Root root;
bool isNode = false;
bool isRoot = false;
// Result of the start: starting, off, ok or failed. The computer asks for it, because a USB
// port of the ESP32 can miss the first lines after a restart.
const char* networkResult = "starting";

uint32_t statusNumber = 0;
uint32_t commandsGot = 0;
uint32_t commandsRepeated = 0;
uint32_t lastCommand = 0;

uint32_t loadPerSecond = 0;
uint32_t commandNumber = 0;
size_t nextTarget = 0;
uint32_t commandsRefused = 0;
// The result functions run in a task of the library.
std::atomic<uint32_t> commandsSent(0);
std::atomic<uint32_t> commandsConfirmed(0);
std::atomic<uint32_t> commandsFailed(0);

void printEvent(const nowtree::DiagnosticEvent& event, bool old) {
  print("NT event old=%d at=%lu type=%u reason=%u board=%s from=%u to=%u text=%s:%s", old ? 1 : 0,
        number(event.timeMs), static_cast<unsigned>(event.type),
        static_cast<unsigned>(event.reason), MacText(event.node).text, event.oldChannel,
        event.newChannel, nowtree::toString(event.type), nowtree::toString(event.reason));
}

void printHistory() {
  static nowtree::DiagnosticEvent events[nowtree::kHistorySize];
  const size_t count = isRoot ? root.history(events, nowtree::kHistorySize)
                              : node.history(events, nowtree::kHistorySize);
  for (size_t i = 0; i < count; ++i) {
    printEvent(events[i], true);
  }
  print("NT done command=history");
}

template <typename Config>
bool fillConfig(Config& config) {
  config.network.name = kNetworkName;
  config.network.password = settings.trick == "password" ? kWrongPassword : kNetworkPassword;
  if (settings.trick == "replay") {
    benchRadio.repeatOld();
  }
  config.platform.radio = &benchRadio;
  return fillRadio(benchRadio, settings.hear, settings.poor);
}

void startNetwork() {
  nowtree::Error error = nowtree::Error::Ok;
  const auto onDiagnostic = [](const nowtree::DiagnosticEvent& event) { printEvent(event, false); };
  if (settings.role == "node") {
    nowtree::NodeConfig config;
    node.onDiagnostic(onDiagnostic);
    error = fillConfig(config) ? node.begin(config) : nowtree::Error::InvalidConfig;
    isNode = error == nowtree::Error::Ok;
  } else if (settings.role == "root") {
    nowtree::RootConfig config;
    const bool good = fillConfig(config);
    const int colon = settings.wifi.indexOf(':');
    // The library allows no router together with another radio class. So with a router,
    // the root does not measure its links.
    if (colon > 0 && settings.hear.length() == 0) {
      config.platform.radio = nullptr;
      config.wifi.ssid = fromHex(settings.wifi.substring(0, colon));
      config.wifi.password = fromHex(settings.wifi.substring(colon + 1));
    }
    root.onDiagnostic(onDiagnostic);
    error = good ? root.begin(config) : nowtree::Error::InvalidConfig;
    isRoot = error == nowtree::Error::Ok;
  } else if (settings.role == "router") {
    networkResult = startRouter(1) ? "ok" : "failed";
    return;
  } else {
    networkResult = "off";
    return;
  }
  networkResult = error == nowtree::Error::Ok ? "ok" : "failed";
  print("NT begin ok=%d after=%lu text=%s", error == nowtree::Error::Ok ? 1 : 0, number(millis()),
        nowtree::toString(error));
}

void setNextStatus() {
  BenchStatus status;
  status.number = ++statusNumber;
  status.uptimeS = static_cast<uint32_t>(esp_timer_get_time() / 1000000);
  status.freeBytes = ESP.getFreeHeap();
  status.lowestBytes = ESP.getMinFreeHeap();
  node.setStatus(&status, sizeof(status));
}

/** @brief Sends one command to the next node that is online. */
void sendCommand() {
  static nowtree::TopologyEntry nodes[kMaxNodes];
  size_t count = root.topology(nodes, kMaxNodes);
  count = count < kMaxNodes ? count : kMaxNodes;
  for (size_t i = 0; i < count; ++i) {
    const nowtree::TopologyEntry& target = nodes[(nextTarget + i) % count];
    if (!target.online) {
      continue;
    }
    nextTarget = (nextTarget + i + 1) % count;
    static const uint32_t start = esp_random() << 24;
    const uint32_t id = start | ++commandNumber;
    const nowtree::Error error =
        root.send(target.id, &id, sizeof(id), [](nowtree::Delivery result) {
          ++(result == nowtree::Delivery::Acknowledged ? commandsConfirmed : commandsFailed);
        });
    if (error == nowtree::Error::Ok) {
      ++commandsSent;
    } else {
      ++commandsRefused;
    }
    return;
  }
}

void readNetwork() {
  if (isRoot) {
    static nowtree::StatusEvent event;
    while (root.receive(event, kReceiveMs)) {
      BenchStatus status = {};
      if (event.size == sizeof(status)) {
        memcpy(&status, event.data, sizeof(status));
        print("NT status from=%s number=%lu uptime=%lu free=%lu lowest=%lu",
              MacText(event.from).text, number(status.number), number(status.uptimeS),
              number(status.freeBytes), number(status.lowestBytes));
      }
    }
  } else if (isNode) {
    static nowtree::Command command;
    while (node.receive(command, kReceiveMs)) {
      uint32_t id = 0;
      if (command.size == sizeof(id)) {
        memcpy(&id, command.data, sizeof(id));
        ++commandsGot;
        // The highest byte is new after each restart of the root. Without a restart, the
        // numbers only go up.
        commandsRepeated += id >> 24 == lastCommand >> 24 && id <= lastCommand ? 1 : 0;
        lastCommand = id;
      }
    }
  } else {
    delay(kReceiveMs);
  }
}

// ---- Reports ----

/** @brief Prints how long each task worked since the last call. */
void printProcessorTime(uint32_t frames) {
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS && CONFIG_FREERTOS_USE_TRACE_FACILITY
  static TaskStatus_t tasks[40];
  static uint32_t before[3] = {};
  static uint32_t framesBefore = 0;
  static int64_t timeBefore = 0;
  const char* const names[3] = {"nowtree", "nowtree-user", "wifi"};
  uint32_t used[3] = {};
  uint32_t stack[3] = {};
  const UBaseType_t count = uxTaskGetSystemState(tasks, 40, nullptr);
  const int64_t now = esp_timer_get_time();
  for (UBaseType_t i = 0; i < count; ++i) {
    for (int k = 0; k < 3; ++k) {
      if (strcmp(tasks[i].pcTaskName, names[k]) == 0) {
        used[k] = static_cast<uint32_t>(tasks[i].ulRunTimeCounter);
        stack[k] = tasks[i].usStackHighWaterMark;
      }
    }
  }
  if (timeBefore != 0) {
    print("NT cpu mhz=%lu period=%lu frames=%lu network=%lu user=%lu wifi=%lu",
          number(settings.mhz), number(now - timeBefore), number(frames - framesBefore),
          number(used[0] - before[0]), number(used[1] - before[1]), number(used[2] - before[2]));
    print("NT stack network=%lu user=%lu", number(stack[0]), number(stack[1]));
  }
  memcpy(before, used, sizeof(before));
  framesBefore = frames;
  timeBefore = now;
#else
  // Arduino core 2 does not measure the time of tasks.
  static_cast<void>(frames);
#endif
}

/** @brief Prints the parent of each node. The root knows it also without a USB cable. */
void printRoutes() {
  static nowtree::TopologyEntry nodes[kMaxNodes];
  const size_t count = std::min(root.topology(nodes, kMaxNodes), kMaxNodes);
  for (size_t i = 0; i < count; ++i) {
    print("NT route node=%s parent=%s distance=%u online=%d age=%lu", MacText(nodes[i].id).text,
          MacText(nodes[i].parent).text, nodes[i].distance, nodes[i].online ? 1 : 0,
          number(nodes[i].statusAgeMs));
  }
}

/** @brief Prints what the radio measured since the last call. */
void printLinks() {
  static Link links[kMaxNodes];
  const size_t count = benchRadio.takeLinks(links);
  for (size_t i = 0; i < count; ++i) {
    const Link& link = links[i];
    print("NT link other=%s heard=%lu rssi=%ld weakest=%d sent=%lu failed=%lu time=%lu one=%lu",
          MacText(link.other).text, number(link.heard),
          link.heard == 0 ? 0L : static_cast<long>(link.rssiSum) / static_cast<long>(link.heard),
          link.weakest, number(link.sent), number(link.failed), number(link.sendUs),
          number(link.oneTryUs));
  }
}

void printReport() {
  nowtree::Stats stats;
  const char* state = "Off";
  nowtree::MacAddress parent = {};
  uint8_t distance = 0;
  uint8_t channel = 0;
  bool good = false;
  if (isNode) {
    stats = node.stats();
    state = nowtree::toString(node.state());
    good = node.state() == nowtree::NodeState::Connected;
    parent = node.parent();
    distance = node.distance();
    channel = node.channel();
  } else if (isRoot) {
    stats = root.stats();
    state = nowtree::toString(root.state());
    good = root.state() == nowtree::RootState::Running;
    parent = root.parent();
    distance = root.distance();
    channel = root.channel();
  }
  print(
      "NT state role=%s uptime=%lu good=%d parent=%s distance=%u channel=%u free=%lu lowest=%lu "
      "text=%s",
      settings.role.c_str(), number(esp_timer_get_time() / 1000000), good ? 1 : 0,
      MacText(parent).text, distance, channel, number(ESP.getFreeHeap()),
      number(ESP.getMinFreeHeap()), state);
  print("NT frames sent=%lu failed=%lu received=%lu rejected=%lu dropped=%lu",
        number(stats.sentFrames), number(stats.failedFrames), number(stats.receivedFrames),
        number(stats.rejectedFrames), number(stats.droppedEvents));
  if (isRoot) {
    print("NT commands sent=%lu confirmed=%lu failed=%lu refused=%lu", number(commandsSent),
          number(commandsConfirmed), number(commandsFailed), number(commandsRefused));
  } else if (isNode) {
    print("NT commands got=%lu repeated=%lu", number(commandsGot), number(commandsRepeated));
  }
  if (settings.trick == "replay") {
    print("NT replay count=%lu", number(benchRadio.repeated()));
  }
  if (isRoot) {
    printRoutes();
  }
  printLinks();
  printProcessorTime(stats.sentFrames + stats.receivedFrames);
}

// ---- Memory ----

/** @brief Prints how much memory one object takes while it runs. */
template <typename Device, typename Config>
void measure(const char* what, unsigned nodes, const Config& config) {
  const uint32_t before = ESP.getFreeHeap();
  uint32_t during = 0;
  nowtree::Error error;
  {
    Device device;
    error = device.begin(config);
    delay(500);
    during = ESP.getFreeHeap();
    device.end();
  }
  delay(200);
  print("NT memory what=%s nodes=%u ok=%d used=%ld left=%lu largest=%lu after=%ld", what, nodes,
        error == nowtree::Error::Ok ? 1 : 0, static_cast<long>(before) - static_cast<long>(during),
        number(during), number(ESP.getMaxAllocHeap()),
        static_cast<long>(before) - static_cast<long>(ESP.getFreeHeap()));
}

void measureMemory() {
  if (isNode || isRoot) {
    print("NT error text=Set role=off and restart before this test.");
    return;
  }
  // Other names in the flash memory, so that the saved counter does not change.
  nowtree::platform::NvsStorage storage("nowtree_test");
  nowtree::NodeConfig nodeConfig;
  nodeConfig.network.name = kNetworkName;
  nodeConfig.network.password = kNetworkPassword;
  nodeConfig.platform.storage = &storage;
  nowtree::RootConfig rootConfig;
  rootConfig.network = nodeConfig.network;
  rootConfig.platform.storage = &storage;
  {
    // ESP-IDF keeps some memory after the first start. Do not count it.
    nowtree::Node first;
    first.begin(nodeConfig);
    delay(200);
  }
  delay(200);
  const uint32_t before = ESP.getFreeHeap();
  {
    nowtree::platform::Esp32Radio radio;
    const nowtree::Error error = radio.startWifi();
    delay(200);
    const uint32_t during = ESP.getFreeHeap();
    print("NT memory what=wifi nodes=0 ok=%d used=%ld left=%lu largest=%lu after=0",
          error == nowtree::Error::Ok ? 1 : 0,
          static_cast<long>(before) - static_cast<long>(during), number(during),
          number(ESP.getMaxAllocHeap()));
  }
  delay(200);
  measure<nowtree::Node>("node", 0, nodeConfig);
  for (const uint16_t nodes : {20, 100, 320}) {
    rootConfig.maxNodes = nodes;
    measure<nowtree::Root>("root", nodes, rootConfig);
  }
  print("NT done command=memory");
}

// ---- Commands of the computer ----

void printId() {
  print(
      "NT id mac=%s chip=%s arduino=%d.%d.%d idf=%s library=%s role=%s network=%s "
      "mhz=%lu hear=%s router=%d reset=%d uptime=%lu",
      MacText(ownAddress()).text, ESP.getChipModel(), ESP_ARDUINO_VERSION_MAJOR,
      ESP_ARDUINO_VERSION_MINOR, ESP_ARDUINO_VERSION_PATCH, ESP.getSdkVersion(), NOWTREE_VERSION,
      settings.role.c_str(), networkResult, number(settings.mhz),
      settings.hear.length() > 0 ? settings.hear.c_str() : "all", settings.wifi.length() > 0,
      static_cast<int>(esp_reset_reason()), number(esp_timer_get_time() / 1000000));
}

void handleLine(const String& line) {
  if (line == "id") {
    printId();
  } else if (line.startsWith("set ")) {
    const int equal = line.indexOf('=');
    const String name = line.substring(4, equal < 0 ? line.length() : equal);
    const bool good = equal > 0 && saveSetting(name, line.substring(equal + 1));
    // The value is not printed, because it can be a password.
    print("NT saved name=%s ok=%d", name.c_str(), good ? 1 : 0);
  } else if (line == "restart") {
    print("NT done command=restart");
    pinPort.flush();
    delay(100);
    ESP.restart();
  } else if (line.startsWith("load ")) {
    loadPerSecond = line.substring(5).toInt();
    print("NT done command=load");
  } else if (line == "report") {
    printReport();
    print("NT done command=report");
  } else if (line.startsWith("channel ") && settings.role == "router") {
    unsigned channel = 0;
    unsigned pauseS = 0;
    sscanf(line.c_str(), "channel %u %u", &channel, &pauseS);
    moveRouter(static_cast<uint8_t>(channel), pauseS);
  } else if (line == "history") {
    printHistory();
  } else if (line == "memory") {
    measureMemory();
  } else if (line.length() > 0) {
    print("NT error text=Unknown command.");
  }
}

/** @brief Collects the characters of one port, and runs each full line. */
void readPort(Stream& port, String& line) {
  while (port.available() > 0) {
    const char letter = static_cast<char>(port.read());
    if (letter == '\n' || letter == '\r') {
      const String full = line;
      line = "";
      handleLine(full);
    } else if (line.length() < kMaxLine) {
      line += letter;
    }
  }
}

}  // namespace

void setup() {
  printMutex = xSemaphoreCreateMutex();
  pinPort.setRxBufferSize(1024);
  pinPort.begin(115200);
#if BENCH_HAS_USB
  usbPort.setRxBufferSize(1024);
  usbPort.setTxBufferSize(2048);
  usbPort.begin();
  // Without a computer on this port, a line must not stop the program for long.
  usbPort.setTxTimeoutMs(10);
#endif
  loadSettings();
  setCpuFrequencyMhz(settings.mhz);
  settings.mhz = getCpuFrequencyMhz();
  delay(500);
  print("NT boot reset=%d", static_cast<int>(esp_reset_reason()));
  printId();
  startNetwork();
}

void loop() {
  static String pinLine;
  static uint32_t lastReport = 0;
  static uint32_t lastStatus = 0;
  static uint32_t lastCommandMs = 0;
  readPort(pinPort, pinLine);
#if BENCH_HAS_USB
  static String usbLine;
  readPort(usbPort, usbLine);
#endif
  readNetwork();
  const uint32_t now = millis();
  if (isNode && (statusNumber == 0 || now - lastStatus >= kStatusMs)) {
    lastStatus = now;
    setNextStatus();
  }
  if (isRoot && loadPerSecond > 0 && now - lastCommandMs >= 1000 / loadPerSecond) {
    lastCommandMs = now;
    sendCommand();
  }
  if ((isNode || isRoot) && now - lastReport >= kReportMs) {
    lastReport = now;
    printReport();
  }
}

#endif
