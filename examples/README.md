# Examples

| Sketch | Board | What it shows |
|---|---|---|
| [BasicNode](BasicNode/BasicNode.ino) | node | Reports a status, gets commands, and shows the connection on an LED |
| [BasicRoot](BasicRoot/BasicRoot.ino) | root | Prints each status, the tree and the counters. No internet |
| [RootMqtt](RootMqtt/RootMqtt.ino) | root | Sends each status to an MQTT server, and keeps the last ones while there is no internet |
| [GroupCommands](GroupCommands/GroupCommands.ino) | root | Sends a command to a group and prints how many nodes confirmed |
| [SavedConfig](SavedConfig/SavedConfig.ino) | node | Loads the network name, the password and the groups from flash memory |

## Try it

You need two boards or more.

1. Pick one root sketch and one node sketch.
2. In the folder of each sketch, copy `secrets.example.h` to `secrets.h`. Write the same network name and password in both. The password is empty at first, and the sketch does not start without one. SavedConfig has no such file. You type its settings in the serial monitor.
3. Upload the root sketch to one board, and the node sketch to all other boards.
4. Open the serial monitor at 115200 baud.

Git ignores `secrets.h`, so your passwords stay on your computer.

If a board with a USB port on the chip, like many ESP32-C3 boards, prints nothing, turn on **USB CDC On Boot** in the Arduino IDE. In PlatformIO, add `-DARDUINO_USB_MODE=1 -DARDUINO_USB_CDC_ON_BOOT=1` to `build_flags`.
