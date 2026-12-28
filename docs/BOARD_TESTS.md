# Tests on real boards

This page lists every test that ran on real boards, also the ones that failed. All of
them ran on 2026-12-28, with the tool in [tools/bench](../tools/bench/README.md).
The [scenarios](SCENARIOS.md) are different: they run in a simulator.

**The tests are not finished.** A run of one hour with 20 commands per second is still
going on, and has no result here yet. It also tests the fix for finding 1 below.

## What was not tested

These were never tried on hardware. The tests are planned after the first release.

- The ESP32-C3. The ESP32-S2 and C6 were not tried either.
- A real home router. A board played the router in the channel test.
- A power failure.
- A run of 24 hours or more. The longest finished run took 15 minutes.

Also not tried: Arduino core 2, core 2 and core 3 in one network, range in meters,
power use, and more than 6 boards.

## Boards

All boards ran Arduino core 3.3.9, with a round of 5 seconds.

| Name | Chip | Notes |
|---|---|---|
| E1, E2 | ESP32 | |
| E3 | ESP32 | Had a poor USB cable |
| E4 | ESP32 | Stood against a large metal surface in the long runs |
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
Now failed messages count too. In the simulator this helps, see number 33 in
[SCENARIOS.md](SCENARIOS.md). It is not proven on real boards yet.

**Finding 2: missing statuses.** The root also heard E1 at only -94 dBm. 5 of its 179 statuses
did not arrive, and 6 arrived twice. The cause is not known yet.

## Channel changes

E4 played the router, and changed its channel 9 times. S1 was the root, and S2, E1, E2
and E3 were nodes. **All boards followed every time.**

| Router was silent for | The root followed after |
|---|---|
| no break | 14, 16 and 13 s |
| 5 s | 10, 11 and 8 s |
| 20 s | 9, 5 and 16 s |

- The first status of each node came at most 5 s after the root.
- 3 statuses were lost in the whole test: 2 from E2 and 1 from E1.
- 400 of 400 commands were confirmed.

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

## Versions

The first session used commit `900b369`, and the second one `5594cc2`. The library code is the
same in both. The second long run used `faa16ad`, and the channel test `25ebe5c`. They
change only the test tool. The fix for finding 1 came after all tests on this page, in `1dfa531`.
