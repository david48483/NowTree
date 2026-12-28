# Configuration

Only the network name and password are required. Every other setting has a
default that works.

```cpp
#include <Arduino.h>
#include <NowTree.h>

nowtree::Error startRoot(nowtree::Root& root) {
  nowtree::RootConfig config;
  config.network.name = "home";
  config.network.password = "change-this-password";
  config.wifi.ssid = "my-router";
  config.wifi.password = "my-router-password";
  config.roundInterval = nowtree::Round::Seconds10;
  config.maxNodes = 100;

  const nowtree::ConfigCheck check = config.validate();
  if (!check.ok()) {
    // For example "maxNodes" and "Use 1 to 512 nodes."
    Serial.printf("%s: %s\n", check.field, check.message);
  }
  return root.begin(config);
}
```

- All settings are normal values. You can fill them from code, from flash memory
  or from a web page. The example
  [SavedConfig](../examples/SavedConfig/SavedConfig.ino) loads them from flash
  memory.
- `begin()` copies the settings. A later change in your object does nothing.
- `begin()` also calls `validate()`, and returns `Error::InvalidConfig` if a
  setting is wrong. `validate()` tells which one.
- `validate()` does not know the board. If the board cannot use a setting,
  `begin()` returns `Error::NotSupported`.
- The library does not save your settings. It saves the key that it makes from the
  name and password, see [SECURITY.md](../SECURITY.md).

## Which settings must be the same

| Setting | On all boards |
|---|---|
| `network.name`, `network.password` | Must be the same |
| `radio.channel` | The same, if you set a fixed channel |
| `radio.countryCode` | Should be the same, so that every board can use the same channels |
| `tree.*` | Should be the same |
| All others | Can be different |

You set the length of a round only at the root. The nodes learn it.

## Settings of nodes and roots

### Network

| Setting | Default | Range |
|---|---|---|
| `network.name` | required | 1 to 32 bytes |
| `network.password` | required | 12 to 64 bytes |

A letter that is not English can take more than one byte. Do not use the password
of your Wi-Fi, because every node holds this one.

### Radio

| Setting | Default | Range |
|---|---|---|
| `radio.channel` | `kAutoChannel` | 1 to 13, or `kAutoChannel` |
| `radio.espNowVersion` | `EspNowVersion::V1` | `V1` or `V2` |
| `radio.countryCode` | `"01"` | `"01"`, or two capital letters |
| `radio.txPowerDbm` | `kMaxTxPower` | 2 to 20 dBm, or `kMaxTxPower` |

- **`channel`:** with `kAutoChannel` the boards find each other on any channel, and
  follow the router. With a fixed channel a board never leaves it. Then the root
  can only use a router on that channel.
- **`countryCode`:** `"01"` is safe everywhere and allows channels 1 to 11. **If your
  router uses channel 12 or 13, set your country**, for example `"IL"`. If not, the
  root never finds it.
- **`espNowVersion`:** `V1` sends up to 250 bytes and works on every board. `V2`
  sends up to 1470 bytes and needs Arduino core 3.2 or newer. On an older core,
  `begin()` returns `Error::NotSupported`. Both can be in one network. But a status
  above 211 bytes needs V2 on every board on the way to the root. If one of them has V1,
  `setStatus()` returns `Error::PayloadTooLarge`, and `onDiagnostic()` names the board.
- **`txPowerDbm`:** `kMaxTxPower` is the most that the country allows.

### Tree

| Setting | Default | Range |
|---|---|---|
| `tree.maxHops` | 8 | 1 to 16 |
| `tree.maxChildren` | 16 | 1 to 64 |
| `tree.minRssi` | -85 dBm | -95 to -50 |
| `tree.missedRounds` | 3 | 2 to 10 |

- **`maxHops`:** the longest path to the root. Each hop sends the message again.
- **`maxChildren`:** how many boards can use this one as their parent.
- **`minRssi`:** the weakest signal of a parent. A higher value gives better but
  shorter links, so more hops are needed.
- **`missedRounds`:** a board is gone after this many rounds without a sign, plus
  half a round. With the defaults this is 17.5 seconds. A low value reacts
  faster, but lost messages can look like a board that is gone.

### Task

| Setting | Default | Range |
|---|---|---|
| `task.stackSizeBytes` | `kAutoTask`, now 6144 | 2048 to 32768 |
| `task.priority` | `kAutoTask`, now 10 | 1 to 24 |
| `task.core` | `kAnyCore` | 0, 1 or `kAnyCore` |

