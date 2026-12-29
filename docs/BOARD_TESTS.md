# Tests on real boards

This page lists every test that ran on real boards, also the ones that failed. The tests
with Arduino ran on 2026-12-28, with the tool in [tools/bench](../tools/bench/README.md). The
tests [without Arduino](#without-arduino) ran on 2026-12-29, with small test programs.
The [scenarios](SCENARIOS.md) are different: they run in a simulator.

The tests for version 0.1.0 have ended. They found two faults in the library, and both are fixed.
One test did not reach its end, because a board failed.

## What was not tested

These were never tried on hardware. The tests are planned after the first release.

- The ESP32-C3. The ESP32-S2 and C6 were not tried either.
- A real home router. A board played the router in the channel test.
- A power failure.
- A run of 24 hours or more. The longest run took one hour.
- Random restarts of three or more boards to the end. See [Random restarts](#random-restarts).

Also not tried: Arduino core 2, core 2 and core 3 in one network, range in meters,
power use, and more than 6 boards. Without Arduino, only two ESP32 boards were tried.

## Boards

All boards in this table ran Arduino core 3.3.9, with a round of 5 seconds.

| Name | Chip | Notes |
|---|---|---|
| E1, E2 | ESP32 | |
| E3 | ESP32 | Had a poor USB cable |
| E4 | ESP32 | Stood against a large metal surface in the long runs. Failed later with low voltage |
| S1, S2 | ESP32-S3 | |

In the first session, E1, E2 and E3 were next to a computer. In the second one, they
were in other rooms with power only, and S1, S2 and E4 were at the computer.

## Short tests

| Test | Boards | Result | Numbers |
|---|---|---|---|
| Connection, statuses and commands | 2 ESP32 | passed | |
| The same | E1, E2, E3 | **failed** | E3 went silent on USB, but still sent by radio. See below |
| The same, again | E1, E2, E3 | passed | Connected in 2 to 3 s, 18 of 18 statuses, 60 of 60 commands, none ran twice |
| The same | root S1, nodes S2 and E4 | passed | Connected in 1 s, 60 of 60 commands, none ran twice |
| The same | root E4, nodes S1 and S2 | passed | Connected in 2 s, 60 of 60 commands, none ran twice |
| Boards in a row, then the middle one stops | E1, E2, E3 | passed | Connected in 3 s, 60 of 60 commands. Loss noticed after 5 s, connected again after 11 s |
| The root stops and comes back | 2 ESP32 | passed | New leader after 1 s, root back after 12 s |
| The same | E1, E2, E3 | passed | New leader after 17 s, root back after 2 s, 12 of 12 statuses |

**The failed test.** The computer was in standby for a part of the test, and the
USB cable of E3 was poor. One of them is the likely cause, but this is not proven. No
fault of the library was seen.

## Runs of 15 minutes

S1 was the root of all 6 boards. "Fresh" means that the last status was less than 3
rounds old.

| Run | Result | Numbers |
|---|---|---|
| First | passed | All 5 nodes fresh all the time. 179 of 179 statuses from each of E1, E2 and E3. Longest gap 11 s. No restart. At most 24 bytes of memory less at the end |
| Second, with link measurement | passed, with two findings | All 5 nodes fresh all the time. Longest gap 11 s. At most 128 bytes of memory less at the end |

In the first run, E4 lost its parent once. It was back after 4 seconds, and no status was
lost. In the second run, E3 restarted because somebody touched it.

**Finding 1: a weak way to the root.** E4 heard the root well enough, at -81 dBm. But the
root heard E4 only at -94 dBm, and 64 of 209 messages failed. Through S2, 0 of 41
failed. E4 still went back to the direct way again and again, and lost its parent 14
times. The choice of a parent looked only at the signal and the hops, not at failed messages.
Now failed messages count too. The test of a poor way below shows that this works. For the
simulator, see number 33 in [SCENARIOS.md](SCENARIOS.md).

**Finding 2: missing statuses.** The root also heard E1 at only -94 dBm. 5 of its 179 statuses
did not arrive, and 6 arrived twice. Most of them were not lost. The test program and the library
each count 5 seconds for themselves, so one number can be sent twice and the next one not at
all. The same was seen later on boards without any failed message.

## One hour with many commands

S1 was the root of all 6 boards, and sent about 16 commands per second. The test asked for 20.
**Passed:**

- 57,346 of 57,346 commands were confirmed.
- All 5 nodes were fresh all the time. The longest gap was 10 s.
- No board restarted. The free memory changed by at most 162 bytes between the first and
  the last quarter.
- E1 changed its parent 14 times, and the others never. E1, E2 and E3 still had the version
  without the fix for finding 1, and the root heard E1 at -94 dBm.

This run does not show if the fix works, because the signal of E4 was better than before: none
of its 12,226 messages failed.

## A poor way to the root

This test checks the fix for finding 1. S1 was the root, with the nodes S2 and E4. For 10 minutes,
every third message from E4 to the root failed on purpose. **Passed:**

- E4 moved to S2 after 4 minutes and 24 seconds, and stayed there. It changed its parent only once.
- 27 of its 82 messages to S1 failed, and 0 of 69 to S2.
- No status was missing, and the longest gap was 5 s.

The failures were made by the test program. The fix was not tested on a link that is weak by itself.

## Channel changes

E4 played the router, and changed its channel 9 times. S1 was the root, and S2, E1, E2
and E3 were nodes. **All boards followed every time.**

| Router was silent for | The root followed after |
|---|---|
| no break | 14, 16 and 13 s |
| 5 s | 10, 11 and 8 s |
| 20 s | 9, 5 and 16 s |

- The first status of each node came at most 5 s after the root.
- At most 3 statuses were lost in the whole test: 2 from E2 and 1 from E1.
- 400 of 400 commands were confirmed.

## Repeated old messages

The root S1 sent its own old messages again, as somebody who recorded them could do. The nodes
were S2 and E4, and only S2 in the second run.

| Run | Result | Numbers |
|---|---|---|
| First | passed, with finding 3 | 974 old messages sent. S2 dropped 235 and E4 236. 881 of 881 commands confirmed, none ran twice |
| Second, with the fix for finding 3 | passed | 966 old messages sent. S2 dropped 73. 881 of 881 commands confirmed, none ran twice |

**Finding 3: a false loop.** After a restart of the root, S2 got one of its own older messages
back. It took this for a loop, and left the root for about 10 s. Now only a message that a node wrote
after it chose its parent counts as a loop. In the simulator there were 253 false loops in 900
restarts before the fix, and none after it. Number 34 in [SCENARIOS.md](SCENARIOS.md) checks this.
The second run had no false loop, but one run is not enough to prove the fix on boards.

In the second run, three messages to the root failed while it was still starting. So S2 used E2 as
its parent for the rest of the test. This is how it should work, and no message was lost.

## A wrong password

E4 had a wrong password, S1 was the root, and S2 was a node. **Passed:** E4 never connected, and
the root got no status from it. S2 was not disturbed: about 24 of 24 statuses, and 60 of 60
commands.

## Random restarts

The boards restarted at random times, also the root, while commands were sent.

| Boards | Result | Numbers |
|---|---|---|
| root S1, nodes S2 and E4 | **failed** in round 14 | 13 rounds passed. All boards were connected after 4.0 s on average, and at most 6.2 s |
| root S1, node S2 | passed | 53 rounds in about 15 minutes, with 33 restarts of S1 and 39 of S2. Connected after 4.4 s on average, and at most 6.2 s. No crash, and no command ran twice |

**The failed test.** E4 restarted again and again with "Brownout detector was triggered". This
means that its voltage was too low. It did not work again, also not with a new program. The likely
cause is the cable, the USB port or the board. The program itself did not crash. Weak power can also
be a reason for its weak signal in finding 1, but this is not proven.

## Processor time

Three ESP32 boards in a row, with 5 commands per second. The numbers are the share of the
processor time that the library used.

| Processor | Root | Middle | End |
|---|---|---|---|
| 80 MHz | 1.72% | 1.37% | 0.60% |
| 160 MHz | 1.28% | 1.00% | 0.44% |

Without commands it was at most 0.17%. The network task left about 4000 of its 6144 bytes of
stack unused.

## Memory

Bytes in use, together with the Wi-Fi.

| What runs | ESP32 | ESP32-S3 |
|---|---|---|
| Wi-Fi alone | 32,756 | 34,476 |
| Node | 86,344 | 87,056 |
| Root for 20 nodes | 87,132 | 87,420 |
| Root for 100 nodes | 92,924 | 93,232 |
| Root for 320 nodes | 109,564 | 109,616 |
| Still free with a root for 320 nodes | 145,340 | 172,184 |

The first session gave the same numbers for the ESP32, within 0.1 KB.

## Without Arduino

Two other ESP32 boards, with version 0.1.1, ESP-IDF 5.5.7 and a round of 5 seconds. One was the
root and the other one the node. No program crashed.

| Test | Result | Numbers |
|---|---|---|
| Encryption, flash memory, and 100 starts and stops of the Wi-Fi, on both boards | passed | 6 of 6 tests. At most 132 bytes of memory less at the end |
| Connection and statuses | passed | Connected in 4 s |
| The node restarts | passed | Next status after 2 s |
| The root restarts | passed | Next status after 7 s |
| Connection to a board that plays the router | passed | Address after 4 s |
| The router restarts | passed | Connected again after 6 s |
| The router is off for a minute | passed | Connected again 41 s after it was back. The root waits longer after each try, up to 60 s |
| 30 minutes on the same channel as another NowTree network with three boards | passed | 358 statuses in 1,790 s. No message failed or was rejected, and the root saw only its own node |
| Commands for 10 minutes | passed, with finding 4 | 217 commands confirmed, none lost, none ran twice |
| The node restarts between commands | passed | All commands that the root took were confirmed |

The other network had its own name and password, and used Arduino. Its page showed all of
its boards during the test, but its messages were not counted.

**Finding 4: a full queue of commands.** The root sent a command every 2 seconds, in turn to the
node and to a group, and refused 62 of them. A node confirms a command to a group with its next
status, so each one took a whole round of 5 seconds, and they run one after the other. The test sent
one every 4 seconds. After about 5 minutes all 16 places were full, and then the root also refused
commands to the single node. The test counted the refused commands, but did not write the
reason. The full queue is what the code and the numbers show. This is a limit and not a fault, and
now the pages for `send()` and `sendToGroups()` describe it.

## Versions

The first session used commit `900b369`, and the second one `5594cc2`. The library code is the
same in both. The second long run used `faa16ad`, and the channel test `25ebe5c`. They
change only the test tool. The fix for finding 1 is in
`1dfa531`, which S1, S2 and E4 used in the run of one hour. The test of a poor way used
`3df0b58`, with the same library code. The first run with old messages, the wrong password and the
first random restarts used `59c9019`. The fix for finding 3 is in `4214dbb`, and both second runs used it.
