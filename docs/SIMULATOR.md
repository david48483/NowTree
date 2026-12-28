# Simulator

The simulator runs many NowTree boards on a computer, without hardware. Time is
simulated, so an hour of network time can take a few seconds. It is a tool for the tests of this
library. You do not need it to use the library.

The code is in `sim/`. Everything is in the namespace `nowtree::sim`.

## Example

This network has a root and one node. The root loses power after one minute.

```cpp
#include "FixedTreeProgram.h"
#include "Report.h"
#include "World.h"

using namespace nowtree::sim;

World world(1);  // The seed. The same seed gives the same run.

FixedTreeConfig rootConfig;
FixedTreeConfig nodeConfig;
nodeConfig.parent = 0;  // The first board gets the number 0.
const NodeIndex root = world.addNode({0, 0}, FixedTreeProgram::factory(rootConfig));
world.addNode({40, 0}, FixedTreeProgram::factory(nodeConfig));

world.powerOnAll();
world.events().at(60 * kSecond, [&] { world.powerOff(root); });
world.run(120 * kSecond);

writeTree(world, 0, std::cout);
writeSummary(world, 0, std::cout);
```

`FixedTreeProgram` is only a small test program with a fixed parent.
`CoreProgram` runs the real network code of NowTree, and plays the router for a
root. `CoreLog` keeps what happened in it. The scenarios in
[SCENARIOS.md](SCENARIOS.md) use it. It has a fast replacement for the encryption,
`SimCrypto`, which protects nothing. A test can give it the real one instead.

To run your own code on a board, write a class that implements `INodeProgram`. It gets a
`NodeHost`, which has the radio, the clock, the random numbers and the storage
of the board, behind the interfaces in `nowtree/Interfaces.h`.

There is also a small command line program, `sim/main.cpp`:

```
g++ -std=c++11 -O1 -Isrc -Isim sim/*.cpp src/nowtree/*.cpp \
    src/nowtree/internal/*.cpp -o simulator
./simulator 20 1 0.2 results
./simulator measure
```

The arguments are the number of nodes, the seed, the loss from 0 to 1, and a
folder for the CSV files. The folder must exist. With `measure`, it runs the real
network code in networks of 10 to 320 nodes, and prints their channel use.

## What can happen in a run

| Event | Function |
|---|---|
| A board gets or loses power | `powerOn()`, `powerOnAll()`, `powerOff()` |
| A board moves | `move()` |
| A board changes to battery or mains power | `setOnBattery()` |
| The router turns on or off, or changes its channel | `routerOn()`, `routerOff()`, `setRouterChannel()` |
| A wall between two boards | `medium().setLinkLoss()` |
| More or less loss everywhere | `medium().setExtraLoss()` |

Call them between two runs, or plan them with `events().at()`. A board that
loses power loses everything except its storage. Each network number has its own
router, so two networks can run side by side.

## The radio model

**Time on air.** The speed is 1 Mbps. A frame with P bytes needs
`192 + 8 * (43 + P)` microseconds. Before each try, a node waits 50 us and then
0 to 31 random slots of 20 us, which is 310 us on average. An acknowledgement
takes 314 us more. A test checks that two nodes without loss match these
numbers within 1%.

**Distance.** With the default settings, nothing is lost up to 60 meters, and
nothing arrives after 100 meters. The loss grows smoothly between them.

**Sharing the air.** A node waits while it hears another node. Two nodes that
choose the same slot collide.

**Collisions.** Two frames that overlap at a receiver are both lost there. If
one is at least 10 dB stronger, that one survives. Two nodes that do not hear
each other can send at the same time, and then a node between them gets
nothing. A node that sends cannot receive.

**Unicast.** The receiver acknowledges each frame. Without an acknowledgement,
the sender tries again up to 7 times, and the random wait can double each time.
An acknowledgement can get lost too. Then the sender may report a failure for a
message that did arrive.

**Broadcast.** It is sent once, and nobody acknowledges it.

**Channels.** Only nodes on the same channel hear each other. A node that
arrives on a channel in the middle of a frame cannot receive that frame.

## What is measured

| Measurement | Where |
|---|---|
| Messages that arrived, copies, and time until arrival | `metrics().delivery()` |
| Part of the nodes with a recent message | `metrics().freshShare()` |
| Time until the tree is complete and stops changing | `metrics().settleTime()` |
| Parent changes of a node | `metrics().parentChanges()` |
| Channel use, calculated like in the cost tables | `channelUse()` |
| Time with a signal in the air | `busyShare()` |
| How often a program had to run | `host().wakeUps()` |
| Lost frames, by reason | `medium().counters()` |

The programs must report their parent and their messages with the `report`
functions of `NodeHost`. Call `restartMeasurement()` when the network is ready,
so that the start does not count. A message that is still on its way at the end
counts as not arrived.

`writeTree()` and `writeSummary()` print text. `writeNodesCsv()` writes one line
for each node, and `writeTimelineCsv()` writes one line for each change.

## Limits

The model is theory. It was not compared with real boards yet.

- The number of tries, the 10 dB, the 60 meters and the 100 meters are
  assumptions, not measurements. You can change them in `RadioConfig`.
- All boards have the same range. The sending power is ignored.
- Channels do not disturb each other. On real boards, close channels do.
- Wi-Fi traffic of the root and of other people does not use air time.
- The times that a root needs to look for its router, to connect, and to notice
  that it is gone, are guesses.
- All clocks run at exactly the same speed, and the programs need no time to
  run.
- A signal that is too weak to receive does not disturb others.
