# Architecture

This page is for people who want to change the library. It tells which part does
what, and why. For the messages and the rules of the network, see
[PROTOCOL.md](PROTOCOL.md).

## Layers

```
+--------------------------------------------------------+
|  Your program                                          |
+--------------------------------------------------------+
|  Public interface      Node, Root, NodeConfig, Error   |  src/nowtree
+--------------------------------------------------------+
|  Runtime               tasks, queues, your functions   |  src/nowtree/internal
+--------------------------------------------------------+
|  MeshCore              tree, statuses, commands ...    |  src/nowtree/internal
+--------------------------------------------------------+
|  IRadio  IStorage  ICrypto  IClock  IRandom            |  src/nowtree/Interfaces.h
|  IRouterLink  IPlatform  Mutex  Signal  Task           |  src/nowtree/internal
+---------------------------+----------------------------+
|  ESP32 boards             |  Computer                  |
|  src/nowtree/platform     |  sim                       |
+---------------------------+----------------------------+
```

The rules between them:

- **Everything above the last row is plain C++11.** It includes no header of Arduino,
  ESP-IDF, FreeRTOS or mbedTLS. So the same code runs on a board, in the unit tests and in the
  simulator. `tools/check_headers.py` checks this.
- **Only the public interface is a promise.** Everything in `internal` can change in any
  release. `Node` and `Root` hide it behind a pointer.
- **`Node` and `Root` are two classes.** What only a root can do is not in `Node`. So the
  compiler finds the mistake, and not the user.
- **A part gets what it needs in its constructor or in `begin()`.** There are almost no globals.
  ESP-NOW and the Wi-Fi events do not tell for whom they call, so `platform` has one pointer for each.

## Parts of the core

| Part | Its job | It does not |
|---|---|---|
| `MeshCore` | Reacts to each event, and connects the other parts | know threads or hardware |
| `Codec`, `Messages` | Turn messages into bytes and back | encrypt |
| `FrameSecurity` | Signs, encrypts and checks messages | find repeated messages |
| `ReplayGuard` | Drops messages with an old number | check signatures |
| `MessageCounter` | Gives each message a number that is never used again | look at other boards |
| `NetworkKeys` | Makes the key from the name and password, and saves it | encrypt messages |
| `NeighborTable` | Remembers the boards in range | choose a parent |
| `Tree` | Chooses the root and the parent | send |
| `ChannelScan` | Collects what a scan found | move the radio |
| `Branches` | Remembers which groups are below this node | send |
| `NodeRegistry` | Root only: all nodes, their indexes and paths | send |
| `CommandBook` | Root only: commands without a result | write messages |
| `Diagnostics` | Reports changes with their reason | decide what is important |
| `FrameRing`, `Inbox` | Queues with a fixed size | lock |

`MeshCore` is one class in several files: start and settings (`MeshCore.cpp`), receiving,
sending, channels, and the work of a root.

## Tasks

The library has two tasks.

| Task | Job |
|---|---|
| Network task | Owns `MeshCore` and the radio. Nothing else calls them |
| User task | Calls your `on...()` functions and your logger |

- **Nothing polls.** The network task sleeps until there is an event, or until the next
  deadline of the core, `nextWakeMs()`. The core has many deadlines, but only the earliest one
  matters.
- **Events only leave a note.** The functions of ESP-NOW, of the Wi-Fi and of the timer run in tasks
  of the system. They put the event in a queue or set a flag, wake the network task and return.
- **Messages of other networks stop at once.** `Esp32Radio` looks at the first 4 bytes, and
  drops them before they wake the network task.
- **One send at a time.** The next message goes out after ESP-NOW reported the end of the
  last one. If this report never comes, a timer of one second takes its place.
- **Your slow function does not stop the network.** It only delays your next event.
- **A call like `setStatus()` waits for a moment.** The network task does the work, and the call
  returns its result. Because of this, the core needs no locks.

`Runtime.h` lists the locks and the order in which to take them.

## The way of a status

1. Your program calls `setStatus()`. The network task copies the bytes into `MeshCore`.
2. At the time of this node in the round, `MeshCore` writes a STATUS. `Codec` makes the bytes,
   and `FrameSecurity` encrypts them with a new number from `MessageCounter`.
3. The message waits in a `FrameRing`, and then goes to the parent.
4. The parent checks the network id, the signature and the number. It lowers `ttl` and sends the same
   bytes to its own parent. It does not encrypt again.
