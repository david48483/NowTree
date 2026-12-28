# NowTree radio protocol, version 1

This page describes the bytes that nodes send to each other, how they are
protected, and the rules of the network. All numbers are little-endian. All sizes are in bytes.

The rules were tested in a simulator, and in short tests on [real boards](BOARD_TESTS.md).

## Words

| Word | Meaning |
|---|---|
| Node | A board that reports a status |
| Root | The board that was set up to collect all statuses |
| Leader | A node that takes the place of a missing root for some time |
| Parent | The neighbor through which a node reaches the root |
| Child | A board that uses this one as its parent |
| Hop | One step from a board to its neighbor |
| Round | The time between two statuses of a node |
| Island | A part of the network that is separated from the rest |
| Index | A small number that the root gives to each node |

## Two kinds of messages

- **End-to-end:** the first sender signs the message one time. Other nodes pass
  it on. They change only `ttl`, so the signature does not cover `ttl`.
- **Local:** only neighbors hear the message. Every node writes and signs its own.

### Header of an end-to-end message (23 bytes)

| Offset | Field | Size | Notes |
|---|---|---|---|
| 0 | networkId | 4 | Messages of other networks are dropped here |
| 4 | verType | 1 | High 3 bits: protocol version. Low 5 bits: message type |
| 5 | flags | 1 | See below |
| 6 | ttl | 1 | Hops left. Not signed |
| 7 | origin | 6 | The node that wrote the message |
| 13 | destination | 6 | All zeros means the current root |
| 19 | counter | 4 | Message number of the origin |

Flags: bit 0 is the alternating status bit of a STATUS. Bit 1 is reserved, to ask for
an acknowledgement now. This version never sets it. Bit 2 means that the origin runs
on battery. The other bits are 0.

The first sender sets `ttl` to `maxHops` plus 2. Each node that passes the message on
makes it one lower, and drops the message instead if it is 1 or less.

The destination of CMD and ASSIGN is the target node. A CMD that repeats a group command
has the group mask there, like a GROUP_CMD. STATUS, JOIN, CMD_ACK and BETTER_ROOT
travel up to the root or leader, and have only zeros there.

The destination of a GROUP_CMD is `FF 47` and then the 4 bytes of the group mask.
Bit n of the mask is group n. The first byte is a multicast address, so this can
never be the address of a device.

### Header of a local message (16 bytes)

| Offset | Field | Size |
|---|---|---|
| 0 | networkId | 4 |
| 4 | verType | 1 |
| 5 | flags | 1 |
| 6 | sender | 6 |
| 12 | counter | 4 |

Flags of BEACON and PROBE_REPLY: bits 0 to 2 are the round length (0 = 5 s,
1 = 10 s, 2 = 15 s, 3 = 30 s, 4 = 60 s). Bit 3 means that the sender runs on
battery. Bit 4 means that the sender, and its whole path to the root, accept
messages above 250 bytes. The other bits are 0.

## Message types

The content comes after the header. An 8 byte signature ends every message.
The total size includes the header and the signature.

| Type | Number | Kind | Content | Total size |
|---|---|---|---|---|
| STATUS | 1 | end-to-end | parent 6, lastGroupCommand 2, data | 39 + data |
| JOIN | 2 | end-to-end | parent 6, lastGroupCommand 2, groups 4, capabilities 2, startId 8 | 53 |
| CMD | 3 | end-to-end | hopCount 1, route 6 per hop, commandId 2, data | 34 + 6 per hop + data |
| CMD_ACK | 4 | end-to-end | commandId 2 | 33 |
| GROUP_CMD | 5 | end-to-end | commandId 2, data | 33 + data |
| BETTER_ROOT | 6 | end-to-end | realRoot 1, rootId 6, rootSeq 4, channel 1 | 43 |
| ASSIGN | 7 | end-to-end | hopCount 1, route 6 per hop, index 2, indexEpoch 1, startId 8 | 43 + 6 per hop |
| BEACON | 8 | local | see below | 45 + acknowledgement bits |
| PROBE | 9 | local | nothing | 24 |
| PROBE_REPLY | 10 | local | like BEACON, without acknowledgement bits | 45 |
| CHANNEL_MOVE | 11 | local | channel 1, moveSeq 4, remainingMs 2 | 31 |
| LAST_NUMBER | 12 | local | node 6, seen 4, highest 4 | 38 |

### Content of each type

The offsets count from the start of the message. The signature follows the last field.

**STATUS**

| Offset | Field | Size | Notes |
|---|---|---|---|
| 23 | parent | 6 | Present parent of the origin |
| 29 | lastGroupCommand | 2 | commandId of the last group command that the origin ran, or 0 |
| 31 | data | 0 to 1431 | Empty if the program did not set a status yet |