This is the task that runs the network. On an ESP32, about 4000 of the
6144 bytes stayed unused in a [test](BOARD_TESTS.md). The automatic values can still change. Your `on...()` functions run in
another task, which has no settings. It has a stack of 8192 bytes.

### Logger and own classes

| Setting | Default |
|---|---|
| `logger` | null, no log |
| `platform.radio` | null, ESP-NOW |
| `platform.storage` | null, the flash memory (NVS) |
| `platform.crypto` | null, mbedTLS |
| `platform.clock` | null, the timer of the board |
| `platform.random` | null, the random generator of the board |

Your objects must stay alive until `end()` returns. The interfaces are explained in
[`Interfaces.h`](../src/nowtree/Interfaces.h). A root with its own `platform.radio`
cannot use `wifi.ssid`.

## Settings of a node

| Setting | Default | Range |
|---|---|---|
| `groups` | `kNoGroups` | any of the groups 0 to 31 |
| `channel.scanIntervalSeconds` | 60 | 15 to 3600 |
| `receive.queueLength` | 32 | 1 to 256 |

- **`groups`:** for example `nowtree::group(2) | nowtree::group(7)`.
- **`scanIntervalSeconds`:** only a temporary leader uses it, when there is no root.
  It looks for other parts of the network on other channels. At first it looks more
  often, and later at about this pace.
- **`queueLength`:** commands that wait for your program. When the queue is full, a
  new command is not confirmed, and the root sends it again.

## Settings of a root

| Setting | Default | Range |
|---|---|---|
| `wifi.ssid` | empty, no router | up to 32 bytes |
| `wifi.password` | empty | empty, or 8 to 64 bytes |
| `roundInterval` | `Round::Seconds5` | `Seconds5`, `10`, `15`, `30` or `60` |
| `maxNodes` | 32 | 1 to 512 |
| `delivery.commandRetries` | 3 | 0 to 10 |
| `receive.queueLength` | 32 | 1 to 256 |
| `receive.maxStatusBytes` | 211 | 1 to 211 with V1, 1 to 1431 with V2 |

- **`wifi`:** the router must use 2.4 GHz. With a password it must use WPA2 or newer.
- **`roundInterval`:** each node reports once in a round. Use 5 seconds for up to
  about 100 nodes, and 10 seconds or more above that.
- **`maxNodes`:** a node that comes after the table is full is not accepted, and
  `onDiagnostic()` reports `TableFull`.
- **`commandRetries`:** how many more times a command is sent without an answer. The
  root waits 1 second for an answer, and 0.2 seconds more for each hop.
- **`queueLength`:** when the queue is full, a new status replaces the old one of the same
  node. If there is none, the oldest status is deleted, and `stats().droppedEvents`
  goes up.
- **`maxStatusBytes`:** a larger status is dropped, and `stats().droppedEvents` goes up.

## Change a setting while the library runs

| Function | On |
|---|---|
| `setGroups()` | node |
| `setRoundInterval()` | root |
| `setPowerSource()` | both |
| `setLogger()` | both |

For every other setting, call `end()` and then `begin()` again.

## What a setting costs

**Radio time.** All boards on one channel share it, so this is what limits the size
of a network. The tables are in [COST.md](COST.md).

| Change | Effect on the radio time |
|---|---|
| Half the `roundInterval` | about twice as much |
| A larger status | 8 microseconds for each byte, on each hop |
| More hops, from a higher `minRssi` for example | each hop sends every status again |
| 8 more nodes | one more byte in the BEACON of each board, once in a round |

**Memory.** The numbers in this table come from the code. On an ESP32, a node and the
Wi-Fi used 86 KB together, and a root for 320 nodes 110 KB, see [BOARD_TESTS.md](BOARD_TESTS.md). `begin()` takes all memory, and returns `Error::NoMemory` if there is
not enough.

| Setting | Memory |
|---|---|
| `receive.queueLength` of a node | 120 bytes for each place, 3840 by default |
| `receive.queueLength` of a root | `maxStatusBytes` for each place, 6752 by default |
| `maxNodes` | about 64 bytes for each node, and more with `onNodeState()` or `onNodePower()` |
| `EspNowVersion::V2` | about 15 KB more than V1 |
