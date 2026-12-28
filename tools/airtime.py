#!/usr/bin/env python3
"""Calculates how much radio time a NowTree network uses.

This file holds the airtime formula, the message sizes and the text of
docs/COST.md. It needs only the Python standard library.

It does not simulate a network. It has no collisions, no lost messages and no
retries. All results are theory, not measurements.

Examples:
    python3 tools/airtime.py --nodes 20 --hops 3
    python3 tools/airtime.py --nodes 320 --round 10 --status-bytes 50
    python3 tools/airtime.py --write-doc    Create docs/COST.md again.
    python3 tools/airtime.py --check-doc    Fail if docs/COST.md is old.
"""

import argparse
import math
import sys
from pathlib import Path

DOC_PATH = Path(__file__).resolve().parent.parent / "docs" / "COST.md"

# --- Radio constants (802.11b with a long preamble) ---

DIFS_US = 50  # Quiet time that must pass before a node may send.
BACKOFF_US = 310  # Average random wait: 15.5 slots of 20 us.
PREAMBLE_US = 192  # Sent before every frame. The data rate does not change it.
ACK_US = 314  # Hardware ACK at 1 Mbps: 10 us gap + preamble + 14 bytes.
RATES_MBPS = (1.0, 2.0, 5.5, 11.0)  # Other rates use a different preamble.

# --- ESP-NOW constants ---

FRAME_OVERHEAD_BYTES = 43  # Bytes that ESP-NOW and Wi-Fi add to a message.
ELEMENT_BYTES = 250  # ESP-NOW V2 splits a longer message into elements.
ELEMENT_HEADER_BYTES = 7  # The first header is already in the 43 bytes.
V1_MAX_BYTES = 250
V2_MAX_BYTES = 1470

# --- NowTree message sizes ---
# Keep these equal to the sizes that the message codec creates.

STATUS_BASE_BYTES = 39  # A STATUS message without the user data.
BEACON_BASE_BYTES = 45  # A BEACON without the acknowledgement bits.
JOIN_BYTES = 53
CMD_BASE_BYTES = 50  # A CMD with 16 data bytes, without the route.
ROUTE_HOP_BYTES = 6  # Added to a CMD and an ASSIGN for every hop in the route.
CMD_ACK_BYTES = 33
ASSIGN_BASE_BYTES = 43  # An ASSIGN without the route.
GROUP_CMD_BYTES = 49  # With 16 data bytes.
CHANNEL_MOVE_BYTES = 31
PROBE_BYTES = 24
FILE_CHUNK_BASE_BYTES = 30
MAX_STATUS_BYTES = V2_MAX_BYTES - STATUS_BASE_BYTES

# --- Design choices ---

MAX_UTILIZATION = 0.30  # The rest is for collisions and for Wi-Fi.
CHANNEL_MOVE_REPEATS = 3
DEFAULT_STATUS_BYTES = 16
DEFAULT_HOPS = 3

# --- File transfer (planned for version 0.2) ---

FILE_BYTES = 1024 * 1024
V1_CHUNK_BYTES = 208
V2_CHUNK_BYTES = 1024
QUIET_UTILIZATION = 0.85  # A guess. It must be checked in the simulator.
QUIET_ROUNDS = 2  # Length of one quiet window, in rounds.
MIN_PAUSE_MS = 1000  # Shortest pause between two quiet windows.


# --- Simulated networks ---
# Printed by "simulator measure". docs/SIMULATOR.md shows how to build it.
# Nodes, round in seconds, average hops, and channel use in percent.
SIMULATED = (
    (10, 5, 1.20, 0.69),
    (20, 5, 1.55, 1.60),
    (50, 5, 1.44, 3.80),
    (100, 5, 1.72, 8.74),
    (200, 10, 1.51, 8.16),
    (320, 10, 1.77, 14.84),
)


# --- One message ---


def broadcast_ms(size_bytes, rate_mbps=1.0):
    """Returns the airtime of one broadcast, in milliseconds."""
    extra_elements = max(0, math.ceil(size_bytes / ELEMENT_BYTES) - 1)
    frame_bytes = (
        FRAME_OVERHEAD_BYTES + size_bytes + extra_elements * ELEMENT_HEADER_BYTES
    )
    return (DIFS_US + BACKOFF_US + PREAMBLE_US + 8 * frame_bytes / rate_mbps) / 1000