**JOIN**

| Offset | Field | Size | Notes |
|---|---|---|---|
| 23 | parent | 6 | Present parent of the origin |
| 29 | lastGroupCommand | 2 | Like in STATUS |
| 31 | groups | 4 | Bit n means group n |
| 35 | capabilities | 2 | Bit 0: accepts messages above 250 bytes. The other bits are 0 |
| 37 | startId | 8 | Random number that the origin chose at its start |

**CMD**, with H for the number of hops

| Offset | Field | Size | Notes |
|---|---|---|---|
| 23 | hopCount | 1 | H, 1 to 16 |
| 24 | route | 6 x H | All nodes on the path. The last one is the target |
| 24 + 6H | commandId | 2 | Never 0. A repeated command keeps it |
| 26 + 6H | data | 1 to 120 | |

**ASSIGN**, with H for the number of hops

| Offset | Field | Size | Notes |
|---|---|---|---|
| 23 | hopCount | 1 | H, 1 to 16 |
| 24 | route | 6 x H | Like in CMD |
| 24 + 6H | index | 2 | 0 to 511 |
| 26 + 6H | indexEpoch | 1 | 1 to 255. The index is valid only in this epoch |
| 27 + 6H | startId | 8 | The one from the JOIN |

**CMD_ACK**

| Offset | Field | Size | Notes |
|---|---|---|---|
| 23 | commandId | 2 | The command that arrived |

**GROUP_CMD**

| Offset | Field | Size | Notes |
|---|---|---|---|
| 23 | commandId | 2 | Never 0 |
| 25 | data | 1 to 120 | |

**BETTER_ROOT**

| Offset | Field | Size | Notes |
|---|---|---|---|
| 23 | realRoot | 1 | 1 for a real root, 0 for a leader |
| 24 | rootId | 6 | The better root |
| 30 | rootSeq | 4 | Its last life sign |
| 34 | channel | 1 | Its channel |

**BEACON** and **PROBE_REPLY**

| Offset | Field | Size | Notes |
|---|---|---|---|
| 16 | realRoot | 1 | 1 for a real root, 0 for a leader |
| 17 | rootId | 6 | The root of this tree |
| 23 | rootSeq | 4 | The last life sign of the root |
| 27 | distance | 1 | Hops from the sender to the root. 255 means that there is no path |
| 28 | channel | 1 | Channel of the network of the sender |
| 29 | childCount | 1 | Children of the sender |
| 30 | indexEpoch | 1 | Epoch of the indexes, or 0 if there are none |
| 31 | parent | 6 | Parent of the sender, or zeros |
| 37 | ackBits | 0 to 64 | Only in a BEACON. Index n is bit n % 8 of byte n / 8. Bit 0 is the lowest |

**PROBE** has no content.

**CHANNEL_MOVE**

| Offset | Field | Size | Notes |
|---|---|---|---|
| 16 | channel | 1 | The new channel |
| 17 | moveSeq | 4 | A lower number is an older move |
| 21 | remainingMs | 2 | Time until the move, in milliseconds |

**LAST_NUMBER**

| Offset | Field | Size | Notes |
|---|---|---|---|
| 16 | node | 6 | The node that lost its counter |
| 22 | seen | 4 | Number of the message that showed it |
| 26 | highest | 4 | Highest number of this node that the sender knows. Larger than `seen` |

Limits:

- `realRoot` is 0 or 1. `channel` is 1 to 13. A route has 1 to 16 hops.
- A STATUS has up to 250 bytes in ESP-NOW V1 and up to 1470 bytes in V2. All
  other messages stay within 250 bytes in both versions.

- The library gives a command up to 120 bytes of data, so that it fits even with 16 hops.

Types 16 to 20 are reserved for file transfer. A node ignores every type that it
does not know.

## Versions

The protocol has its own version, apart from the version of the library. It is in the
high 3 bits of `verType`, so it is 0 to 7. This page describes version 1.

- A node drops every message of another version, and reports `WrongProtocolVersion`.
  So all boards of a network need the same protocol version.
- The version goes up when an old board would read a message wrong, or would break the
  network.
- A new message type does not need a new version, because old boards ignore it.
- The number of a type never gets another meaning.

The [changelog](../CHANGELOG.md) tells which release changes the protocol.

## Receiving a message

A node checks in this order, and drops the message at the first problem:

1. Network id, protocol version, type and size. This needs no decryption.
2. The signature.
3. The message number.
4. The values of the fields.

## Keys

