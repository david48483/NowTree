<!-- Created by tools/airtime.py. Do not edit. Run: python3 tools/airtime.py --write-doc -->

# Radio cost

All nodes on one channel share the same airtime. This page shows how much of it
NowTree uses, so you can choose a round length and a status size.

**All numbers here are theory.** They come from a formula, and one table compares
it with a simulation. These times were not measured on real boards yet.

To calculate your own network, run:

```
python3 tools/airtime.py --nodes 20 --hops 3 --round 5 --status-bytes 16
```

## Words

- **N**: the number of nodes.
- **H**: the average number of hops from a node to the root.
- **Round**: the time between two reports of the same node.
- **Relay**: a node that passes messages down the tree. We count N/3 relays.
- **Channel use**: the part of the time that the channel is busy.

## Formula

The data rate is 1 Mbps, the default of ESP-NOW. P is the message size in bytes.

```
broadcast [us] = 50 + 310 + 192 + 8 * (43 + P)
unicast   [us] = broadcast + 314
```

- 50: the quiet time before a send.
- 310: the average random wait before a send.
- 192: the preamble, sent before every frame.
- 43: the bytes that ESP-NOW and Wi-Fi add.
- 314: the hardware ACK of a unicast.
- A message above 250 bytes needs ESP-NOW V2. It adds 7 more bytes for each
  extra part of up to 250 bytes.

We assume that:

- All nodes hear each other. This is the worst case for capacity.
- No message is lost or sent again.
- The status has 16 bytes of data, if the table does not say another size.

The design limit is **30% channel use**. The rest is for collisions and for Wi-Fi.

## One message

| Message | Bytes | One send [ms] | Number of sends | Measured [ms] |
|---|---|---|---|---|
| STATUS | 55 | 1.65 | H | not yet |
| BEACON, N=20 | 48 | 1.28 | 1 per node | not yet |
| BEACON, N=320 | 85 | 1.58 | 1 per node | not yet |
| JOIN | 53 | 1.63 | H | not yet |
| ASSIGN, H=3 | 61 | 1.70 | H | not yet |
| CMD, H=3 | 68 | 1.75 | H | not yet |
| CMD_ACK | 33 | 1.47 | H | not yet |
| GROUP_CMD | 49 | 1.29 | 1 per relay, about N/3 | not yet |
| CHANNEL_MOVE | 31 | 1.14 | 3N | not yet |
| PROBE | 24 | 1.09 | 1 per channel | not yet |

## Airtime by number of nodes

In milliseconds, with H=3.

| Event | 10 | 20 | 50 | 100 | 200 | 320 |
|---|---|---|---|---|---|---|
| All statuses | 50 | 99 | 248 | 495 | 990 | 1584 |
| All beacons, with the acknowledgements | 13 | 26 | 66 | 136 | 291 | 504 |
| **Full round** | 62 | 125 | 313 | 631 | 1281 | 2088 |
| Full round, plus one ACK message per status | 106 | 213 | 534 | 1073 | 2166 | 3503 |
| Command to one node, and its CMD_ACK | 10 | 10 | 10 | 10 | 10 | 10 |
| Command to a group | 5 | 9 | 22 | 44 | 86 | 138 |
| Channel move | 34 | 69 | 172 | 343 | 686 | 1098 |
| JOIN from all nodes | 49 | 98 | 245 | 490 | 980 | 1569 |
| ASSIGN to all nodes, the answer to JOIN | 51 | 102 | 255 | 509 | 1019 | 1630 |

The beacon carries one acknowledgement bit for each node. For 320 nodes this adds
40 bytes to a beacon. One ACK message per status would add 1415 ms to every
round.

## Channel use