def unicast_ms(size_bytes, rate_mbps=1.0):
    """Returns the airtime of one unicast and its hardware ACK, in milliseconds.

    The ACK is always counted at 1 Mbps. This is the slowest case.
    """
    return broadcast_ms(size_bytes, rate_mbps) + ACK_US / 1000


def status_bytes(data_bytes):
    """Returns the size of a STATUS message with this much user data."""
    return STATUS_BASE_BYTES + data_bytes


def beacon_bytes(nodes):
    """Returns the size of a BEACON. It has one acknowledgement bit per node."""
    return BEACON_BASE_BYTES + math.ceil(nodes / 8)


def cmd_bytes(hops):
    """Returns the size of a CMD whose route has this many hops."""
    return CMD_BASE_BYTES + ROUTE_HOP_BYTES * hops


def assign_bytes(hops):
    """Returns the size of an ASSIGN whose route has this many hops."""
    return ASSIGN_BASE_BYTES + ROUTE_HOP_BYTES * hops


def relay_count(nodes):
    """Returns how many nodes pass messages down the tree. About one third."""
    return math.ceil(nodes / 3)


# --- The whole network ---


def all_statuses_ms(nodes, hops, data_bytes=DEFAULT_STATUS_BYTES, rate_mbps=1.0):
    """Returns the airtime of one STATUS from every node to the root."""
    return nodes * hops * unicast_ms(status_bytes(data_bytes), rate_mbps)


def all_beacons_ms(nodes, rate_mbps=1.0):
    """Returns the airtime of one BEACON from every node."""
    return nodes * broadcast_ms(beacon_bytes(nodes), rate_mbps)


def round_ms(nodes, hops, data_bytes=DEFAULT_STATUS_BYTES, rate_mbps=1.0):
    """Returns the airtime of one full round: all statuses and all beacons."""
    return all_statuses_ms(nodes, hops, data_bytes, rate_mbps) + all_beacons_ms(
        nodes, rate_mbps
    )


def separate_acks_ms(nodes, hops, rate_mbps=1.0):
    """Returns the airtime of one ACK message from the root to every node."""
    return nodes * hops * unicast_ms(CMD_ACK_BYTES, rate_mbps)


def command_ms(hops, rate_mbps=1.0):
    """Returns the airtime of a command to one node, and its CMD_ACK."""
    return hops * (
        unicast_ms(cmd_bytes(hops), rate_mbps) + unicast_ms(CMD_ACK_BYTES, rate_mbps)
    )


def group_command_ms(nodes, rate_mbps=1.0):
    """Returns the airtime of a command that goes down the whole tree."""
    return relay_count(nodes) * broadcast_ms(GROUP_CMD_BYTES, rate_mbps)


def channel_move_ms(nodes, rate_mbps=1.0):
    """Returns the airtime of moving the whole network to another channel."""
    return (
        CHANNEL_MOVE_REPEATS * nodes * broadcast_ms(CHANNEL_MOVE_BYTES, rate_mbps)
    )


def all_joins_ms(nodes, hops, rate_mbps=1.0):
    """Returns the airtime of one JOIN from every node to the root."""
    return nodes * hops * unicast_ms(JOIN_BYTES, rate_mbps)


def all_assigns_ms(nodes, hops, rate_mbps=1.0):
    """Returns the airtime of one ASSIGN from the root to every node."""
    return nodes * hops * unicast_ms(assign_bytes(hops), rate_mbps)


def utilization(
    nodes, hops, round_s, data_bytes=DEFAULT_STATUS_BYTES, rate_mbps=1.0
):
    """Returns the part of the time that the channel is busy. 0.3 is 30%."""
    return round_ms(nodes, hops, data_bytes, rate_mbps) / (round_s * 1000)


def largest_count(fits):
    """Returns the largest count that fits. fits(count) must turn false once."""
    count = 0
    while fits(count + 1):
        count += 1
    return count


def max_nodes(hops, round_s, data_bytes=DEFAULT_STATUS_BYTES, rate_mbps=1.0):
    """Returns the largest network that stays inside MAX_UTILIZATION."""
    return largest_count(
        lambda nodes: utilization(nodes, hops, round_s, data_bytes, rate_mbps)
        <= MAX_UTILIZATION
    )