The key comes from the network name and password:

    PBKDF2-HMAC-SHA256(password, salt = name, 10000 rounds, 20 bytes)

The first 4 bytes are the network id, as they appear in the message. The next
16 bytes are the AES key. All nodes of a network have the same key.

Example, to check your own code. The name is `home` and the password is
`correct horse battery`:

    network id   44 ae e5 6e
    AES key      a1 d2 86 f5 d0 8f 6b 14 cc 96 e2 d8 eb 36 c3 87

## Encryption

Messages use AES-128-CCM with an 8 byte tag.

- **Nonce (12 bytes):** origin or sender 6, counter 4, verType 1, zero 1.
- **Signed but readable:** the header. In an end-to-end message, the ttl byte is
  left out, so 22 bytes remain.
- **Encrypted and signed:** the content.

## Message numbers

Each node has one counter for all its messages. The same number must never be
used twice with the same key, because that breaks the encryption.

A new node starts at a random number from 1 to 2147483648. A node whose flash
memory was erased does the same, so it is very unlikely to use its old numbers
again. At least 2147483647 numbers are left after the start.

A node reserves 1024 numbers with one write to its flash memory, before it uses
the first of them. After a restart it skips all reserved numbers. If the saved
value cannot be read, the node reports an error and does not send.

To send the same content again, for example a command without an answer, a node
writes a new message with a new number. The `commandId` stays the same, so the
command runs only once.

## Repeated messages

A node remembers the highest number of each sender, and drops a message with the
same or a lower number. It remembers end-to-end and local messages separately.
A BEACON arrives directly, but a STATUS that was sent before it can arrive later
over a longer path.

## Commands after a restart

A node does not save the numbers of the others. So after a restart, a recorded command
would look new. This prevents it:

1. At each start, the node chooses a random `startId` of 8 bytes. It is in every JOIN.
2. The root puts it into the ASSIGN, which has the present message number of the root.
3. The node ignores an ASSIGN with another `startId`. A recorded one is from an earlier
   start, so it has another one.
4. The node runs commands only after such an ASSIGN from its present root. From then on it knows
   a present number of the root, and drops all commands with a lower one.

Until then the node is in the tree, sends its statuses and passes messages on, but it does not
run or confirm a command. The root sends the command again, as it does after a lost message.
The same happens when a node gets a root that did not answer it since its start.

## A node that lost its counter

A node that was only off, for any time, still has its counter. It needs nothing from
this section. But a node whose flash memory was erased can start below its old numbers, and
then its neighbors drop its messages. They help it:

1. The node sends its normal messages. The first one is the PROBE of its scan.
2. A neighbor gets a message with a correct signature, but its number is more than 1024
   below the highest one that it knows. A working node never sends such a number. The
   neighbor drops the message as before, and answers with a LAST_NUMBER.
3. The node goes to `highest` + 1048576 + a random number below 1048576. It saves this
   first, and then it sends its messages again with new numbers.

Rules for the node:

- **`seen` must be a number that it used since its start.** No number is used twice, so this
  shows that the answer is new. A recorded answer could lead the node to numbers that it
  used after the recording, and that would break the encryption.
- **The counter only goes up.** With answers from several neighbors, the highest one counts.
- **`highest` must not be above 3221225471.** So a billion numbers always stay free.
- **The large step** is for messages that the neighbor missed before the loss. A node with a
  round of 5 seconds needs weeks to use so many numbers.

The neighbor does not accept anything that it did not accept before. If the message was a
recorded one, the real node gets an answer that it does not need, and ignores it.

**Over several hops.** Sometimes only a board further up knows the old number. It sends the
LAST_NUMBER to the board that passed the message on. That board notes `highest` - 1024 for the
node, so it only becomes stricter. If it hears the node itself, it tells the node at once. If
not, it does the same with the next message of the node, one hop closer to it.

After a broadcast, about six neighbors answer, within 20 ms. A board sends the same
LAST_NUMBER at most once in 100 ms.

## The tree

Each board starts as the leader of its own tree, and then joins better ones. A
real root is better than a temporary leader. Between two of the same kind, the
one with the lower address is better.

**Life signs.** The root publishes a new `rootSeq` in its BEACON in every round.
It comes from the message counter of the root, so it grows also after a restart.
Each node sends its own BEACON with the new number, at a random time within a
quarter of a round after it arrived from its parent. So one life sign goes
through the whole tree like a wave. A node without news from its parent still
sends a BEACON after one and a half rounds, and it asks the parent with a PROBE.

**Choosing a parent.** Each neighbor has a cost, and the lowest one wins:

