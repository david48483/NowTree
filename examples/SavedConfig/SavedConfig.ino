// A node that loads its settings from flash memory, so all boards can run the same program.
//
// What to change: nothing in the code. Open the serial monitor at 115200 baud, set the line
// ending to "New Line", and type these lines with your own values:
//
//   name home
//   password my-long-password
//   groups 1 7
//
// The board keeps the settings after a restart. Your program can also fill them from another
// place, for example from a web page.
//
// The password is saved as plain text. Someone who has the board can read it.
//
// Put a root sketch on one other board, for example BasicRoot.
#include <NowTree.h>
#include <Preferences.h>  // Comes with the ESP32 boards package.

#include <cstdlib>

// What this node reports. All boards must use the same struct.
struct Status {
  uint32_t uptimeSeconds;
  uint32_t freeHeapBytes;
};

nowtree::Node node;
Preferences saved;

// Starts the node with the saved settings. If it is running, it stops first.
void startNode() {
  nowtree::NodeConfig config;
  config.network.name = saved.getString("name", "").c_str();
  config.network.password = saved.getString("password", "").c_str();
  config.groups = saved.getUInt("groups", nowtree::kNoGroups);

  node.end();
  const nowtree::ConfigCheck check = config.validate();
  if (!check.ok()) {
    Serial.printf("%s: %s\n", check.field, check.message);
    return;
  }
  const nowtree::Error error = node.begin(config);
  Serial.println(error == nowtree::Error::Ok ? "The node is running." : nowtree::toString(error));
}

// Reads group numbers with spaces between them, for example "1 7". Empty means no groups.
bool parseGroups(const char* text, nowtree::GroupMask& groups) {
  groups = nowtree::kNoGroups;
  while (*text != '\0') {
    char* end = nullptr;
    const long number = strtol(text, &end, 10);
    if (end == text || (*end != ' ' && *end != '\0') || number < 0 ||
        number >= nowtree::kGroupCount) {
      return false;
    }
    groups |= nowtree::group(static_cast<uint8_t>(number));
    text = *end == ' ' ? end + 1 : end;
  }
  return true;
}

void handleLine(const String& line) {
  const int space = line.indexOf(' ');
  const String key = space < 0 ? line : line.substring(0, space);
  const String value = space < 0 ? String() : line.substring(space + 1);

  if (key == "name" || key == "password") {
    saved.putString(key.c_str(), value);
    startNode();  // A new name or password needs a new start.
  } else if (key == "groups") {
    nowtree::GroupMask groups;
    if (!parseGroups(value.c_str(), groups)) {
      Serial.println("Type group numbers from 0 to 31, for example: groups 1 7");
      return;
    }
    saved.putUInt("groups", groups);
    // Groups can change while the node runs. If it does not run, begin() uses them later.
    node.setGroups(groups);
    Serial.println("The groups were saved.");
  } else {
    Serial.println("Type name, password or groups, then a space and the value.");
  }
}

void setup() {
  Serial.begin(115200);
  if (!saved.begin("my-settings", false)) {
    Serial.println("The flash memory did not open. Settings are not saved.");
  }
  startNode();
}

void loop() {
  if (Serial.available() > 0) {
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line.length() > 0) {
      handleLine(line);
    }
  }
  const Status status = {static_cast<uint32_t>(millis() / 1000), ESP.getFreeHeap()};
  node.setStatus(&status, sizeof(status));
  delay(100);
}
