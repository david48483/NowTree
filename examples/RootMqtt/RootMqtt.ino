// A root that sends each status to an MQTT server.
//
// What to change:
// 1. Copy secrets.example.h to secrets.h, and fill in the network, the router and the server.
// 2. Use the same Status as in your node sketch, and change publish() to match.
//
// Use one root in a network. Put BasicNode on the other boards.
//
// The upload has a task of its own, so slow internet does not stop the network. While there is
// no internet, the sketch keeps the last status of each node and sends it later.
#include <NowTree.h>
#include <mqtt_client.h>  // The MQTT client of Espressif. It comes with the ESP32 boards package.

#include <atomic>
#include <cstring>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

const size_t kMaxNodes = 32;

// What each node reports. All boards must use the same struct.
struct Status {
  uint32_t uptimeSeconds;
  uint32_t freeHeapBytes;
};

// The last status of one node. waiting is true until it was given to the MQTT client.
struct Upload {
  nowtree::MacAddress id;
  Status status;
  bool waiting;
};

nowtree::Root root;
esp_mqtt_client_handle_t mqtt = nullptr;
std::atomic<bool> mqttConnected(false);
TaskHandle_t uploadTask = nullptr;

// loop() writes uploads and the upload task reads it. Take the lock before you use it.
Upload uploads[kMaxNodes];
size_t uploadCount = 0;
SemaphoreHandle_t uploadLock = nullptr;

// Runs in the task of the MQTT client. The client connects again by itself.
void handleMqttEvent(void*, esp_event_base_t, int32_t eventId, void*) {
  if (eventId == MQTT_EVENT_CONNECTED) {
    Serial.println("MQTT is connected");
    mqttConnected = true;
    xTaskNotifyGive(uploadTask);  // Send what waited.
  } else if (eventId == MQTT_EVENT_DISCONNECTED) {
    Serial.println("MQTT is not connected");
    mqttConnected = false;
  }
}

// Sends one status, for example to nowtree/24:6F:28:01:02:03/status. Can take seconds.
bool publish(const Upload& upload) {
  char id[nowtree::kMacTextBytes];
  upload.id.toText(id);
  char topic[48];
  snprintf(topic, sizeof(topic), "nowtree/%s/status", id);
  char text[80];
  snprintf(text, sizeof(text), "{\"uptimeSeconds\":%lu,\"freeHeapBytes\":%lu}",
           static_cast<unsigned long>(upload.status.uptimeSeconds),
           static_cast<unsigned long>(upload.status.freeHeapBytes));
  // Quality 1: the client sends it again until the server confirms.
  return esp_mqtt_client_publish(mqtt, topic, text, 0, 1, 0) >= 0;
}

// Copies the next waiting status, so that the lock is free during the slow upload.
bool takeWaiting(Upload& upload) {
  bool found = false;
  xSemaphoreTake(uploadLock, portMAX_DELAY);
  for (size_t i = 0; i < uploadCount && !found; ++i) {
    if (uploads[i].waiting) {
      upload = uploads[i];
      uploads[i].waiting = false;
      found = true;
    }
  }
  xSemaphoreGive(uploadLock);
  return found;
}

// Saves a status for the upload task. A new status replaces the old one of the same node.
// With onlyIfEmpty, a newer status that already waits is kept.
void saveForUpload(const nowtree::MacAddress& id, const Status& status, bool onlyIfEmpty) {
  xSemaphoreTake(uploadLock, portMAX_DELAY);
  size_t i = 0;
  while (i < uploadCount && uploads[i].id != id) {
    ++i;
  }
  if (i == uploadCount && uploadCount < kMaxNodes) {
    uploads[uploadCount++] = {id, status, false};
  }
  if (i < uploadCount && !(onlyIfEmpty && uploads[i].waiting)) {
    uploads[i] = {id, status, true};
  }
  xSemaphoreGive(uploadLock);
}

void runUploads(void*) {
  for (;;) {
    // Sleeps until there is a new status, or until MQTT is connected.
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    Upload upload;
    while (mqttConnected && takeWaiting(upload)) {
      if (!publish(upload)) {
        saveForUpload(upload.id, upload.status, true);
        break;  // Try again with the next status, or when MQTT is connected again.
      }
    }
  }
}

void startMqtt() {
  esp_mqtt_client_config_t config = {};
#if ESP_IDF_VERSION_MAJOR >= 5
  config.broker.address.uri = MQTT_URI;
#else
  config.uri = MQTT_URI;
#endif
  mqtt = strlen(MQTT_URI) > 0 ? esp_mqtt_client_init(&config) : nullptr;
  if (mqtt == nullptr) {
    Serial.println("MQTT did not start. Check MQTT_URI in secrets.h.");
    return;
  }
  esp_mqtt_client_register_event(mqtt, MQTT_EVENT_ANY, handleMqttEvent, nullptr);
  esp_mqtt_client_start(mqtt);
}

void setup() {
  Serial.begin(115200);

  nowtree::RootConfig config;
  config.network.name = MESH_NAME;
  config.network.password = MESH_PASSWORD;
  config.wifi.ssid = WIFI_SSID;
  config.wifi.password = WIFI_PASSWORD;
  config.maxNodes = kMaxNodes;
  // A router on channel 12 or 13 needs your country, for example:
  // config.radio.countryCode = "IL";

  const nowtree::Error error = root.begin(config);
  if (error != nowtree::Error::Ok) {
    const nowtree::ConfigCheck check = config.validate();
    Serial.printf("The root did not start. %s %s %s\n", nowtree::toString(error), check.field,
                  check.message);
    return;
  }

  uploadLock = xSemaphoreCreateMutex();
  xTaskCreate(runUploads, "uploads", 4096, nullptr, 1, &uploadTask);
  // The library connects to the router. The MQTT client tries again until that is done.
  startMqtt();
}

void loop() {
  // A status event is large, so it is static and not on the stack.
  static nowtree::StatusEvent event;

  if (!root.receive(event, nowtree::kWaitForever)) {
    delay(1000);  // The root is not running.
    return;
  }
  Status status;
  if (event.size != sizeof(status)) {
    Serial.println("A status has the wrong size. Use the same Status in all sketches.");
    return;
  }
  memcpy(&status, event.data, sizeof(status));
  saveForUpload(event.from, status, false);
  xTaskNotifyGive(uploadTask);
}
