# Test a network of real boards

This tool tests two or more ESP32, ESP32-C3 and ESP32-S3 boards from one computer. It puts one test program on all boards, tells each board what to be, and prints `PASS` or `FAIL`.

You need PlatformIO, and one USB cable for each board. The boards can be close to each other.

On Windows, run `tools\bench\bench`. On Linux and macOS, run `python3 tools/bench/bench.py`. Below, both are called `bench`.

```sh
bench flash     # put the test program on all boards. This replaces their program
bench list      # show the boards
```

## Tests

| Command | Boards | Time | What it checks |
|---|---|---|---|
| `bench pair` | 2 | 3 minutes for each kind of board | Connection, statuses and commands. Each kind of board is the root once. |
| `bench chain` | 3 | 5 minutes | Boards in a row. The last one is 2 hops from the root. Then the middle one stops and comes back. |
| `bench restart` | 2 | 4 minutes | The root stops, a node leads, and the root comes back. |
| `bench router` | 2 | Depends on you | You change the channel of the router. All boards must follow. Run `bench wifi` first. |
| `bench channels` | 3 | 10 minutes | One board is a router. It changes its channel nine times, and all boards must follow. |
| `bench poor` | 3 | 12 minutes | Every third message from one node to the root fails. The node must find the way through the other node, and stay there. |
| `bench storm` | 2 | 18 minutes | One or two boards restart at random times, also the root, while commands go around. |
| `bench replay` | 2 | 6 minutes | The root sends old messages again. No command may run two times. |
| `bench password` | 3 | 4 minutes | One node has a wrong password. It must stay outside and disturb nobody. |
| `bench cpu` | 3 | 6 minutes | Processor time of the library at 80 and 160 MHz. |
| `bench memory` | 1 | 1 minute | Memory for a node, and for a root with 20, 100 and 320 nodes. |
| `bench run --hours 24` | 1 | 24 hours | Lost statuses, restarts, and free memory over time. |

Add ports to use only some boards: `bench pair COM5 COM7`. The first one is the root in all tests except `pair`, where the root changes.

`bench --help` shows the other commands.

## Forced parents

In one room all boards hear each other, so every node would choose the root as its parent. In `chain` and `cpu`, each board drops the messages of boards that are not its neighbors. These two tests do not use the router.

## Two versions of the Arduino core

`bench flash COM5 --core 2` puts a program with Arduino core 2 on one board. Then `bench pair` tests both versions in one network. Core 2 cannot measure processor time.

## The router

`bench wifi` asks for the name and password of your router and saves them in the flash memory of the boards. They are not saved on the computer, and no board prints them. `bench wifi --clear` deletes them.

`bench channels` does not need your router. The last board becomes a Wi-Fi router without internet, and changes its channel by itself: first without a break, and then after 5 and 20 seconds without a signal. The first board is the root. The test shows how long each node was away, and how many rounds had no status.

## Long tests

`bench run` writes everything that the boards print to `bench-logs`, one file for each board, with the time of each line. It keeps Windows awake, and it opens a port again after a board restarts. Ctrl+C ends the test earlier and still makes the report. `bench report` shows the last report again.

- **Fresh**: the last status of the node is less than 3 rounds (15 seconds) old. A node passes with 99%.
- **Restarts**: a crash, a watchdog reset or low voltage fails. If you disconnect a board yourself, that is only counted.
- **Memory**: a board fails if it loses 1 KB or more between the first and the last quarter of the test.

A leak in the way of a message shows much earlier under load: `bench run --hours 1 --load 20` sends 20 commands per second. A slow leak that depends only on time still needs a long test.

The report also shows the parents of each node. If the parent has a USB cable, it shows the link between them: the signal, the failed sends, and how long a send takes. ESP-NOW tries again by itself and does not tell how often, but a send with more tries takes longer. `POOR LINK` marks a link that needs many tries. The time is an estimate, because other Wi-Fi traffic also makes it longer. A root with a router does not measure its links.

A node without a USB cable is also in the report, because its status has its uptime and its free memory. To add such a node, connect it once and run `bench flash COM5`. A new board is a node, so now it needs only power, also in another room. If the board was in another test before, run `bench node COM5` too. It keeps its role after a restart. Do this only for long tests, because these nodes also join the network of the short ones.
