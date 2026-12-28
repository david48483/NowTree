// A root that sends a command to a group, and prints how many nodes confirmed it.
//
// What to change:
// 1. Copy secrets.example.h to secrets.h, and write your network name and password there.
// 2. Set kTargetGroups to the groups that you want to reach.
//
// Put BasicNode on the other boards. They are in group 1 and print each command.
#include <NowTree.h>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

// To send to more groups at once, use for example nowtree::group(1) | nowtree::group(4).
const nowtree::GroupMask kTargetGroups = nowtree::group(1);
const uint32_t kSendIntervalMs = 20000;

nowtree::Root root;

// Runs in a task of the library, and not in loop().
void handleResult(const nowtree::GroupDelivery& delivery) {
  if (delivery.targets == 0) {
    Serial.println("No node of the group is online.");
    return;
  }
  Serial.printf("%u of %u nodes confirmed. Result: %s\n", delivery.acknowledged, delivery.targets,
                nowtree::toString(delivery.result));
}

void setup() {
  Serial.begin(115200);

  nowtree::RootConfig config;
  config.network.name = MESH_NAME;
  config.network.password = MESH_PASSWORD;

  // This sketch does not use the statuses. An empty function keeps them out of the queue.
  root.onStatus([](const nowtree::StatusEvent&) {});
  const nowtree::Error error = root.begin(config);
  if (error != nowtree::Error::Ok) {
    const nowtree::ConfigCheck check = config.validate();
    Serial.printf("The root did not start. %s %s %s\n", nowtree::toString(error), check.field,
                  check.message);
  }
}

void loop() {
  static uint8_t lampOn = 0;

  delay(kSendIntervalMs);
  lampOn = lampOn == 0 ? 1 : 0;
  Serial.printf("Send %u to the group\n", lampOn);
  // This does not wait. The nodes confirm with their next status, so the result comes later.
  const nowtree::Error error =
      root.sendToGroups(kTargetGroups, &lampOn, sizeof(lampOn), handleResult);
  if (error != nowtree::Error::Ok) {
    Serial.printf("The command was not sent. %s\n", nowtree::toString(error));
  }
}
