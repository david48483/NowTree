// A root: it prints the status of each node, and tells when a node comes or goes.
//
// Set the network name and the password with "idf.py menuconfig", under "NowTree example".
// There you can also set a router. Without one, the network works alone.
// Use one root in a network. Put basic_node on the other boards.
#include <NowTree.h>
#include <esp_log.h>

#include <cinttypes>
#include <cstring>

static const char* const kTag = "root";

// What each node reports. All boards must use the same struct.
struct Status {
  uint32_t uptimeSeconds;
  uint32_t freeHeapBytes;
};

static nowtree::Root root;

// Runs in a task of the library.
static void handleNodeState(const nowtree::NodeEvent& event) {
  char id[nowtree::kMacTextBytes];
  event.id.toText(id);
  ESP_LOGI(kTag, "%s is %s", id, event.online ? "online" : "offline");
}

extern "C" void app_main() {
  // The library starts the flash memory, the Wi-Fi and ESP-NOW by itself.
  nowtree::RootConfig config;
  config.network.name = CONFIG_MESH_NAME;
  config.network.password = CONFIG_MESH_PASSWORD;
  config.wifi.ssid = CONFIG_ROUTER_SSID;
  config.wifi.password = CONFIG_ROUTER_PASSWORD;

  root.onNodeState(handleNodeState);
  const nowtree::Error error = root.begin(config);
  if (error != nowtree::Error::Ok) {
    const nowtree::ConfigCheck check = config.validate();
    ESP_LOGE(kTag, "The root did not start. %s %s %s", nowtree::toString(error), check.field,
             check.message);
    return;
  }

  // A status event is large, so it is static and not on the stack.
  static nowtree::StatusEvent event;
  while (root.receive(event, nowtree::kWaitForever)) {
    char id[nowtree::kMacTextBytes];
    event.from.toText(id);
    Status status;
    if (event.size != sizeof(status)) {
      ESP_LOGW(kTag, "%s sent %u bytes, and not %u. Use the same Status.", id,
               static_cast<unsigned>(event.size), static_cast<unsigned>(sizeof(status)));
      continue;
    }
    std::memcpy(&status, event.data, sizeof(status));
    ESP_LOGI(kTag, "%s has been on for %" PRIu32 " seconds and has %" PRIu32 " free bytes", id,
             status.uptimeSeconds, status.freeHeapBytes);
  }
}
