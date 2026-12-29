// A node: it reports a short status, and prints the commands that it gets.
//
// Set the network name and the password with "idf.py menuconfig", under "NowTree example".
// Put basic_root on one other board, with the same name and password.
#include <NowTree.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cinttypes>

static const char* const kTag = "node";

// What this node reports. All boards must use the same struct.
struct Status {
  uint32_t uptimeSeconds;
  uint32_t freeHeapBytes;
};

static nowtree::Node node;

// Runs in a task of the library.
static void handleCommand(const nowtree::Command& command) {
  // Do your work here, for example switch a lamp.
  ESP_LOGI(kTag, "Command with %u bytes. The first byte is %u.",
           static_cast<unsigned>(command.size), command.data[0]);
}

extern "C" void app_main() {
  // The library starts the flash memory, the Wi-Fi and ESP-NOW by itself.
  nowtree::NodeConfig config;
  config.network.name = CONFIG_MESH_NAME;
  config.network.password = CONFIG_MESH_PASSWORD;
  config.groups = nowtree::group(1);

  node.onCommand(handleCommand);
  const nowtree::Error error = node.begin(config);
  if (error != nowtree::Error::Ok) {
    const nowtree::ConfigCheck check = config.validate();
    ESP_LOGE(kTag, "The node did not start. %s %s %s", nowtree::toString(error), check.field,
             check.message);
    return;
  }
  char id[nowtree::kMacTextBytes];
  node.address().toText(id);
  ESP_LOGI(kTag, "This node is %s", id);

  while (true) {
    const Status status = {static_cast<uint32_t>(esp_timer_get_time() / 1000000),
                           esp_get_free_heap_size()};
    // The library sends the newest status by itself, once per round.
    node.setStatus(&status, sizeof(status));
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}
