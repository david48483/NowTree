# NowTree

A network library for short messages between ESP32 boards, over ESP-NOW.

Each board reports a short status every few seconds. One board, the **root**, collects all of them. It can send commands to one board or to a group, and it can connect to your router. The boards find each other, build a tree and repair it without your help.

> **This library is in early development.** Networks of up to 6 real boards passed short tests, with the ESP32 and the ESP32-S3. The ESP32-C3, a real home router, a power failure and a run of many hours were not tested on hardware yet.

## Is it for you?

It fits if:

- you have some boards, up to a few hundred, that report small data such as a temperature or a switch,
- not all of them are in range of one router or of each other,
- you want one place that sees every board and controls it.

It does not fit if:

- **your boards sleep to save a battery.** Every node keeps its radio on, because it can be the way for others. A battery is only a backup for a power failure.
- **you send long data**, like pictures or sound. A status has up to 211 bytes, or 1431 with ESP-NOW V2. A command has up to 120 bytes. Longer messages are not split.
- **every single status matters.** A new status replaces one that was not sent yet, and a lost one is not sent again.
- **you need an answer within milliseconds.** A command goes from board to board, and is sent again after a loss.
- **boards must talk to each other directly.** Everything goes through the root.

## Start in 5 minutes

You need two boards from the table below, and the ESP32 package for Arduino. Without Arduino, see [ESP-IDF](#esp-idf).

**1. Get the library.**

- Arduino IDE: choose **Sketch > Include Library > Manage Libraries**, search for **NowTree** and install it.
- PlatformIO: use this `platformio.ini`, with the name of your board. The programs below go in `src/main.cpp`.

  ```ini
  [env:my-board]
  platform = espressif32@6.13.0
  board = esp32-c3-devkitm-1
  framework = arduino
  monitor_speed = 115200
  lib_deps = david48483/NowTree@^0.1.0
  ```

**2. Upload the root** to one board. Change the password first.

```cpp
#include <Arduino.h>
#include <NowTree.h>

nowtree::Root root;

void setup() {
  Serial.begin(115200);
  nowtree::RootConfig config;
  config.network.name = "home";
  config.network.password = "change-this-password";
  Serial.println(nowtree::toString(root.begin(config)));
}

void loop() {
  static nowtree::StatusEvent event;  // It is large, so it is not on the stack.
  if (!root.receive(event, nowtree::kWaitForever)) {
    delay(1000);  // The root is not running.
    return;
  }
  char id[nowtree::kMacTextBytes];
  event.from.toText(id);
  Serial.printf("%s sent %u bytes\n", id, static_cast<unsigned>(event.size));
}
```

**3. Upload the node** to all other boards, with the same name and password.

```cpp
#include <Arduino.h>
#include <NowTree.h>

nowtree::Node node;

void setup() {
  Serial.begin(115200);
  nowtree::NodeConfig config;
  config.network.name = "home";
  config.network.password = "change-this-password";
  Serial.println(nowtree::toString(node.begin(config)));
}

void loop() {
  const uint32_t seconds = millis() / 1000;
  node.setStatus(&seconds, sizeof(seconds));  // The library sends the newest one in every round.
  delay(1000);
}
```

**4. Open the serial monitor** of the root at 115200 baud. It should print a line for each node every 5 seconds. If it prints nothing at all, see the note about USB in [examples](examples/README.md#try-it).

The network runs in a task of its own, so there is no function that `loop()` must call.

Next, look at the [examples](examples/README.md): an LED that shows the connection, commands to groups, MQTT, and settings from flash memory. They also show how to keep passwords out of your code.

## ESP-IDF

The library also works without Arduino, with ESP-IDF 5.3 to 6.1. Add it to your project:

```sh
idf.py add-dependency "david48483/nowtree^0.1.1"
```

Then include `NowTree.h` in a C++ file. The classes and the settings are the same as with Arduino. The library starts the flash memory, the Wi-Fi and ESP-NOW by itself. If your project has Arduino as a component, the library uses its Wi-Fi.

There are two examples, [basic_node](https://github.com/david48483/NowTree/tree/main/esp-idf/basic_node) and [basic_root](https://github.com/david48483/NowTree/tree/main/esp-idf/basic_root). Set the name and the password of the network with `idf.py menuconfig`, under **NowTree example**.

It builds for all chips in the table below. Two ESP32 boards passed short tests with ESP-IDF 5.5.7, see [the results](docs/BOARD_TESTS.md#without-arduino). The other chips were not tested on a real board without Arduino.

## Boards

| Chip | Arduino core 2.0.17 | Arduino core 3.3.9 |
|---|---|---|
| ESP32 | builds, not tested | tested |
| ESP32-S2 | builds, not tested | builds, not tested |
| ESP32-S3 | builds, not tested | tested |
| ESP32-C3 | builds, not tested | builds, not tested |
| ESP32-C6 | no, needs core 3 | builds, not tested |

- **Tested** means that real boards passed short tests, also with both chips in one network. The longest run took one hour. See [the results](docs/BOARD_TESTS.md).
- **Builds, not tested** means that the examples compile for this chip, and that nobody ran them on a real board.
- Without Arduino, only the ESP32 was tested on real boards, see [ESP-IDF](#esp-idf).
- Other versions of core 3 should work, but only this one is built. Arduino core 4 is not supported yet.
- PlatformIO's own ESP32 platform has only core 2. For core 3, use [pioarduino](https://github.com/pioarduino/platform-espressif32).
- ESP-NOW V2, for a status above 211 bytes, needs core 3.2 or newer.
- Chips without Wi-Fi, like the ESP32-H2 and P4, cannot work. The ESP8266 is not supported.

## What it does

- **A tree, not a flood.** Each message takes one path, so the radio stays free for more boards.
- **Works without a root.** The boards choose a temporary leader and stay together. When the root is back, they join it again.
- **Follows the router.** When the router changes its channel, the root finds it and moves the whole network.
- **Commands with a result.** The root learns if a node got a command. A node runs each command only once.
- **32 groups.** One command can reach all boards in a group. A board can be in several groups.
- **Encrypted.** All messages use AES-128-CCM. [SECURITY.md](SECURITY.md) tells what this protects, and what it does not.
- **Tells you why.** Each change of a parent, a channel or a root has a reason. The last 32 stay in memory, so you can see in the morning what happened at night.

## When something fails

A message should arrive also when a part of the network does not work. No board has a fixed job, except the root.

| What fails | What the network does |
|---|---|
| One message is lost | The radio tries again. A command without an answer is sent again, 3 times by default, and then your program learns that it was not confirmed. A lost status is replaced by the next one. |
| The board on the way to the root | The boards below it notice the silence or the failed messages, and choose another neighbor. |
| The root | The boards choose a temporary leader and stay together. When the root is back, they join it again. Statuses reach your program only while the root runs. |
| The router changes its channel | The root searches for it, and tells all boards to move together. A board that misses this finds the network with a scan. |
| The router is off | Nobody changes the channel, and the network works without it. The root keeps looking for the router. |

All of this was tested in the simulator. On real boards, all but the last row was tried. The rules are in [PROTOCOL.md](docs/PROTOCOL.md).

## Limits

- Only one `Node` or `Root` can run on a board at a time, and only one root should be in a network.
- The library starts and stops the Wi-Fi and ESP-NOW. Your program must not start or change them while the library runs.
- After a root connects to the router, your program can use the network as usual, for example for MQTT. The library itself uploads nothing.
- All boards share one key. Somebody who takes the key out of one board can act as any board.
- A root with its own `IRadio` class cannot use `wifi.ssid`.
- A root keeps up to 16 commands that wait for a confirmation. Commands to groups run one after the other, and each one can take a whole round, 5 seconds by default. When all 16 places are full, `send()` and `sendToGroups()` return `Error::QueueFull`.
- A root knows up to 512 nodes. The largest simulated network has 320.
- The router must use 2.4 GHz, and WPA2 or newer, or no password.

## Results

**On real boards**, ESP32 and ESP32-S3 with Arduino core 3.3.9:

| Test | Result |
|---|---|
| 6 boards in several rooms, 15 minutes, two runs | The root always had a recent status of every node |
| 3 boards in a row, and the middle one stops | The last one was connected again after 11 s |
| The root stops, with 2 and 3 boards | New leader after 1 s and 17 s |
| A board that plays the router changes its channel 9 times | All boards followed. The root needed 5 to 16 s. At most 3 statuses were lost, and 400 of 400 commands arrived |
| The root sends 1,940 old messages again, in two runs | No command ran twice, and all new ones were confirmed |
| A board with a wrong password | It stayed outside, and the others worked |
| 2 boards restart 72 times at random moments | Connected again after at most 6.2 s |
| The same with 3 boards | Stopped after 13 good rounds, because one board had a too low voltage |
| Processor time of an ESP32 at 80 MHz, 5 commands per second | At most 1.72% |
| Memory of an ESP32, with the Wi-Fi | 86 KB for a node, 110 KB for a root with 320 nodes |
| 6 boards for one hour, with about 16 commands per second | 57,346 of 57,346 commands confirmed. No restart, and the free memory stayed the same within 162 bytes |
| ESP32-C3, a real home router, a power failure, 24 hours | not tested, planned after the first release |
| Range and power use | not tested |

**Without Arduino**, two ESP32 with ESP-IDF 5.5.7 ran for 30 minutes on the same channel as another NowTree network. No message failed, and the networks did not mix. [BOARD_TESTS.md](docs/BOARD_TESTS.md#without-arduino) has all the numbers.

The tests found two faults, and both are fixed. A node that heard the root well, but that the root heard badly, changed its parent too often. And after a restart of the root, a node could take an old message for a loop and leave the root for 10 seconds. [BOARD_TESTS.md](docs/BOARD_TESTS.md) has every test, also the failed ones.

**In the simulator**, with the real network code and a simulated radio:

| Situation | Worst of 20 runs |
|---|---|
| 20 boards start together and agree on one leader | 1.9 s |
| A board in the middle fails, and the ones below it find another way | 5.0 s |
| The router changes its channel, and all statuses arrive again | 15.0 s |
| 20% of the messages get lost for half an hour | 100% of the nodes had a recent status |
| 320 nodes start at the same moment, and all report | 41.6 s |

By calculation, 20 nodes that report 16 bytes every 5 seconds over 3 hops use 2.5% of the channel. [COST.md](docs/COST.md) has more, and [SCENARIOS.md](docs/SCENARIOS.md) has all situations.

## Documentation

| Page | For |
|---|---|
| [Examples](examples/README.md) | Five sketches to start from |
| [Configuration](docs/CONFIGURATION.md) | Every setting, with its default and its range |
| [Radio cost](docs/COST.md) | How many boards fit, and how often they can report |
| [Security](SECURITY.md) | What is protected, and how to report a problem |
| [Protocol](docs/PROTOCOL.md) | Every byte on the air, and the rules of the network |
| [Architecture](docs/ARCHITECTURE.md) | How the code is built |
| [Simulator](docs/SIMULATOR.md) and [scenarios](docs/SCENARIOS.md) | How the network is tested without boards |
| [Tests on real boards](docs/BOARD_TESTS.md) | What passed, what failed, and what was not tried |
| [Contributing](CONTRIBUTING.md) | How to build, test and send a change |
| [Changelog](CHANGELOG.md) | What is new |

Each public class and function is explained in the headers in [`src/nowtree`](src/nowtree). `tools/check.sh docs` turns them into web pages in `build/docs/html`.

## License

[MIT](LICENSE)