| Part | Cost |
|---|---|
| Each hop to the root | 100 |
| Signal less than 10 dB above the limit | 5 for each dB |
| Runs on battery | 50 |
| Each child that it already has | 2 |
| Failed messages to it | 30 for each, up to 240 |

The signal shows only how well a node hears its neighbor. The other direction can be
much worse, for example with a bad antenna, and then messages fail. This cost goes
down by 3 with each message that arrives, and by 5 in each minute. So a node stays
with a longer way that works, and tries the short one again after some minutes.

A new parent must be at least 40 better than the present one, so the tree does
not jump back and forth. A board with too many children or too many hops, or
with a signal below the limit, is not chosen.

**No loops.** A node takes a new parent only if its life sign is newer than the
own one, or if it has the same life sign and is closer to the root than this node
ever was with it. A board below this node cannot fulfill this. If no neighbor
does, the node waits without a parent for the next life sign. If a node gets its
own message back from below, it leaves its parent. This is only true for a message
that it wrote after it chose this parent. An older one went to another parent, and
can still be on its way, for example after a restart of the root.

**Silence.** A root or a parent is gone after `missedRounds` and a half without a
sign. Three failed sends in a row are enough to leave a parent earlier. A node
without a root leads its own tree. It remembers old roots for 10 minutes, so old
news cannot bring them back.

## Statuses and indexes

A node sends one STATUS in each round, at its own time. Each node on the path
passes it to its parent. A STATUS also names the parent, so the root knows the
path to each node.

A new node sends a JOIN with its groups. The root answers with an ASSIGN, which
gives the node an index. The node sends its JOIN again until the ASSIGN arrives,
so an ASSIGN needs no CMD_ACK. It also sends it again after a new parent, after
new groups, and about every 60 rounds.

The BEACON of the root has one bit for each index. It repeats the alternating bit
of the last STATUS of that node, and all nodes pass the bits on. When a node sees
its bit, it uses the other value next time. If no answer comes for several
rounds, it sends a JOIN again. The root saves the indexes. If it loses them, it
chooses a new `indexEpoch`, and all nodes ask for a new index.

## Commands

A node runs commands only after an ASSIGN since its start, see "Commands after a restart".

**To one node.** The root writes the whole path into the CMD. The last hop is the
target. The node runs it and answers with a CMD_ACK. Without an answer, the root
sends it again with the same `commandId`. The node remembers the last ids, so it
runs a command only once. If its program refuses a command, it does not
answer. The root sends the commands to one node one after the other.

**To groups.** The root broadcasts a GROUP_CMD. A node repeats it once, but only
if a node below it is in one of the groups, or if it does not know the groups of
all nodes below. Each STATUS has the id of the last group command. After a round,
the root sends a direct copy to each member that is still missing. This copy is a
CMD with the group mask as its destination.

## Channels

**Scan.** A node sends two PROBE messages on each channel, and listens for 60 ms.
It scans when it starts, and when it is without a parent for more than a round. A
temporary leader also scans later, first often and then less and less, up to the
scan interval. A real root does not scan after its start.

**Islands.** A board that finds two trees on different channels joins the better
one. It tells the other one with a BETTER_ROOT, and the leader there moves its
whole tree.

**Moving.** The leader sends a CHANNEL_MOVE with a countdown of 3 seconds. Each
node repeats it three times, with the time that is left. Then all of them change
at about the same moment. A node that misses it finds the others with a scan.

**A new root** looks for its router first. Then it visits every channel, and sends
a BEACON and a CHANNEL_MOVE three times on each one.

**The router.** When a root loses its router, it looks on all channels, one at a
time. It is away for a moment, and then listens to its nodes before the next look.
If the router is on another channel, the root looks there a second time after one
second. Only then the network moves. Without a router the network stays where it
is, and the root looks again after 5 seconds, and later up to every minute.

**Old CHANNEL_MOVE messages.** `moveSeq` comes from the same counter as `rootSeq`.
A node drops a CHANNEL_MOVE that is older than the life sign before the present
one. Otherwise somebody could record one near the root, and use it later on a node
that never heard it.

## Known limits

- All nodes share one key. Somebody who reads it from one device can send
  messages in the name of every node.
- The highest numbers are not saved. After a node restarts, a recorded message
  can be accepted one time, until the node hears the real sender again. This is not
  true for commands. After the root restarts, it can accept a recorded status.
- A device that lost its flash memory can use some of its old numbers again, before a
  neighbor tells it the last one, or if no neighbor remembers it. The random start makes
  this very unlikely.
- Somebody can stop a message on its way, and deliver it later to a node that got
  no newer message from the same sender. The signature is still correct then.