def max_flood_nodes(round_s, with_ack):
    """Returns the largest network if every node repeats every message.

    NowTree does not work this way. The number shows why it uses a tree.
    """
    one_message = broadcast_ms(status_bytes(DEFAULT_STATUS_BYTES))
    if with_ack:
        one_message += broadcast_ms(CMD_ACK_BYTES)
    limit_ms = MAX_UTILIZATION * round_s * 1000
    return largest_count(lambda nodes: nodes * nodes * one_message <= limit_ms)


# --- File transfer ---


def default_round_s(nodes):
    """Returns the suggested round length for this many nodes."""
    return 5 if nodes <= 100 else 10


def file_airtime_ms(nodes, chunk_bytes):
    """Returns the airtime of one file that goes down the tree once.

    The root and every relay send each chunk one time.
    """
    chunks = math.ceil(FILE_BYTES / chunk_bytes)
    senders = relay_count(nodes) + 1
    return chunks * senders * broadcast_ms(FILE_CHUNK_BASE_BYTES + chunk_bytes)


def file_quiet_ms(nodes, chunk_bytes):
    """Returns the transfer time when the network is quiet, with the pauses.

    In each pause, the network does one normal round at MAX_UTILIZATION.
    """
    window_ms = QUIET_ROUNDS * default_round_s(nodes) * 1000
    pause_ms = max(MIN_PAUSE_MS, round_ms(nodes, DEFAULT_HOPS) / MAX_UTILIZATION)
    sending_ms = file_airtime_ms(nodes, chunk_bytes) / QUIET_UTILIZATION
    return sending_ms * (window_ms + pause_ms) / window_ms


def file_shared_ms(nodes, chunk_bytes):
    """Returns the transfer time without quiet, at MAX_UTILIZATION."""
    return file_airtime_ms(nodes, chunk_bytes) / MAX_UTILIZATION


def file_one_by_one_ms(nodes, chunk_bytes):
    """Returns the transfer time if each node gets its own copy."""
    chunks = math.ceil(FILE_BYTES / chunk_bytes)
    one_chunk = unicast_ms(FILE_CHUNK_BASE_BYTES + chunk_bytes)
    return nodes * DEFAULT_HOPS * chunks * one_chunk / MAX_UTILIZATION


# --- Tables of docs/COST.md ---
# Each function returns rows of text. The first row is the header.

NODE_COUNTS = (10, 20, 50, 100, 200, 320)


def percent(value):
    """Formats a utilization. Bold means that it is above the limit."""
    text = f"{value * 100:.1f}%"
    return f"**{text}**" if value > MAX_UTILIZATION else text


def duration(time_ms):
    """Formats a long time in minutes or hours."""
    minutes = time_ms / 60000
    if minutes < 5:
        return f"{minutes:.1f} min"
    if minutes < 120:
        return f"{minutes:.0f} min"
    hours = minutes / 60
    return f"{hours:.1f} h" if hours < 10 else f"{hours:.0f} h"


def message_table():
    """Airtime of every message type, sent once."""
    rows = [("Message", "Bytes", "One send [ms]", "Number of sends", "Measured [ms]")]

    def add(name, size, airtime, sends):
        rows.append((name, str(size), f"{airtime(size):.2f}", sends, "not yet"))

    add("STATUS", status_bytes(DEFAULT_STATUS_BYTES), unicast_ms, "H")
    add("BEACON, N=20", beacon_bytes(20), broadcast_ms, "1 per node")
    add("BEACON, N=320", beacon_bytes(320), broadcast_ms, "1 per node")
    add("JOIN", JOIN_BYTES, unicast_ms, "H")
    add("ASSIGN, H=3", assign_bytes(3), unicast_ms, "H")
    add("CMD, H=3", cmd_bytes(3), unicast_ms, "H")
    add("CMD_ACK", CMD_ACK_BYTES, unicast_ms, "H")
    add("GROUP_CMD", GROUP_CMD_BYTES, broadcast_ms, "1 per relay, about N/3")
    add("CHANNEL_MOVE", CHANNEL_MOVE_BYTES, broadcast_ms, "3N")
    add("PROBE", PROBE_BYTES, broadcast_ms, "1 per channel")
    return rows


