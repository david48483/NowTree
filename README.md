# NowTree

A network library for short messages between ESP32 boards, over ESP-NOW.

**This library is in early development. It compiles for boards, but it was not tested on real boards yet.**

## What you need

- An ESP32, ESP32-S2, ESP32-S3, ESP32-C3 or ESP32-C6 board.
- Arduino core 2.0.17 or 3.x. The C6 needs core 3. Arduino core 4 is not supported yet.

## Limits

- Only one `Node` or `Root` can run on a board at a time.
- The library starts and stops the Wi-Fi and ESP-NOW. Your program must not start or change them while the library runs.
- After a root connects to the router, your program can use the network as usual, for example for MQTT.
- A root with its own `IRadio` class cannot use `wifi.ssid`.