| Network | 10 | 20 | 50 | 100 | 200 | 320 |
|---|---|---|---|---|---|---|
| H=2, every 5 s | 0.9% | 1.8% | 4.6% | 9.3% | 19.0% | **31.2%** |
| H=3, every 5 s | 1.2% | 2.5% | 6.3% | 12.6% | 25.6% | **41.8%** |
| H=4, every 5 s | 1.6% | 3.2% | 7.9% | 15.9% | **32.2%** | **52.3%** |
| H=2, every 10 s | 0.5% | 0.9% | 2.3% | 4.7% | 9.5% | 15.6% |
| H=3, every 10 s | 0.6% | 1.2% | 3.1% | 6.3% | 12.8% | 20.9% |
| H=4, every 10 s | 0.8% | 1.6% | 4.0% | 8.0% | 16.1% | 26.2% |

Bold means above the 30% limit.

### Compared with the simulation

The simulator runs the real network code, with a simulated radio. Each network
ran for 10 minutes after its start, without losses. The formula uses the average
number of hops of the same network.

| Nodes | Round | H | Formula | Measured in simulation |
|---|---|---|---|---|
| 10 | 5 s | 1.20 | 0.7% | 0.7% |
| 20 | 5 s | 1.55 | 1.5% | 1.6% |
| 50 | 5 s | 1.44 | 3.7% | 3.8% |
| 100 | 5 s | 1.72 | 8.4% | 8.7% |
| 200 | 10 s | 1.51 | 7.9% | 8.2% |
| 320 | 10 s | 1.77 | 14.4% | 14.8% |

The simulation uses a little more than the formula. The formula does not count
the beacons of the root, and a JOIN that every node repeats every few minutes.

The simulator counts the air time of each message with the same formula. So this
checks how many messages the network sends, and not how long one of them takes.

## Largest network

The largest N that stays inside the 30% limit.

| Network | Every 5 s | Every 10 s | Every 30 s |
|---|---|---|---|
| Tree, H=2 | 308 | 583 | 1488 |
| Tree, H=3 | 232 | 450 | 1212 |
| Tree, H=4 | 186 | 364 | 1014 |
| Flood, no ACK | 33 | 47 | - |
| Flood, with ACK | 24 | 34 | - |

- This is a radio limit only. Memory and CPU load are not included.
- In a flood, every node repeats every message. NowTree does not do this. The rows
  show why it uses a tree.
- For 320 nodes, report every 10 seconds.
- Networks on the same channel share the same 30%.

## Status size

Channel use is for H=3 and a round of 5 seconds.

| Status data [bytes] | Full message [bytes] | One send [ms] | Channel use, 20 nodes | Max nodes: 5 s, H=2 | Max nodes: 5 s, H=3 | Max nodes: 10 s, H=3 |
|---|---|---|---|---|---|---|
| 1 | 40 | 1.53 | 2.3% | 322 | 246 | 474 |
| 16 | 55 | 1.65 | 2.5% | 308 | 232 | 450 |
| 50 | 89 | 1.92 | 2.8% | 278 | 207 | 403 |
| 100 | 139 | 2.32 | 3.3% | 243 | 178 | 349 |
| 211 | 250 | 3.21 | 4.4% | 190 | 136 | 268 |

A status of 1 byte costs almost the same as 16 bytes. Most of the cost is fixed.

## File transfer

File transfer is planned for version 0.2. It does not exist yet.

The table shows the time to send a file of 1 MB to all nodes, with H=3.

| Nodes | V1, quiet | V2, quiet | V1, not quiet | V2, not quiet | One by one, V1 |
|---|---|---|---|---|---|
| 20 | 2.4 min | 1.7 min | 6 min | 4.3 min | 52 min |
| 100 | 12 min | 8 min | 27 min | 19 min | 4.4 h |
| 320 | 40 min | 28 min | 85 min | 59 min | 14 h |

- **Quiet**: the other messages wait, and the file uses 85% of a quiet window. This
  number is a guess. A quiet window is 2 rounds long. After it comes a pause of at
  least 1 second, for one normal round.
- **Not quiet**: the file uses up to 30% of the time.
- **One by one**: every node gets its own copy, at up to 30% of the time.
- The round is 5 seconds for up to 100 nodes, and 10 seconds above that.
- One V1 chunk has 208 data bytes and takes 2.80 ms. One V2 chunk has
  1024 data bytes and takes 9.55 ms.