def network_table():
    """Airtime of network events, by the number of nodes."""
    hops = DEFAULT_HOPS
    events = (
        ("All statuses", lambda n: all_statuses_ms(n, hops)),
        ("All beacons, with the acknowledgements", all_beacons_ms),
        ("**Full round**", lambda n: round_ms(n, hops)),
        (
            "Full round, plus one ACK message per status",
            lambda n: round_ms(n, hops) + separate_acks_ms(n, hops),
        ),
        ("Command to one node, and its CMD_ACK", lambda n: command_ms(hops)),
        ("Command to a group", group_command_ms),
        ("Channel move", channel_move_ms),
        ("JOIN from all nodes", lambda n: all_joins_ms(n, hops)),
        ("ASSIGN to all nodes, the answer to JOIN", lambda n: all_assigns_ms(n, hops)),
    )
    rows = [("Event",) + tuple(str(n) for n in NODE_COUNTS)]
    for name, airtime in events:
        rows.append((name,) + tuple(f"{airtime(n):.0f}" for n in NODE_COUNTS))
    return rows


def utilization_table():
    """Channel use, by hops, round length and number of nodes."""
    rows = [("Network",) + tuple(str(n) for n in NODE_COUNTS)]
    for round_s in (5, 10):
        for hops in (2, 3, 4):
            cells = tuple(percent(utilization(n, hops, round_s)) for n in NODE_COUNTS)
            rows.append((f"H={hops}, every {round_s} s",) + cells)
    return rows


def simulation_table():
    """The formula next to the channel use that the simulator measured."""
    rows = [("Nodes", "Round", "H", "Formula", "Measured in simulation")]
    for nodes, round_s, hops, measured in SIMULATED:
        formula = utilization(nodes, hops, round_s) * 100
        rows.append(
            (
                str(nodes),
                f"{round_s} s",
                f"{hops:.2f}",
                f"{formula:.1f}%",
                f"{measured:.1f}%",
            )
        )
    return rows


def max_nodes_table():
    """Largest network, by hops and round length."""
    rows = [("Network", "Every 5 s", "Every 10 s", "Every 30 s")]
    for hops in (2, 3, 4):
        cells = tuple(str(max_nodes(hops, round_s)) for round_s in (5, 10, 30))
        rows.append((f"Tree, H={hops}",) + cells)
    for name, with_ack in (("Flood, no ACK", False), ("Flood, with ACK", True)):
        cells = tuple(str(max_flood_nodes(round_s, with_ack)) for round_s in (5, 10))
        rows.append((name,) + cells + ("-",))
    return rows


def status_size_table():
    """Effect of the status size."""
    rows = [
        (
            "Status data [bytes]",
            "Full message [bytes]",
            "One send [ms]",
            "Channel use, 20 nodes",
            "Max nodes: 5 s, H=2",
            "Max nodes: 5 s, H=3",
            "Max nodes: 10 s, H=3",
        )
    ]
    for data_bytes in (1, 16, 50, 100, 211):
        size = status_bytes(data_bytes)
        rows.append(
            (
                str(data_bytes),
                str(size),
                f"{unicast_ms(size):.2f}",
                percent(utilization(20, DEFAULT_HOPS, 5, data_bytes)),
                str(max_nodes(2, 5, data_bytes)),
                str(max_nodes(3, 5, data_bytes)),
                str(max_nodes(3, 10, data_bytes)),
            )
        )
    return rows


def file_table():
    """Time to send a 1 MB file to all nodes."""
    rows = [
        (
            "Nodes",
            "V1, quiet",
            "V2, quiet",
            "V1, not quiet",
            "V2, not quiet",
            "One by one, V1",
        )
    ]
    for nodes in (20, 100, 320):
        rows.append(
            (
                str(nodes),
                duration(file_quiet_ms(nodes, V1_CHUNK_BYTES)),
                duration(file_quiet_ms(nodes, V2_CHUNK_BYTES)),
                duration(file_shared_ms(nodes, V1_CHUNK_BYTES)),
                duration(file_shared_ms(nodes, V2_CHUNK_BYTES)),
                duration(file_one_by_one_ms(nodes, V1_CHUNK_BYTES)),
            )
        )
    return rows


def markdown(rows):
    """Returns the rows as a Markdown table."""
    lines = ["| " + " | ".join(row) + " |" for row in rows]
    lines.insert(1, "|" + "---|" * len(rows[0]))
    return "\n".join(lines)


