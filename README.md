# NowTree

A network library for short messages between ESP32 boards, over ESP-NOW.

Each board reports a short status every few seconds. One board, the **root**, collects all of them. It can send commands to one board or to a group, and it can connect to your router. The boards find each other, build a tree and repair it without your help.

> **This library is in early development.** It compiles for the boards below and passes its tests in a simulator. No real board has run it yet, and there is no release.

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

You need two boards from the table below, and the ESP32 package for Arduino.

**1. Get the library.** It is not in the library managers yet.

- Arduino IDE: download this repository as a ZIP file. Then choose **Sketch > Include Library > Add .ZIP Library**.
- PlatformIO: use this `platformio.ini`, with the name of your board. The programs below go in `src/main.cpp`.

  ```ini
  [env:my-board]
  platform = espressif32@6.13.0
  board = esp32-c3-devkitm-1
  framework = arduino
  monitor_speed = 115200
  lib_deps = https://github.com/david48483/NowTree.git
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

## Boards

| Chip | Arduino core 2.0.17 | Arduino core 3.3.9 |
|---|---|---|
| ESP32 | builds, not tested | builds, not tested |
| ESP32-S2 | builds, not tested | builds, not tested |
| ESP32-S3 | builds, not tested | builds, not tested |
| ESP32-C3 | builds, not tested | builds, not tested |
| ESP32-C6 | no, needs core 3 | builds, not tested |

- **Builds, not tested** means that the examples compile for this chip, and that nobody ran them on a real board.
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

## Limits

- Only one `Node` or `Root` can run on a board at a time, and only one root should be in a network.
- The library starts and stops the Wi-Fi and ESP-NOW. Your program must not start or change them while the library runs.
- After a root connects to the router, your program can use the network as usual, for example for MQTT. The library itself uploads nothing.
- All boards share one key. Somebody who takes the key out of one board can act as any board.
- A root with its own `IRadio` class cannot use `wifi.ssid`.
- A root knows up to 512 nodes. The largest simulated network has 320.
- The router must use 2.4 GHz, and WPA2 or newer, or no password.

## Results

**On real boards:** nothing was measured yet.

| Measurement | Result |
|---|---|
| Range, and lost messages | pending |
| 24 hours with all boards | pending |
| Processor time and memory | pending |
| Change of the router's channel at night | pending |
| Power use and power failure | pending |

**In the simulator**, with the real network code and a simulated radio:

| Situation | Worst of 20 runs |
|---|---|
| 20 boards start together and agree on one leader | 1.9 s |
| A board in the middle fails, and the ones below it find another way | 5.0 s |
| The router changes its channel, and all statuses arrive again | 15.0 s |
| 20% of the messages get lost for half an hour | 100% of the nodes had a recent status |
| 320 nodes start at the same moment, and all report | 30.8 s |

By calculation, 20 nodes that report 16 bytes every 5 seconds over 3 hops use 2.5% of the channel. [COST.md](docs/COST.md) has more, and [SCENARIOS.md](docs/SCENARIOS.md) has all 27 situations.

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
| [Contributing](CONTRIBUTING.md) | How to build, test and send a change |
| [Changelog](CHANGELOG.md) | What is new |

Each public class and function is explained in the headers in [`src/nowtree`](src/nowtree). `tools/check.sh docs` turns them into web pages in `build/docs/html`.

## License

[MIT](LICENSE)