5. The root also checks and decrypts it. `NodeRegistry` remembers the node and its parent.
6. `Runtime` puts the data in the `Inbox`. Your program gets it from `receive()` or
   `onStatus()`.
7. The next BEACON of the root has the acknowledgement bit of this node.

## Memory

- `begin()` takes all memory, and `end()` gives it back. The core takes none between them, so a network
  that started does not run out of memory later. Arduino, ESP-IDF and your own functions can still
  use the heap.
- Every table and queue has a fixed size, and a clear rule for when it is full.
- If there is not enough memory, `begin()` returns `Error::NoMemory`, and nothing runs.

## Saved data

The library uses the NVS namespace `nowtree`.

| Name | Content | If it is lost |
|---|---|---|
| `netkeys` | The network id, the key, and a check value for the name and password | The next start is slower |
| `counter` | The end of the reserved message numbers | A new random number. If it is too low, a neighbor tells the board its last one, see [PROTOCOL.md](PROTOCOL.md) |
| `channel` | The last channel | The next search starts on another channel |
| `nodes`, `nodes00` and so on | Root only: the index and the groups of each node | A new epoch, and all nodes ask for a new index |

The counter is written at each start and then once for 1024 messages. The others are written only when
they change. This keeps the wear of the flash memory low.

## The router

`Esp32RouterLink` looks for the router and connects, but only when `MeshCore` asks. It never changes
the channel by itself. ESP-NOW and Wi-Fi share one radio, so the root and the whole network must
move together. For this reason the automatic reconnect of Arduino, if there is one, is off, and so is the power
saving of the Wi-Fi.

## Versions of Arduino and ESP-IDF

All differences are in `src/nowtree/platform`:

- `Esp32Wifi` starts the Wi-Fi, runs scans and gets events. Arduino manages these things itself, so
  there are two versions: `ArduinoWifi.cpp`, and `IdfWifi.cpp` for programs without Arduino. The
  compiler uses the first one when `ARDUINO` is defined. No other file of the library needs Arduino.
- ESP-IDF 6 has mbedTLS 4. It has only the functions of the PSA standard, so `MbedtlsCrypto` has a
  second version for it.
- ESP-IDF 4, 5.0 and 5.5 have different functions for received and sent messages.
- ESP-IDF 4 does not give the signal strength. `Esp32Radio` reads it from the buffer of the radio.
- ESP-NOW sends only to registered boards, and has 20 places. `PeerList` uses 16 of them, and
  removes the one that was not used for the longest time. Receiving needs no place.

## Tests

| Folder | What it tests | Where it runs |
|---|---|---|
| `test/test_codec`, `test_security`, `test_core_parts` ... | One part at a time | Computer |
| `test/test_fuzz` | Random and damaged messages | Computer |
| `test/test_core` | `MeshCore` in small networks | Computer |
| `test/test_runtime` | Tasks and queues, also with a tool that finds mistakes between tasks | Computer |
| `test/test_scenarios_*` | Whole networks, each with 20 seeds, see [SCENARIOS.md](SCENARIOS.md) | Simulator |
| `test/test_board` | Key, encryption, flash memory, 100 starts | A real board. No result is recorded yet |
| `test/esp_idf` | The parts of the board without Arduino, and a root with a node | QEMU, or a real board |
| `tools/bench` | A network of real boards, see [BOARD_TESTS.md](BOARD_TESTS.md) | Real boards and a computer |

If a test does not agree with a page in `docs`, find out which one is wrong. Do not change
a test only to make it pass.

## Common changes

**Another radio, storage or encryption.** Implement the interface from
[`Interfaces.h`](../src/nowtree/Interfaces.h) and put your object in `config.platform`. The library
itself does not change.

**A new message type.**

1. Add the number to `MessageType` and the content to `Messages.h`. Never use an old number again.
2. Add its size to `findLayout()` in `Codec.cpp`, and write `encode()` and `decode()`.
3. Handle it in `MeshCoreReceive.cpp`.
4. Add the exact bytes to `test/test_codec`, and the type to `test/test_fuzz`.
5. Describe it in [PROTOCOL.md](PROTOCOL.md), and its cost in `tools/airtime.py`.

**A new setting.**

1. Add it to `Config.h`, with its unit, range and default in the comment.
2. Check the range in `Config.cpp`, and test it in `test/test_config`.
3. Add it to [CONFIGURATION.md](CONFIGURATION.md).
