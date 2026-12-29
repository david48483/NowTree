# Changelog

All changes that users can notice are here. The versions follow [Semantic Versioning](https://semver.org).

A release that changes the radio protocol says so. Boards with different protocol versions cannot talk to each other.

## 0.1.1 - 2026-12-29

The radio protocol did not change, so boards with 0.1.0 and 0.1.1 can be in one network.

### Added

- ESP-IDF 5.3 to 6.1 without Arduino, as a component for the ESP Component Registry. The examples are in [esp-idf](esp-idf). It builds for the ESP32, S2, S3, C3 and C6. Two ESP32 boards passed short tests with ESP-IDF 5.5.7, see [BOARD_TESTS.md](docs/BOARD_TESTS.md#without-arduino). The other chips were not tested on a real board without Arduino.
- mbedTLS 4, which comes with ESP-IDF 6.

### Changed

- With Arduino nothing changes. Its Wi-Fi code moved to a file of its own.
- The pages now say how many commands can wait at the root, and that commands to groups run one after the other.

## 0.1.0 - 2026-12-28

The first release. Radio protocol: version 1.

The ESP32 and the ESP32-S3 passed short tests with Arduino core 3.3.9. Not tested on hardware yet: the ESP32-C3, S2 and C6, Arduino core 2, a real home router, a power failure, and a run of many hours. See [BOARD_TESTS.md](docs/BOARD_TESTS.md).

### Added

- Network core: a tree that repairs itself, a temporary leader when the root is missing, statuses, commands to one node or to groups, and channel moves. It is tested in a simulator, with up to 320 nodes.
- A node remembers failed messages to a neighbor. So it does not go back again and again to a parent that it hears well, but that does not hear it well.
- Encryption of all messages, and protection against repeated messages.
- A node that restarts runs commands only after the root answered its new random number. So a recorded command does not work.
- A node whose flash memory was erased gets its last message number from a neighbor, and joins again without help.
- ESP32 support: radio, router connection and saved keys, for Arduino core 2.0.17 and 3.x. It compiles for the ESP32, S2, S3, C3 and C6.
- ESP-NOW V2, for a status of up to 1431 bytes.
- Diagnostics: each change in the network with its reason, and a history of the last 32.
- Examples: BasicNode, BasicRoot, RootMqtt, GroupCommands and SavedConfig.
- Pages about the settings, the protocol, the radio cost, the security and the code.
