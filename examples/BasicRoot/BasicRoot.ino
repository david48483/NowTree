// A root without internet: it prints each status, and the tree of the network.
//
// What to change:
// 1. Copy secrets.example.h to secrets.h, and write your network name and password there.
// 2. Use the same Status as in your node sketch.
//
// Use one root in a network. Put BasicNode on the other boards.
#include <NowTree.h>

#include <cstring>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

const uint32_t kPrintIntervalMs = 30000;
const size_t kMaxNodes = 32;

// What each node reports. All boards must use the same struct.
struct Status {
  uint32_t uptimeSeconds;
  uint32_t freeHeapBytes;
};

nowtree::Root root;

// Runs in a task of the library, and not in loop().
void handleNodeState(const nowtree::NodeEvent& event) {
  char id[nowtree::kMacTextBytes];
  event.id.toText(id);
  Serial.printf("%s is %s\n", id, event.online ? "online" : "offline");
}

void setup() {
  Serial.begin(115200);

  nowtree::RootConfig config;
  config.network.name = MESH_NAME;
  config.network.password = MESH_PASSWORD;
  config.maxNodes = kMaxNodes;

  root.onNodeState(handleNodeState);
  const nowtree::Error error = root.begin(config);
  if (error != nowtree::Error::Ok) {
    const nowtree::ConfigCheck check = config.validate();
    Serial.printf("The root did not start. %s %s %s\n", nowtree::toString(error), check.field,
                  check.message);
  }
}

void printStatus(const nowtree::StatusEvent& event) {
  char id[nowtree::kMacTextBytes];
  event.from.toText(id);
  Status status;
  if (event.size != sizeof(status)) {
    Serial.printf("%s sent %u bytes, but this sketch expects %u. Use the same Status.\n", id,
                  static_cast<unsigned>(event.size), static_cast<unsigned>(sizeof(status)));
    return;
  }
  memcpy(&status, event.data, sizeof(status));
  Serial.printf("%s has been on for %lu seconds and has %lu free bytes\n", id,
                static_cast<unsigned long>(status.uptimeSeconds),
                static_cast<unsigned long>(status.freeHeapBytes));
}

// Prints one node with all nodes below it.
void printBranch(const nowtree::TopologyEntry* nodes, size_t count, size_t index, int depth) {
  const nowtree::TopologyEntry& node = nodes[index];
  char id[nowtree::kMacTextBytes];
  node.id.toText(id);
  Serial.printf("%*s%s, last status %lu seconds ago\n", depth * 2, "", id,
                static_cast<unsigned long>(node.statusAgeMs / 1000));
  if (depth >= 16) {
    return;  // No path is longer. This also stops if the tree has a loop for a moment.
  }
  for (size_t i = 0; i < count; ++i) {
    if (nodes[i].online && nodes[i].distance > 1 && nodes[i].parent == node.id) {
      printBranch(nodes, count, i, depth + 1);
    }
  }
}

void printNetwork() {
  static nowtree::TopologyEntry nodes[kMaxNodes];
  size_t count = root.topology(nodes, kMaxNodes);
  if (count > kMaxNodes) {
    count = kMaxNodes;
  }

  char rootId[nowtree::kMacTextBytes];
  root.address().toText(rootId);
  Serial.printf("\n%s, this root. %s, channel %u\n", rootId, nowtree::toString(root.state()),
                root.channel());
  for (size_t i = 0; i < count; ++i) {
    if (nodes[i].online && nodes[i].distance == 1) {
      printBranch(nodes, count, i, 1);
    }
  }
  for (size_t i = 0; i < count; ++i) {
    if (!nodes[i].online || nodes[i].distance == 0) {
      char id[nowtree::kMacTextBytes];
      nodes[i].id.toText(id);
      Serial.printf("  %s, %s\n", id, nodes[i].online ? "path not known yet" : "offline");
    }
  }

  const nowtree::Stats stats = root.stats();
  Serial.printf("Frames: %lu sent, %lu failed, %lu received, %lu rejected\n\n",
                static_cast<unsigned long>(stats.sentFrames),
                static_cast<unsigned long>(stats.failedFrames),
                static_cast<unsigned long>(stats.receivedFrames),
                static_cast<unsigned long>(stats.rejectedFrames));
}

void loop() {
  static uint32_t lastPrintMs = 0;
  // A status event is large, so it is static and not on the stack.
  static nowtree::StatusEvent event;

  if (root.state() == nowtree::RootState::Stopped) {
    delay(1000);  // begin() failed. receive() would return at once.
    return;
  }
  // Sleeps until a status arrives, or until it is time to print the network.
  const uint32_t passedMs = millis() - lastPrintMs;
  if (passedMs < kPrintIntervalMs) {
    if (root.receive(event, kPrintIntervalMs - passedMs)) {
      printStatus(event);
    }
    return;
  }
  lastPrintMs = millis();
  printNetwork();
}