def document():
    """Returns the full text of docs/COST.md."""
    ack_extra = separate_acks_ms(320, DEFAULT_HOPS)
    v1_chunk = broadcast_ms(FILE_CHUNK_BASE_BYTES + V1_CHUNK_BYTES)
    v2_chunk = broadcast_ms(FILE_CHUNK_BASE_BYTES + V2_CHUNK_BYTES)
    return f"""\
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
broadcast [us] = {DIFS_US} + {BACKOFF_US} + {PREAMBLE_US} + 8 * ({FRAME_OVERHEAD_BYTES} + P)
unicast   [us] = broadcast + {ACK_US}
```

- {DIFS_US}: the quiet time before a send.
- {BACKOFF_US}: the average random wait before a send.
- {PREAMBLE_US}: the preamble, sent before every frame.
- {FRAME_OVERHEAD_BYTES}: the bytes that ESP-NOW and Wi-Fi add.
- {ACK_US}: the hardware ACK of a unicast.
- A message above {ELEMENT_BYTES} bytes needs ESP-NOW V2. It adds {ELEMENT_HEADER_BYTES} more bytes for each
  extra part of up to {ELEMENT_BYTES} bytes.

We assume that:

- All nodes hear each other. This is the worst case for capacity.
- No message is lost or sent again.
- The status has {DEFAULT_STATUS_BYTES} bytes of data, if the table does not say another size.

The design limit is **{MAX_UTILIZATION:.0%} channel use**. The rest is for collisions and for Wi-Fi.

## One message

{markdown(message_table())}

## Airtime by number of nodes

In milliseconds, with H={DEFAULT_HOPS}.

{markdown(network_table())}

The beacon carries one acknowledgement bit for each node. For 320 nodes this adds
{beacon_bytes(320) - BEACON_BASE_BYTES} bytes to a beacon. One ACK message per status would add {ack_extra:.0f} ms to every
round.

## Channel use

{markdown(utilization_table())}

Bold means above the {MAX_UTILIZATION:.0%} limit.

### Compared with the simulation

The simulator runs the real network code, with a simulated radio. Each network
ran for 10 minutes after its start, without losses. The formula uses the average
number of hops of the same network.

{markdown(simulation_table())}

The simulation uses a little more than the formula. The formula does not count
the beacons of the root, and a JOIN that every node repeats every few minutes.

The simulator counts the air time of each message with the same formula. So this
checks how many messages the network sends, and not how long one of them takes.

## Largest network

The largest N that stays inside the {MAX_UTILIZATION:.0%} limit.

{markdown(max_nodes_table())}

- This is a radio limit only. Memory and CPU load are not included.
- In a flood, every node repeats every message. NowTree does not do this. The rows
  show why it uses a tree.
- For 320 nodes, report every 10 seconds.
- Networks on the same channel share the same {MAX_UTILIZATION:.0%}.

## Status size

Channel use is for H={DEFAULT_HOPS} and a round of 5 seconds.

{markdown(status_size_table())}

A status of 1 byte costs almost the same as 16 bytes. Most of the cost is fixed.

## File transfer

File transfer is planned for version 0.2. It does not exist yet.

The table shows the time to send a file of 1 MB to all nodes, with H={DEFAULT_HOPS}.

{markdown(file_table())}

- **Quiet**: the other messages wait, and the file uses {QUIET_UTILIZATION:.0%} of a quiet window. This
  number is a guess. A quiet window is {QUIET_ROUNDS} rounds long. After it comes a pause of at
  least {MIN_PAUSE_MS // 1000} second, for one normal round.
- **Not quiet**: the file uses up to {MAX_UTILIZATION:.0%} of the time.
- **One by one**: every node gets its own copy, at up to {MAX_UTILIZATION:.0%} of the time.
- The round is 5 seconds for up to 100 nodes, and 10 seconds above that.
- One V1 chunk has {V1_CHUNK_BYTES} data bytes and takes {v1_chunk:.2f} ms. One V2 chunk has
  {V2_CHUNK_BYTES} data bytes and takes {v2_chunk:.2f} ms.
"""


# --- Command line ---


