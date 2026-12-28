// A node: it reports a short status, and prints the commands that it gets.
//
// What to change:
// 1. Copy secrets.example.h to secrets.h, and write your network name and password there.
// 2. Set kLedPin and kLedOnLevel for your board.
// 3. Put your own values in Status. Change it in the root sketch too.
//
// Put a root sketch on one other board, for example BasicRoot.
#include <NowTree.h>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

// The LED shows the connection: on = connected, slow blink = no root, fast blink = searching.
// -1 means no LED. Many small ESP32-C3 boards use pin 8 and LOW. Heltec V3 uses pin 35 and HIGH.
const int kLedPin = -1;
const int kLedOnLevel = HIGH;

// The groups of this node. The root can send one command to a whole group.
const nowtree::GroupMask kGroups = nowtree::group(1);

// What this node reports. All boards must use the same struct.
struct Status {
  uint32_t uptimeSeconds;
  uint32_t freeHeapBytes;
};

nowtree::Node node;

// Runs in a task of the library, and not in loop().
void handleCommand(const nowtree::Command& command) {
  // Do your work here, for example switch a lamp.
  Serial.printf("Command with %u bytes. The first byte is %u.\n",
                static_cast<unsigned>(command.size), command.data[0]);
}

void setup() {
  Serial.begin(115200);
  if (kLedPin >= 0) {
    pinMode(kLedPin, OUTPUT);
  }

  nowtree::NodeConfig config;
  config.network.name = MESH_NAME;
  config.network.password = MESH_PASSWORD;
  config.groups = kGroups;

  node.onCommand(handleCommand);
  const nowtree::Error error = node.begin(config);
  if (error != nowtree::Error::Ok) {
    const nowtree::ConfigCheck check = config.validate();
    Serial.printf("The node did not start. %s %s %s\n", nowtree::toString(error), check.field,
                  check.message);
    return;
  }
  // The root prints the same address, so you can tell the boards apart.
  char id[nowtree::kMacTextBytes];
  node.address().toText(id);
  Serial.printf("This node is %s\n", id);
}

void updateStatus() {
  const Status status = {static_cast<uint32_t>(millis() / 1000), ESP.getFreeHeap()};
  // The library sends the newest status by itself, once per round.
  node.setStatus(&status, sizeof(status));
}

void updateLed() {
  if (kLedPin < 0) {
    return;
  }
  bool on = false;
  switch (node.state()) {
    case nowtree::NodeState::Stopped:
      break;
    case nowtree::NodeState::Connected:
      on = true;
      break;
    case nowtree::NodeState::WithoutRoot:
      on = millis() / 1000 % 2 == 0;
      break;
    case nowtree::NodeState::Searching:
    case nowtree::NodeState::ChangingChannel:
      on = millis() / 200 % 2 == 0;
      break;
  }
  digitalWrite(kLedPin, on ? kLedOnLevel : !kLedOnLevel);
}

// The network does not need loop(). Only this sketch uses it.
void loop() {
  updateStatus();
  updateLed();
  delay(100);
}
