# NowTree radio protocol, version 1

This page describes the bytes that nodes send to each other, and how they are
protected. All numbers are little-endian. All sizes are in bytes.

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

Flags: bit 0 is the alternating status bit, bit 1 asks for an acknowledgement
now, and bit 2 means that the origin runs on battery. The other bits are 0.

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
| JOIN | 2 | end-to-end | parent 6, lastGroupCommand 2, groups 4, capabilities 2 | 45 |
| CMD | 3 | end-to-end | hopCount 1, route 6 per hop, commandId 2, data | 34 + 6 per hop + data |
| CMD_ACK | 4 | end-to-end | commandId 2 | 33 |
| GROUP_CMD | 5 | end-to-end | commandId 2, data | 33 + data |
| BETTER_ROOT | 6 | end-to-end | realRoot 1, rootId 6, rootSeq 4, channel 1 | 43 |
| ASSIGN | 7 | end-to-end | hopCount 1, route 6 per hop, commandId 2, index 2, indexEpoch 1 | 37 + 6 per hop |
| BEACON | 8 | local | see below | 45 + acknowledgement bits |
| PROBE | 9 | local | nothing | 24 |
| PROBE_REPLY | 10 | local | like BEACON, without acknowledgement bits | 45 |
| CHANNEL_MOVE | 11 | local | channel 1, moveSeq 4, remainingMs 2 | 31 |

Content of a BEACON: realRoot 1, rootId 6, rootSeq 4, distance 1, channel 1,
childCount 1, indexEpoch 1, parent 6, and then up to 64 bytes with one
acknowledgement bit for each node index.

Limits:

- `realRoot` is 0 or 1. `channel` is 1 to 13. A route has 0 to 16 hops.
- A STATUS has up to 250 bytes in ESP-NOW V1 and up to 1470 bytes in V2. All
  other messages stay within 250 bytes in both versions.

Types 16 to 20 are reserved for file transfer. A node ignores every type that it
does not know.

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

## Known limits

- All nodes share one key. Somebody who reads it from one device can send
  messages in the name of every node.
- The highest numbers are not saved. After a node restarts, a recorded message
  can be accepted one time, until the node hears the real sender again.
- A device that lost its flash memory starts at a new random number. If this is
  lower than its old number, the others drop its messages until they forget the
  old number.