def report(nodes, hops, round_s, data_bytes, rate_mbps):
    """Returns a short text report about one network."""
    used = utilization(nodes, hops, round_s, data_bytes, rate_mbps)
    size = status_bytes(data_bytes)
    verdict = "above" if used > MAX_UTILIZATION else "inside"
    joining_ms = all_joins_ms(nodes, hops, rate_mbps) + all_assigns_ms(
        nodes, hops, rate_mbps
    )
    lines = [
        f"Nodes: {nodes}, hops: {hops}, round: {round_s:g} s, "
        f"status data: {data_bytes} bytes, rate: {rate_mbps:g} Mbps",
        f"STATUS message:       {size} bytes, {unicast_ms(size, rate_mbps):.2f} ms",
        f"BEACON message:       {beacon_bytes(nodes)} bytes, "
        f"{broadcast_ms(beacon_bytes(nodes), rate_mbps):.2f} ms",
        f"All statuses:         "
        f"{all_statuses_ms(nodes, hops, data_bytes, rate_mbps):.0f} ms",
        f"All beacons:          {all_beacons_ms(nodes, rate_mbps):.0f} ms",
        f"Full round:           {round_ms(nodes, hops, data_bytes, rate_mbps):.0f} ms",
        f"Command to one node:  {command_ms(hops, rate_mbps):.1f} ms",
        f"Command to a group:   {group_command_ms(nodes, rate_mbps):.0f} ms",
        f"Channel move:         {channel_move_ms(nodes, rate_mbps):.0f} ms",
        f"All nodes join:       "
        f"{joining_ms:.0f} ms, with the ASSIGN answers",
        f"Channel use:          {used:.1%}, {verdict} the {MAX_UTILIZATION:.0%} limit",
        f"Largest network:      "
        f"{max_nodes(hops, round_s, data_bytes, rate_mbps)} nodes",
    ]
    if size > V1_MAX_BYTES:
        lines.append(f"This status needs ESP-NOW V2. V1 allows {V1_MAX_BYTES} bytes.")
    lines.append("These numbers are theory, not measurements.")
    return "\n".join(lines)


def whole_number(low, high):
    """Returns an argparse type that accepts whole numbers from low to high."""

    def parse(text):
        try:
            value = int(text)
        except ValueError:
            value = None
        if value is None or not low <= value <= high:
            raise argparse.ArgumentTypeError(
                f"{text!r} is not valid. Use a whole number from {low} to {high}."
            )
        return value

    return parse


def main(arguments=None):
    """Runs the command line. Returns the exit code."""
    parser = argparse.ArgumentParser(
        description="Calculates how much radio time a NowTree network uses."
    )
    parser.add_argument(
        "--nodes", type=whole_number(1, 512), default=20, help="1 to 512 (default 20)"
    )
    parser.add_argument(
        "--hops",
        type=whole_number(1, 16),
        default=DEFAULT_HOPS,
        help="average hops to the root, 1 to 16 (default 3)",
    )
    parser.add_argument(
        "--round",
        type=int,
        choices=(5, 10, 15, 30, 60),
        default=5,
        help="seconds between two reports (default 5)",
    )
    parser.add_argument(
        "--status-bytes",
        type=whole_number(1, MAX_STATUS_BYTES),
        default=DEFAULT_STATUS_BYTES,
        help=f"user data in a status, 1 to {MAX_STATUS_BYTES} (default 16)",
    )
    parser.add_argument(
        "--rate",
        type=float,
        choices=RATES_MBPS,
        default=1.0,
        help="data rate in Mbps (default 1)",
    )
    action = parser.add_mutually_exclusive_group()
    action.add_argument(
        "--write-doc", action="store_true", help="create docs/COST.md again"
    )
    action.add_argument(
        "--check-doc", action="store_true", help="fail if docs/COST.md is old"
    )
    options = parser.parse_args(arguments)

    if options.write_doc:
        DOC_PATH.parent.mkdir(exist_ok=True)
        DOC_PATH.write_text(document(), encoding="utf-8")
        return 0
    if options.check_doc:
        if DOC_PATH.exists() and DOC_PATH.read_text(encoding="utf-8") == document():
            return 0
        print(
            "docs/COST.md is old. Run: python3 tools/airtime.py --write-doc",
            file=sys.stderr,
        )
        return 1
    print(
        report(
            options.nodes,
            options.hops,
            options.round,
            options.status_bytes,
            options.rate,
        )
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
