#!/usr/bin/env python3
"""Tests a network of real boards from one computer.

All boards run the program in tools/bench/firmware. This tool puts it on the boards,
tells each board what to be, saves everything that the boards print, and says PASS or
FAIL. tools/bench/README.md explains each test.

It needs PlatformIO, and no other package. Usage: python3 tools/bench/bench.py --help
"""

import argparse
import datetime
import getpass
import importlib.util
import os
import random
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

PROJECT = Path(__file__).resolve().parents[2]
LOGS = PROJECT / "bench-logs"

BAUD = 115200
# USB chips on ESP32 boards: Espressif itself, CP210x, CH340 and CH9102, FTDI.
ESPRESSIF = 0x303A
USB_VENDORS = {ESPRESSIF, 0x10C4, 0x1A86, 0x0403}

ROUND_S = 5
# A status is fresh if it is younger than 3 rounds. Then the root also calls a node online.
FRESH_S = 3 * ROUND_S

# The report marks a link with this share of failed sends, or with sends that take this many
# times as long as one try. It is only a hint, so the test does not fail.
POOR_FAILED = 0.1
POOR_TIMES = 2.0

# The router of "bench channels": a name and a password only for this test.
TEST_ROUTER = f"{b'nowtree bench'.hex()}:{b'only for this test'.hex()}"
# All nodes must be back this many seconds after the router.
CHANNEL_LIMIT_S = 60

# Values of DiagnosticType and DiagnosticReason in src/nowtree/Types.h.
CHANNEL_CHANGED = 0
ROUTER_LOST = 4
ROUTER_FOUND = 5
ROUTER_MOVED = 1

RESET_REASONS = {1: "power on", 2: "reset pin", 3: "restart by program", 4: "crash",
                 5: "watchdog", 6: "watchdog", 7: "watchdog", 9: "low voltage", 11: "USB reset"}
BAD_RESETS = {4, 5, 6, 7, 9}


class BenchError(Exception):
    """A problem that stops the test. The text tells the user what to do."""


# ---- Lines of the boards ----


def parse_line(line):
    """Splits "NT word name=value ..." into the word and a dictionary, or returns None."""
    if not line.startswith("NT "):
        return None
    # Only the last value, text, can have spaces.
    front, _, text = line[3:].partition(" text=")
    words = front.split()
    if not words:
        return None
    values = {}
    for word in words[1:]:
        name, equal, value = word.partition("=")
        if not equal:
            return None  # A damaged line.
        values[name] = value
    if text:
        values["text"] = text
    return words[0], values


def number(values, name):
    """Reads one number of a line. A damaged line gives 0."""
    try:
        return int(values.get(name, "0"))
    except ValueError:
        return 0


# ---- One board ----


class Clock:
    """The time of the computer. The tests of this tool use another one."""

    def now(self):
        """Gives seconds since 1970."""
        return time.time()

    def sleep(self, seconds):
        """Waits."""
        time.sleep(seconds)


class SerialPort:
    """A USB port that comes back by itself after the board restarts."""

    def __init__(self, info):
        self.name = info.device
        self.serial_number = info.serial_number
        self.port = None

    def open(self):
        """Opens the port. Returns False if it is not there now."""
        import serial
        from serial.tools import list_ports
        name = self.name
        if self.serial_number:
            # Windows can give the same board another number.
            for info in list_ports.comports():
                if info.serial_number == self.serial_number and info.device != self.name:
                    if not any(i.device == self.name for i in list_ports.comports()):
                        name = info.device
        port = serial.Serial()
        port.port = name
        port.baudrate = BAUD
        port.timeout = 0
        port.write_timeout = 1
        # On many boards these two lines are connected to the reset pin.
        port.dtr = False
        port.rts = False
        try:
            port.open()
            if hasattr(port, "set_buffer_size"):
                port.set_buffer_size(rx_size=65536)
        except (OSError, serial.SerialException):
            return False
        self.name = name
        self.port = port
        return True

    def read(self):
        """Returns the bytes that wait, or None if the port is gone."""
        import serial
        try:
            return self.port.read(self.port.in_waiting or 1)
        except (OSError, serial.SerialException, TypeError, AttributeError):
            self.close()
            return None

    def write(self, data):
        """Sends bytes. If the port is gone, they are lost."""
        import serial
        try:
            self.port.write(data)
        except (OSError, serial.SerialException, AttributeError):
            self.close()

    def close(self):
        """Closes the port."""
        if self.port is not None:
            try:
                self.port.close()
            except OSError:
                pass
        self.port = None


class Board:
    """One board on a USB port, with everything that it printed."""

    REOPEN_S = 1

    def __init__(self, port, clock):
        self.port = port
        self.clock = clock
        self.is_open = False
        self.next_open = 0
        self.rest = b""
        self.lines = []  # (time, word, values)
        self.id = {}
        self.log = None

    @property
    def mac(self):
        """The address, or an empty text if the board did not answer."""
        return self.id.get("mac", "")

    @property
    def name(self):
        """A short text for the user."""
        return f"{self.port.name} ({self.id.get('chip', '?')}, {self.mac[-5:]})"

    def write_log(self, text):
        """Adds one line with the time to the log file."""
        if self.log:
            when = datetime.datetime.fromtimestamp(self.clock.now())
            self.log.write(f"{when.isoformat(timespec='milliseconds')} {text}\n")
            self.log.flush()

    def send(self, line):
        """Sends one command."""
        if self.is_open:
            self.port.write(line.encode() + b"\n")

    def pump(self):
        """Reads what the board printed. Opens the port again if needed."""
        now = self.clock.now()
        if not self.is_open:
            if now < self.next_open:
                return
            self.next_open = now + self.REOPEN_S
            if not self.port.open():
                return
            self.is_open = True
            self.rest = b""
            self.write_log("# port open")
            # The answer has the time since the start, so a restart is never missed.
            self.send("id")
        data = self.port.read()
        if data is None:
            self.is_open = False
            self.write_log("# port closed")
            return
        *full, self.rest = (self.rest + data).split(b"\n")
        for raw in full:
            self.handle(raw.decode("utf-8", "replace").strip())

    def handle(self, line):
        """Saves one line."""
        if not line:
            return
        self.write_log(line)
        parsed = parse_line(line)
        if parsed:
            self.lines.append((self.clock.now(), *parsed))
            if parsed[0] == "id":
                self.id = parsed[1]

    def since(self, index, word):
        """Returns (time, values) of each line with this word, from an index on."""
        return [(when, values) for when, kind, values in self.lines[index:] if kind == word]

    def last(self, word, index=0):
        """Returns the values of the last line with this word, or an empty dictionary."""
        for _, kind, values in reversed(self.lines[index:]):
            if kind == word:
                return values
        return {}


# ---- All boards ----


class Bench:
    """All boards, and the steps that the tests share."""

    def __init__(self, boards, clock, say=print):
        self.boards = boards
        self.clock = clock
        self.say = say
        self.problems = []
        self.folder = None

    # -- Waiting --

    def pump(self, seconds=0.0):
        """Reads all boards for some time."""
        end = self.clock.now() + seconds
        while True:
            for board in self.boards:
                board.pump()
            if self.clock.now() >= end:
                return
            self.clock.sleep(0.02)

    def wait(self, condition, seconds, every=None):
        """Reads until condition() is true. Returns the seconds it took, or None.

        every() runs once per second, for example to ask the boards again.
        """
        start = self.clock.now()
        next_ask = start
        while True:
            self.pump()
            if condition():
                return self.clock.now() - start
            now = self.clock.now()
            if now - start >= seconds:
                return None
            if every and now >= next_ask:
                every()
                next_ask = now + 1
            self.clock.sleep(0.02)

    def ask_reports(self, boards):
        """Asks boards for their state."""
        for board in boards:
            board.send("report")

    # -- Results --

    def check(self, good, text):
        """Prints one result, and remembers it if it is bad."""
        self.say(f"  {'ok  ' if good else 'FAIL'}  {text}")
        if not good:
            self.problems.append(text)
        return good

    def start_logs(self, name):
        """Makes a new folder with one log file for each board."""
        when = datetime.datetime.fromtimestamp(self.clock.now())
        self.folder = LOGS / f"{when:%Y-%m-%d-%H%M%S}-{name}"
        self.folder.mkdir(parents=True)
        for board in self.boards:
            board.log = open(self.folder / f"{board.mac.replace(':', '')}.log", "w",
                             encoding="utf-8")
            board.write_log("# " + " ".join(f"{k}={v}" for k, v in board.id.items()))

    def close(self):
        """Closes all ports and files."""
        for board in self.boards:
            board.port.close()
            if board.log:
                board.log.close()
                board.log = None

    # -- Settings --

    def set_up(self, plan):
        """Restarts boards with new settings. plan: {board: {name: value}}."""
        marks = {}
        for board, settings in plan.items():
            for name, value in settings.items():
                mark = len(board.lines)
                board.send(f"set {name}={value}")
                saved = self.wait(lambda: any(v.get("name") == name for _, v in
                                              board.since(mark, "saved")), 5)
                if saved is None or board.last("saved", mark).get("ok") != "1":
                    raise BenchError(f"{board.name} did not save its settings. "
                                     "Disconnect it, connect it again and try again.")
            marks[board] = len(board.lines)
            board.send("restart")
        for board, settings in plan.items():
            # After the restart the board prints its id with the new role.
            role = settings.get("role", board.id.get("role"))

            def ready():
                last = board.last("id", marks[board])
                return last.get("role") == role and last.get("network") != "starting"

            # The first start makes the network key, and that takes some seconds.
            if self.wait(ready, 60, lambda: board.send("id")) is None:
                raise BenchError(f"{board.name} did not start again. Press its reset button "
                                 "and run the test again.")
            if board.id.get("network") == "failed":
                reason = board.last("begin", marks[board]).get("text", "see the log file")
                raise BenchError(f"{board.name} could not start the network: {reason}")

    def make_network(self, root, nodes, **settings):
        """Makes one board the root. Boards that are not used are turned off."""
        plan = {}
        for board in self.boards:
            role = "root" if board is root else "node" if board in nodes else "off"
            plan[board] = {"role": role, "hear": "", "poor": "", "trick": "", **settings}
        self.set_up(plan)

    def make_chain(self, boards, **settings):
        """Lets each board hear only its neighbors. The first one is the root."""
        plan = {board: {"role": "off", "hear": ""} for board in self.boards}
        for i, board in enumerate(boards):
            neighbors = boards[max(i - 1, 0):i] + boards[i + 1:i + 2]
            plan[board] = {"role": "node" if i else "root",
                           "hear": ",".join(other.mac for other in neighbors), **settings}
        self.set_up(plan)

    # -- Steps --

    def wait_good(self, boards, seconds):
        """Waits until all boards are connected. Returns the seconds, or None."""
        marks = {board: len(board.lines) for board in boards}
        return self.wait(lambda: all(b.last("state", marks[b]).get("good") == "1" for b in boards),
                         seconds, lambda: self.ask_reports(boards))

    def check_connected(self, boards, seconds=90):
        """Checks that all boards connect."""
        took = self.wait_good(boards, seconds)
        if took is None:
            missing = [b.name for b in boards if b.last("state").get("good") != "1"]
            return self.check(False, f"not connected after {seconds} s: {', '.join(missing)}")
        return self.check(True, f"all boards are connected, after {took:.0f} s")

    def check_statuses(self, root, nodes, seconds=90):
        """Checks that the root gets a status from each node in each round."""
        mark = len(root.lines)
        self.pump(seconds)
        expected = seconds // ROUND_S
        for node in nodes:
            got = sum(v.get("from") == node.mac for _, v in root.since(mark, "status"))
            self.check(got >= 0.9 * expected,
                       f"statuses from {node.name}: {got} of about {expected}")

    def check_commands(self, root, nodes, seconds=30, per_second=2):
        """Checks that commands arrive, are confirmed, and are not done two times."""
        self.wait_reports([root, *nodes])
        before = {b: dict(b.last("commands")) for b in [root, *nodes]}
        root.send(f"load {per_second}")
        self.pump(seconds)
        root.send("load 0")
        self.pump(10)  # The last commands may need all their tries.
        self.wait_reports([root, *nodes])

        def grown(board, name):
            return number(board.last("commands"), name) - number(before[board], name)

        sent, confirmed = grown(root, "sent"), grown(root, "confirmed")
        self.check(sent > 0 and confirmed >= 0.98 * sent, f"commands: {confirmed} of {sent} confirmed")
        repeated = sum(grown(node, "repeated") for node in nodes)
        self.check(repeated == 0, f"commands that a node got two times: {repeated}")

    def wait_reports(self, boards):
        """Gets a new report from each board."""
        marks = {board: len(board.lines) for board in boards}
        self.ask_reports(boards)
        done = self.wait(lambda: all(any(v.get("command") == "report" for _, v in
                                         b.since(marks[b], "done")) for b in boards), 10)
        if done is None:
            raise BenchError("A board does not answer. Check the USB cables and try again.")


# ---- Tests ----


def test_pair(bench, _options):
    """Each kind of board is the root once, and all others are nodes."""
    need(bench, 2)
    kinds = {}
    for board in bench.boards:
        kinds.setdefault((board.id.get("chip"), board.id.get("arduino", "").split(".")[0]), board)
    for (chip, core), root in kinds.items():
        nodes = [board for board in bench.boards if board is not root]
        bench.say(f"Root: {root.name}, Arduino core {core}. Nodes: "
                  f"{', '.join(n.name for n in nodes)}")
        bench.make_network(root, nodes, mhz="160")
        if bench.check_connected([root, *nodes]):
            bench.check_statuses(root, nodes)
            bench.check_commands(root, nodes)


def test_chain(bench, options):
    """Boards in a row. Each one hears only its neighbors."""
    need(bench, 3)
    boards = bench.boards[:options.length]
    root, nodes = boards[0], boards[1:]
    bench.say("Chain: " + " - ".join(board.name for board in boards))
    bench.make_chain(boards, mhz="160")
    if not bench.check_connected(boards, 120):
        return
    for i, node in enumerate(nodes, 1):
        state = node.last("state")
        good = state.get("parent") == boards[i - 1].mac and number(state, "distance") == i
        bench.check(good, f"{node.name}: {state.get('distance')} hops, parent "
                          f"{state.get('parent', '?')[-5:]}")
    bench.check_statuses(root, nodes)
    bench.check_commands(root, nodes)

    middle, behind = boards[1], boards[2:]
    bench.say(f"Now {middle.name} stops, so the boards behind it lose the root.")
    bench.set_up({middle: {"role": "off"}})
    marks = {b: len(b.lines) for b in behind}
    lost = bench.wait(lambda: all(b.last("state", marks[b]).get("good") == "0" for b in behind), 90,
                      lambda: bench.ask_reports(behind))
    bench.check(lost is not None, "the boards behind it notice"
                                  + (f", after {lost:.0f} s" if lost is not None else ""))
    bench.set_up({middle: {"role": "node"}})
    bench.say("It runs again.")
    bench.check_connected(boards, 120)


def test_restart(bench, _options):
    """The root disappears and comes back."""
    need(bench, 2)
    root, nodes = bench.boards[0], bench.boards[1:]
    bench.make_network(root, nodes, mhz="160")
    if not bench.check_connected([root, *nodes]):
        return
    bench.say(f"The root {root.name} stops.")
    bench.set_up({root: {"role": "off"}})
    marks = {b: len(b.lines) for b in nodes}

    def one_leader():
        states = [b.last("state", marks[b]) for b in nodes]
        if any(s.get("good") != "0" for s in states):
            return False
        return sum(number(s, "distance") == 0 for s in states) == 1

    took = bench.wait(one_leader, 120, lambda: bench.ask_reports(nodes))
    bench.check(took is not None, "the nodes notice, and one of them leads"
                                  + (f", after {took:.0f} s" if took is not None else ""))
    bench.set_up({root: {"role": "root"}})
    bench.say("The root runs again.")
    bench.check_connected([root, *nodes], 60)
    bench.check_statuses(root, nodes, 60)


def test_router(bench, _options):
    """The user changes the channel of the router."""
    need(bench, 2)
    root, nodes = bench.boards[0], bench.boards[1:]
    if root.id.get("router") != "1":
        raise BenchError("The boards do not know your router yet. Run: bench wifi")
    bench.make_network(root, nodes, mhz="160")
    if not bench.check_connected([root, *nodes], 120):
        return
    old = root.last("state").get("channel")
    bench.say(f"The network is on channel {old}.\n"
              "Now change the 2.4 GHz channel in the settings of your router, for example to "
              f"{'1' if old != '1' else '6'}.\nUse 1 to 11, and not automatic. "
              "This test waits for up to 15 minutes.")
    mark = len(root.lines)

    def moved():
        return [v for _, v in root.since(mark, "event")
                if number(v, "type") == CHANNEL_CHANGED and v.get("old") == "0"]

    if bench.wait(moved, 15 * 60) is None:
        bench.check(False, "the root did not move to another channel in 15 minutes")
        return
    event = moved()[-1]
    bench.say(f"The root moved from channel {event.get('from')} to {event.get('to')}.")
    bench.check(number(event, "reason") == ROUTER_MOVED, f"reason: {event.get('text')}")
    bench.check_connected([root, *nodes], 90)
    channels = {b.last("state").get("channel") for b in [root, *nodes]}
    bench.check(channels == {event.get("to")}, f"channel of all boards: {', '.join(channels)}")
    bench.check_statuses(root, nodes, 60)


def test_channels(bench, options):
    """One board is a router, and changes its channel again and again."""
    need(bench, 2)
    root, *nodes, router = bench.boards
    if root.id.get("router") == "1" or router.id.get("router") == "1":
        raise BenchError("This test needs its own router name on the boards. "
                         "First delete yours: bench wifi --clear")
    plan = {node: {"role": "node", "hear": "", "mhz": "160"} for node in nodes}
    plan[router] = {"role": "router", "wifi": TEST_ROUTER}
    plan[root] = {"role": "root", "hear": "", "mhz": "160", "wifi": TEST_ROUTER}
    bench.say(f"Root: {root.name}. Router: {router.name}")
    try:
        bench.set_up(plan)
        change_channels(bench, root, nodes, router, options.times)
    finally:
        bench.set_up({board: {"role": "node", "wifi": ""} for board in (root, router)})


def change_channels(bench, root, nodes, router, times):
    """The steps of test_channels(), after all boards have their settings."""

    def is_on(channel):
        state = root.last("state")
        return state.get("good") == "1" and state.get("channel") == str(channel)

    if bench.wait(lambda: is_on(1), 120, lambda: bench.ask_reports([root])) is None:
        bench.check(False, "the root did not come to channel 1 of the router")
        return
    if nodes and not bench.check_connected(nodes, 90):
        return
    bench.pump(6 * ROUND_S)  # Nodes in other rooms may come later.
    known = sorted({v.get("from") for _, v in root.since(0, "status")})
    bench.say(f"Nodes: {len(known)}")
    bench.wait_reports([root])
    before = dict(root.last("commands"))
    root.send("load 1")
    for i in range(times):
        channel = (6, 11, 1)[i % 3]
        # Some routers tell their devices about the new channel. Others are gone for some time.
        pause = (0, 5, 20)[i // 3 % 3]
        change_channel(bench, root, router, known, channel, pause)
    root.send("load 0")
    bench.pump(10)  # The last commands may need all their tries.
    bench.wait_reports([root])
    sent, confirmed, failed = (number(root.last("commands"), name) - number(before, name)
                               for name in ("sent", "confirmed", "failed"))
    bench.check(sent > 0 and sent == confirmed + failed,
                f"commands: {confirmed} of {sent} confirmed, and the program heard that "
                f"{failed} failed")


def change_channel(bench, root, router, known, channel, pause):
    """Changes the channel one time, and measures how long each node is away."""
    how = f"after {pause} s without a signal" if pause else "without a break"
    bench.say(f"The router goes to channel {channel}, {how}:")
    start = len(root.lines)
    before = {v.get("from"): when for when, v in root.since(0, "status")}
    mark = len(router.lines)
    router.send(f"channel {channel} {pause}")
    if bench.wait(lambda: router.last("router", mark), pause + 10) is None:
        raise BenchError("The router did not answer.")
    if not bench.check(router.last("router", mark).get("ok") == "1", "the router is there"):
        return
    back = bench.clock.now()

    def moves():
        return [(when, v) for when, v in root.since(start, "event")
                if number(v, "type") == CHANNEL_CHANGED and v.get("old") == "0"
                and v.get("to") == str(channel)]

    if bench.wait(moves, CHANNEL_LIMIT_S) is None:
        bench.check(False, f"the root did not follow in {CHANNEL_LIMIT_S} s")
        return
    moved = moves()[0][0]
    bench.check(True, f"the root followed {moved - back:.0f} s after the router came back")

    def arrived(mac):
        return [when for when, v in root.since(start, "status")
                if v.get("from") == mac and when > moved]

    bench.wait(lambda: all(arrived(mac) for mac in known), CHANNEL_LIMIT_S)
    bench.pump(4 * ROUND_S)
    for mac in known:
        times = arrived(mac)
        if not times:
            bench.check(False, f"{mac}: no status in {CHANNEL_LIMIT_S} s")
            continue
        points = [before[mac]] + [when for when, v in root.since(start, "status")
                                  if v.get("from") == mac]
        gaps = [b - a for a, b in zip(points, points[1:])]
        gap = max(gaps)
        # The numbers in the statuses do not help. A node can send one number two times and
        # skip the next one, because its program and the library count the 5 seconds apart.
        missing = sum(max(round(g / ROUND_S) - 1, 0) for g in gaps)
        bench.check(times[0] - back <= CHANNEL_LIMIT_S,
                    f"{mac}: first status {times[0] - moved:.0f} s after the root moved, "
                    f"longest gap {gap:.0f} s, {missing} rounds without a status")


def test_poor(bench, options):
    """The way from one node to the root is poor. The node must use the other node."""
    need(bench, 3)
    root, middle, node = bench.boards[:3]
    bench.make_network(root, [middle, node], mhz="160")
    bench.set_up({node: {"role": "node", "poor": root.mac}})
    try:
        bench.say(f"Every third message from {node.name} to the root fails. "
                  f"The test takes {options.minutes} minutes.")
        if not bench.check_connected([root, middle, node], 120):
            return
        mark, before = len(node.lines), len(root.lines)
        bench.pump(options.minutes * 60)
        parents = [v.get("parent") for _, v in node.since(mark, "state")]
        changes = sum(a != b for a, b in zip(parents, parents[1:]))
        direct = parents.count(root.mac)
        bench.check(changes <= 2 + options.minutes // 10, f"{changes} changes of the parent")
        # It has to learn first. With few messages, that takes some minutes.
        bench.check(direct <= 0.5 * len(parents),
                    f"the root was the parent for {100 * direct / max(len(parents), 1):.0f}% "
                    "of the time")
        times = [when for when, v in root.since(before, "status") if v.get("from") == node.mac]
        gap = max((b - a for a, b in zip(times, times[1:])), default=options.minutes * 60)
        bench.check(gap <= FRESH_S, f"longest gap between two statuses {gap:.0f} s")
    finally:
        bench.set_up({node: {"role": "node", "poor": ""}})


def test_storm(bench, options):
    """Boards restart at random times, also the root, while commands go around."""
    need(bench, 2)
    root, *nodes = bench.boards
    bench.make_network(root, nodes, mhz="160")
    if not bench.check_connected(bench.boards, 120):
        return
    marks = {board: len(board.lines) for board in bench.boards}
    # The same numbers each time, so that a problem can be repeated.
    choice = random.Random(options.seed)
    root.send("load 5")
    end = bench.clock.now() + options.minutes * 60
    slowest = 0
    rounds = 0
    while bench.clock.now() < end:
        falling = choice.sample(bench.boards, choice.choice((1, 1, 2)))
        for board in falling:
            board.send("restart")
            bench.pump(choice.choice((0, 0.5, 3)))
        # The boards need this long to print their first line.
        bench.pump(4)
        took = bench.wait_good(bench.boards, 90)
        rounds += 1
        if took is None:
            names = ", ".join(board.name for board in falling)
            missing = ", ".join(b.name for b in bench.boards if b.last("state").get("good") != "1")
            bench.check(False, f"restart {rounds} of {names}: not connected after 90 s: {missing}")
            return
        slowest = max(slowest, took + 4)
        root.send("load 5")  # The root forgets it after a restart.
        bench.pump(choice.choice((0, 5, 15, 30)))
    bench.check(True, f"{rounds} times, one or two boards restarted. "
                      f"All were connected again after at most {slowest:.0f} s")
    root.send("load 0")
    for board in bench.boards:
        resets = [number(v, "reset") for _, v in board.since(marks[board], "boot")]
        bad = [RESET_REASONS.get(r, str(r)) for r in resets if r in BAD_RESETS]
        bench.check(not bad, f"{board.name}: {len(resets)} restarts, bad ones: {len(bad)} "
                             f"{', '.join(bad)}")
    bench.pump(10)
    bench.wait_reports(nodes)
    repeated = sum(number(node.last("commands"), "repeated") for node in nodes)
    bench.check(repeated == 0, f"commands that a node got two times: {repeated}")
    bench.check_statuses(root, nodes, 60)
    bench.check_commands(root, nodes)


def test_replay(bench, options):
    """The root sends old messages again. No node may use them."""
    need(bench, 2)
    root, *nodes = bench.boards
    bench.make_network(root, nodes, mhz="160")
    bench.set_up({root: {"role": "root", "trick": "replay"}})
    try:
        if not bench.check_connected(bench.boards, 120):
            return
        before = {node: number(node.last("frames"), "rejected") for node in nodes}
        bench.check_commands(root, nodes, options.minutes * 60, 5)
        count = number(root.last("replay"), "count")
        bench.check(count > 0, f"old messages that the root sent again: {count}")
        for node in nodes:
            rejected = number(node.last("frames"), "rejected") - before[node]
            bench.check(rejected > 0, f"{node.name} rejected {rejected} messages")
        bench.check_statuses(root, nodes, 60)
    finally:
        bench.set_up({root: {"role": "node", "trick": ""}})


def test_password(bench, _options):
    """One node has a wrong password. It must stay outside and disturb nobody."""
    need(bench, 3)
    root, *nodes, stranger = bench.boards
    bench.make_network(root, [*nodes, stranger], mhz="160")
    bench.set_up({stranger: {"role": "node", "trick": "password"}})
    try:
        if not bench.check_connected([root, *nodes], 120):
            return
        mark, own = len(root.lines), len(stranger.lines)
        bench.check_statuses(root, nodes, 120)
        bench.check_commands(root, nodes)
        got = sum(v.get("from") == stranger.mac for _, v in root.since(mark, "status"))
        bench.check(got == 0, f"statuses from {stranger.name} with the wrong password: {got}")
        inside = sum(v.get("good") == "1" for _, v in stranger.since(own, "state"))
        bench.check(inside == 0, f"{stranger.name} was connected in {inside} reports")
    finally:
        bench.set_up({stranger: {"role": "node", "trick": ""}})


def test_cpu(bench, options):
    """Measures how much processor time the library uses."""
    need(bench, 2)
    boards = [b for b in bench.boards if not b.id.get("arduino", "").startswith("2.")][:3]
    if len(boards) < 2:
        raise BenchError("Arduino core 2 cannot measure this. Run: bench flash")
    names = ["root", "end node"] if len(boards) == 2 else ["root", "middle node", "end node"]
    if len(boards) == 2:
        bench.say("With only 2 boards there is no middle node. Use 3 boards to measure it too.")
    for mhz in (80, 160):
        bench.make_chain(boards, mhz=str(mhz))
        if not bench.check_connected(boards, 120):
            return
        for load in (0, options.load):
            boards[0].send(f"load {load}")
            # Each report covers the time since the one before it.
            bench.wait_reports(boards)
            marks = {b: len(b.lines) for b in boards}
            bench.pump(options.seconds)
            bench.wait_reports(boards)
            bench.say(f"{mhz} MHz, {load} commands per second:")
            for name, board in zip(names, boards):
                show_cpu(bench, name, board, marks[board], mhz, load)
        boards[0].send("load 0")


def show_cpu(bench, name, board, mark, mhz, load):
    """Prints the processor time of one board."""
    lines = [values for _, values in board.since(mark, "cpu")]
    total = {key: sum(number(v, key) for v in lines)
             for key in ("period", "frames", "network", "user", "wifi")}
    if total["period"] == 0:
        bench.check(False, f"{name}: no measurement")
        return
    percent = {key: 100 * total[key] / total["period"] for key in ("network", "user", "wifi")}
    library = percent["network"] + percent["user"]
    text = (f"{name:11} library {library:.2f}%, Wi-Fi of the system {percent['wifi']:.2f}%, "
            f"{total['frames'] * 1e6 / total['period']:.1f} messages/s, "
            f"{(total['network'] + total['user']) / max(total['frames'], 1):.0f} us per message")
    stack = board.last("stack", mark)
    text += f", unused stack {stack.get('network')} bytes"
    if mhz == 80 and load > 0:
        bench.check(library < 2, text + ". The goal is below 2%")
    else:
        bench.say(f"        {text}")


def test_memory(bench, _options):
    """Measures the memory of the library, on one board of each kind."""
    kinds = {}
    for board in bench.boards:
        kinds.setdefault((board.id.get("chip"), board.id.get("arduino")), board)
    bench.set_up({board: {"role": "off"} for board in bench.boards})
    for (chip, core), board in kinds.items():
        mark = len(board.lines)
        board.send("memory")
        done = bench.wait(lambda: any(v.get("command") == "memory" for _, v in
                                      board.since(mark, "done")), 90)
        bench.say(f"{chip}, Arduino core {core}:")
        if done is None:
            bench.check(False, "the board did not finish")
            continue
        for _, v in board.since(mark, "memory"):
            what = {"wifi": "Wi-Fi alone", "node": "node, with Wi-Fi"}.get(
                v.get("what"), f"root for {v.get('nodes')} nodes, with Wi-Fi")
            bench.check(v.get("ok") == "1" and number(v, "after") < 512,
                        f"{what:32} {number(v, 'used'):7} bytes, {number(v, 'left')} left")


def test_run(bench, options):
    """Lets the network run for a long time, and makes a report."""
    need(bench, 1)
    root = bench.boards[0]
    if options.root:
        found = [b for b in bench.boards if b.port.name.lower() == options.root.lower()]
        if not found:
            raise BenchError(f"No board on {options.root}. Run: bench list")
        root = found[0]
    nodes = [board for board in bench.boards if board is not root]
    bench.make_network(root, nodes, mhz=str(options.mhz))
    if not bench.check_connected([root, *nodes], 120):
        return
    bench.pump(2 * ROUND_S)
    # What came before is not part of the test, so the log starts here.
    for board in bench.boards:
        board.log.close()
    bench.start_logs("run")
    hours = f"{options.hours:g} hours"
    if options.load:
        root.send(f"load {options.load}")
    bench.say(f"The network runs. The test takes {hours}. Press Ctrl+C to end it earlier.\n"
              f"Log files: {bench.folder}")
    end = bench.clock.now() + options.hours * 3600
    last_count = None
    next_line = 0
    try:
        with stay_awake():
            while bench.clock.now() < end:
                marks = {b: len(b.lines) for b in bench.boards}
                bench.pump(min(60, max(end - bench.clock.now(), 0)))
                macs = {v.get("from") for _, v in root.since(marks[root], "status")}
                now = bench.clock.now()
                # One line for each change, and one in each half hour.
                if len(macs) != last_count or now >= next_line:
                    last_count = len(macs)
                    next_line = now + 1800
                    bench.say(f"{datetime.datetime.fromtimestamp(now):%H:%M}  nodes that reported: "
                              f"{len(macs)}, {max(end - now, 0) / 3600:.1f} hours left")
                for board in bench.boards:
                    # The files have everything. Do not fill the memory of the computer.
                    del board.lines[:-200]
    except KeyboardInterrupt:
        bench.say("Stopped.")
    root.send("load 0")
    bench.problems += show_report(bench.folder, bench.say)


class stay_awake:  # pylint: disable=invalid-name
    """Stops Windows from going to sleep during a long test."""

    CONTINUOUS = 0x80000000
    SYSTEM_REQUIRED = 0x00000001

    def __enter__(self):
        self.set(self.CONTINUOUS | self.SYSTEM_REQUIRED)

    def __exit__(self, *_):
        self.set(self.CONTINUOUS)

    @staticmethod
    def set(state):
        """Tells Windows. Other systems have no such call."""
        if os.name == "nt":
            import ctypes
            ctypes.windll.kernel32.SetThreadExecutionState(ctypes.c_uint(state))


def need(bench, count):
    """Stops if there are not enough boards."""
    if len(bench.boards) < count:
        raise BenchError(f"This test needs {count} boards on USB, and {len(bench.boards)} "
                         "answered. Run: bench list")


# ---- Report of a long test ----


def read_log(path):
    """Returns (time in seconds, word, values) of each line in a log file."""
    result = []
    with open(path, encoding="utf-8") as file:
        for line in file:
            when, _, text = line.rstrip("\n").partition(" ")
            try:
                seconds = datetime.datetime.fromisoformat(when).timestamp()
            except ValueError:
                continue
            if text.startswith("# "):
                result.append((seconds, "#", {"text": text[2:]}))
                continue
            parsed = parse_line(text)
            if parsed:
                result.append((seconds, *parsed))
    return result


def count_restarts(times):
    """Counts how often the time since the start went back. times: [(time, uptime)]."""
    restarts = []
    # The clock of the computer can change a little, so allow some seconds.
    for (_, before), (when, after) in zip(times, times[1:]):
        if after + 5 < before:
            restarts.append(when)
    return restarts


def freshness(arrivals, start, end):
    """Returns the share of time with a fresh status, and the longest gap in seconds."""
    points = [start, *arrivals, end]
    gaps = [b - a for a, b in zip(points, points[1:])]
    total = max(end - start, 1e-9)
    return sum(min(gap, FRESH_S) for gap in gaps) / total, max(gaps)


def add_links(logs):
    """Adds up the link lines. Returns {(board, other board): totals}."""
    links = {}
    for mac, lines in logs.items():
        for _, word, v in lines:
            if word != "link":
                continue
            link = links.setdefault((mac, v.get("other")), {
                "heard": 0, "rssi": 0, "weakest": 0, "sent": 0, "failed": 0, "time": 0, "one": 0})
            heard = number(v, "heard")
            link["heard"] += heard
            link["rssi"] += heard * number(v, "rssi")
            if heard:
                link["weakest"] = min(link["weakest"], number(v, "weakest"))
            for name in ("sent", "failed", "time", "one"):
                link[name] += number(v, name)
    return links


def show_links(logs, root, tell):
    """Prints the parents of each node, and how good the way to each parent is."""
    links = add_links(logs)
    routes = {}
    for _, word, v in logs[root]:
        if word == "route" and v.get("online") == "1":
            routes.setdefault(v.get("node"), []).append((v.get("parent"), number(v, "distance")))
    for mac in sorted(routes):
        path = routes[mac]
        changes = sum(a[0] != b[0] for a, b in zip(path, path[1:]))
        tell(f"  {mac}: {changes} changes of the parent")
        for parent, hops in sorted(set(path), key=path.count, reverse=True)[:4]:
            tell(f"    {100 * path.count((parent, hops)) / len(path):.0f}% of the time: "
                 f"parent {parent}, {hops} hops{describe_link(links.get((parent, mac)))}")
    if not routes:
        tell("  the root printed no routes. Update its program: bench flash")


def describe_link(link):
    """Describes one link in words. link comes from add_links(), or is None."""
    if link is None:
        return ". The parent has no USB cable, so the link is not measured"
    text = ""
    if link["heard"]:
        text += f", signal {link['rssi'] / link['heard']:.0f} dBm, weakest {link['weakest']} dBm"
    if link["sent"]:
        failed = link["failed"] / link["sent"]
        times = link["time"] / max(link["one"], 1)
        text += (f", {link['failed']} of {link['sent']} sends to the node failed, "
                 f"a send takes {times:.1f} times as long as one try")
        if link["sent"] >= 20 and (failed >= POOR_FAILED or times >= POOR_TIMES):
            text += ". POOR LINK"
    return text


def show_report(folder, say=print):
    """Prints the result of a long test. Returns the list of problems."""
    output = []
    problems = []

    def tell(text):
        output.append(text)
        say(text)

    def check(good, text):
        tell(f"  {'ok  ' if good else 'FAIL'}  {text}")
        if not good:
            problems.append(text)

    logs = {}
    for path in sorted(Path(folder).glob("*.log")):
        lines = read_log(path)
        if lines:
            logs[":".join(re.findall("..", path.stem))] = lines
    roots = [mac for mac, lines in logs.items()
             if any(word == "state" and v.get("role") == "root" for _, word, v in lines)]
    if not roots:
        raise BenchError(f"There is no log of a root in {folder}")
    start = min(lines[0][0] for lines in logs.values())
    end = max(lines[-1][0] for lines in logs.values())
    tell(f"Report of {Path(folder).name}: {(end - start) / 3600:.2f} hours")

    tell("Statuses at the root:")
    arrivals = {}
    uptimes = {}
    lowest = {}
    free = {}
    for when, word, values in logs[roots[0]]:
        if word == "status":
            mac = values.get("from")
            arrivals.setdefault(mac, []).append(when)
            uptimes.setdefault(mac, []).append((when, number(values, "uptime")))
            free.setdefault(mac, []).append((when, number(values, "free")))
            lowest[mac] = min(lowest.get(mac, 1 << 30), number(values, "lowest"))
    known = set(arrivals) | (set(logs) - set(roots))
    for mac in sorted(known):
        times = arrivals.get(mac, [])
        fresh, gap = freshness(times, start, end)
        expected = max((end - start) / ROUND_S, 1)
        check(fresh >= 0.99, f"{mac}: fresh for {100 * fresh:.2f}% of the time, "
                             f"{100 * min(len(times) / expected, 1):.1f}% arrived, "
                             f"longest gap {gap:.0f} s")
    if not known:
        check(False, "no node sent a status")

    tell("Parents and links:")
    show_links(logs, roots[0], tell)

    tell("Boards:")
    for mac in sorted(set(logs) | known):
        show_board(mac, logs.get(mac), uptimes.get(mac, []), free.get(mac, []),
                   lowest.get(mac, 0), check)

    commands = [v for _, word, v in logs[roots[0]] if word == "commands"]
    if commands and number(commands[-1], "sent") > number(commands[0], "sent"):
        sent, confirmed, failed = (number(commands[-1], name) - number(commands[0], name)
                                   for name in ("sent", "confirmed", "failed"))
        tell(f"Commands: {sent} sent, {confirmed} confirmed, {failed} failed")

    tell("Channel and router:")
    changes = []
    for mac, lines in logs.items():
        for when, word, values in lines:
            if (word == "event" and values.get("old") == "0"
                    and number(values, "type") in (CHANNEL_CHANGED, ROUTER_LOST, ROUTER_FOUND)):
                move = ""
                if number(values, "type") == CHANNEL_CHANGED:
                    move = f" ({values.get('from')} to {values.get('to')})"
                changes.append((when, f"{mac}  {values.get('text')}{move}"))
    for when, text in sorted(changes)[:60]:
        tell(f"  {datetime.datetime.fromtimestamp(when):%d %b %H:%M:%S}  {text}")
    if len(changes) > 60:
        tell(f"  and {len(changes) - 60} more in the log files")
    if not changes:
        tell("  no changes")
    Path(folder, "report.txt").write_text("\n".join(output) + "\n", encoding="utf-8")
    return problems


def check_leak(mac, free, lowest, check):
    """Compares the free memory in the first and in the last quarter. free: list of bytes."""
    if len(free) >= 8:
        quarter = len(free) // 4
        loss = sum(free[:quarter]) / quarter - sum(free[-quarter:]) / quarter
        check(loss < 1024, f"{mac}: lowest free memory {lowest} bytes, "
                           f"{'lost' if loss > 0 else 'gained'} {abs(loss):.0f} bytes over time")


def show_board(mac, lines, uptimes, free, lowest, check):
    """Checks restarts and memory of one board. Without a USB cable there are no lines."""
    if lines is None:
        restarts = count_restarts(uptimes)
        check(True, f"{mac}: no USB cable, {len(restarts)} restarts")
        after = restarts[-1] if restarts else 0
        check_leak(mac, [amount for when, amount in free if when >= after], lowest, check)
        return
    own = [(when, number(v, "uptime")) for when, word, v in lines if word in ("id", "state")]
    restarts = count_restarts(own)
    reasons = []
    for restart in restarts:
        # The first id line after the restart tells why.
        reason = next((number(v, "reset") for when, word, v in lines
                       if word == "id" and when >= restart - 5), 0)
        reasons.append(reason)
    names = ", ".join(RESET_REASONS.get(r, "unknown reason") for r in reasons)
    check(not any(r in BAD_RESETS for r in reasons),
          f"{mac}: {len(restarts)} restarts" + (f" ({names})" if names else ""))
    # Memory after the last restart only, because a restart frees it.
    after = restarts[-1] if restarts else 0
    free = [number(v, "free") for when, word, v in lines if word == "state" and when >= after]
    low = [number(v, "lowest") for _, word, v in lines if word == "state"]
    check_leak(mac, free, min(low, default=0), check)


# ---- Putting the program on the boards ----


def find_ports(names):
    """Returns the USB ports with boards. names: only these, or empty for all."""
    from serial.tools import list_ports
    ports = sorted(list_ports.comports(), key=lambda info: (len(info.device), info.device))
    if names:
        wanted = {name.lower() for name in names}
        ports = [info for info in ports if info.device.lower() in wanted]
        if len(ports) < len(wanted):
            raise BenchError("Not all of these ports exist. Run: bench list")
        return ports
    return [info for info in ports if info.vid in USB_VENDORS]


def platformio():
    """Returns the command that starts PlatformIO."""
    if importlib.util.find_spec("platformio"):
        return [sys.executable, "-m", "platformio"]
    found = shutil.which("pio") or shutil.which("platformio")
    if not found:
        raise BenchError("PlatformIO was not found. Install it, or open its terminal.")
    return [found]


def upload(info, core, run=subprocess.run):
    """Builds the program and puts it on one board."""
    environment = dict(os.environ)
    if core == 2:
        # Both cores use different versions of the same tools. They cannot share a folder.
        environment["PLATFORMIO_CORE_DIR"] = str(Path.home() / ".platformio-core2")
        environment["PLATFORMIO_BUILD_DIR"] = str(PROJECT / ".pio" / "build-core2")
    # Only the board itself knows its chip. A wrong guess fails before anything is written.
    # Only the C3 and the S3 have a USB port of their own.
    chips = ["esp32c3", "esp32s3"] if info.vid == ESPRESSIF else ["esp32", "esp32s3", "esp32c3"]
    for chip in chips:
        print(f"{info.device}: building for {chip} and writing. The first time takes minutes.")
        result = run([*platformio(), "run", "-e", f"bench-{chip}-core{core}", "-t", "upload",
                      "--upload-port", info.device], cwd=PROJECT, env=environment,
                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                     encoding="utf-8", errors="replace", check=False)
        if result.returncode == 0:
            print(f"{info.device}: done, {chip}")
            return True
        if not re.search(r"This chip is ", result.stdout):
            break
    print("\n".join(result.stdout.splitlines()[-25:]))
    print(f"{info.device}: FAILED. Hold the BOOT button, press RESET, let both go, "
          "and run the same command again.")
    return False


def flash(options):
    """Puts the program on all boards."""
    ports = find_ports(options.ports)
    if not ports:
        raise BenchError("No board was found. Use a USB cable that also carries data.")
    results = [upload(info, options.core) for info in ports]
    print(f"{'PASS' if all(results) else 'FAIL'}: {sum(results)} of {len(results)} boards")
    return all(results)


# ---- Start ----


def connect(options):
    """Opens all boards and asks who they are."""
    clock = Clock()
    ports = find_ports(options.ports)
    bench = Bench([Board(SerialPort(info), clock) for info in ports], clock)
    bench.wait(lambda: all(board.mac for board in bench.boards), 10,
               lambda: [board.send("id") for board in bench.boards if not board.mac])
    for board in [board for board in bench.boards if not board.mac]:
        print(f"{board.port.name}: no answer. Another program may use the port, or the board "
              "needs: bench flash")
        board.port.close()
        bench.boards.remove(board)
    if not bench.boards:
        raise BenchError("No board answered.")
    if options.ports:
        # The order of the user decides who is the root.
        order = [name.lower() for name in options.ports]
        bench.boards.sort(key=lambda board: order.index(board.port.name.lower()))
    return bench


def show_list(bench, _options):
    """Prints the boards."""
    for board in bench.boards:
        print(f"  {board.port.name:8} {board.mac}  {board.id.get('chip')}, Arduino core "
              f"{board.id.get('arduino')}, role {board.id.get('role')}, "
              f"{board.id.get('mhz')} MHz, router {'set' if board.id.get('router') == '1' else 'not set'}")


def save_wifi(bench, options):
    """Saves the router on the boards. Nothing is saved on the computer."""
    value = ""
    if not options.clear:
        name = input("Name of your 2.4 GHz Wi-Fi: ").strip()
        password = getpass.getpass("Password (you do not see it while you type): ")
        if not 1 <= len(name.encode()) <= 32 or not (not password or 8 <= len(password.encode()) <= 64):
            raise BenchError("The name must have 1 to 32 characters, and the password 8 to 64.")
        value = f"{name.encode().hex()}:{password.encode().hex()}"
    bench.set_up({board: {"role": "off", "wifi": value} for board in bench.boards})
    bench.check(True, "deleted from all boards" if options.clear else "saved on all boards")


def set_speed(bench, options):
    """Changes the processor speed of all boards, to measure the current."""
    bench.set_up({board: {"mhz": str(options.mhz)} for board in bench.boards})
    for board in bench.boards:
        bench.check(board.id.get("mhz") == str(options.mhz),
                    f"{board.name}: {board.id.get('mhz')} MHz, role {board.id.get('role')}")


def make_nodes(bench, _options):
    """Makes boards into nodes that work without a computer."""
    bench.set_up({board: {"role": "node", "hear": "", "mhz": "160"} for board in bench.boards})
    for board in bench.boards:
        bench.check(True, f"{board.name} is a node now. You can move it to another power supply")


def make_parser():
    """Describes the command line."""
    parser = argparse.ArgumentParser(prog="bench", description="Tests a network of real boards.")
    commands = parser.add_subparsers(dest="command", required=True)

    def add(name, run, text):
        command = commands.add_parser(name, help=text, description=text)
        command.set_defaults(run=run)
        command.add_argument("ports", nargs="*",
                             help="use only these ports, for example COM5. The first is the root")
        return command

    add("flash", None, "put the test program on all boards").add_argument(
        "--core", type=int, choices=(2, 3), default=3, help="version of the Arduino core")
    add("list", show_list, "show the boards")
    add("pair", test_pair, "root and nodes, with each kind of board as the root")
    add("chain", test_chain, "boards in a row, with forced parents").add_argument(
        "--length", type=int, default=3, help="number of boards in the row")
    add("restart", test_restart, "the root stops and comes back")
    add("wifi", save_wifi, "save the name and password of your router on the boards").add_argument(
        "--clear", action="store_true", help="delete them from the boards")
    add("router", test_router, "you change the channel of the router")
    add("channels", test_channels, "one board is a router and changes its channel").add_argument(
        "--times", type=int, default=9, help="number of changes")
    add("poor", test_poor, "messages from one node to the root fail, so it needs another way"
        ).add_argument("--minutes", type=int, default=10, help="length of the test")
    storm = add("storm", test_storm, "boards restart at random times, also the root")
    storm.add_argument("--minutes", type=int, default=15, help="length of the test")
    storm.add_argument("--seed", type=int, default=1, help="another number gives other times")
    add("replay", test_replay, "the root sends old messages again").add_argument(
        "--minutes", type=int, default=3, help="length of the test")
    add("password", test_password, "the last board has a wrong password")
    cpu = add("cpu", test_cpu, "measure the processor time of the library")
    cpu.add_argument("--load", type=int, default=5, help="commands per second")
    cpu.add_argument("--seconds", type=int, default=60, help="length of each measurement")
    add("memory", test_memory, "measure the memory of the library")
    run = add("run", test_run, "let the network run for a long time and write logs")
    run.add_argument("--hours", type=float, default=24, help="length of the test")
    run.add_argument("--root", help="port of the root")
    run.add_argument("--load", type=int, default=0,
                     help="commands per second. A high load shows a memory leak earlier")
    run.add_argument("--mhz", type=int, choices=(80, 160), default=160, help="processor speed")
    add("speed", set_speed, "change the processor speed, to measure the current").add_argument(
        "--mhz", type=int, choices=(80, 160), required=True, help="processor speed")
    add("node", make_nodes, "make boards into nodes that need only power, and no computer")
    report = commands.add_parser("report", help="show the report of a long test again")
    report.add_argument("folder", nargs="?", help="folder in bench-logs. Default: the last run")
    return parser


def run_test(bench, options):
    """Runs one test and prints the result."""
    name = options.command
    if options.run.__name__.startswith("test_"):
        # The long test makes a second folder, after all boards are connected.
        bench.start_logs("run-start" if name == "run" else name)
    options.run(bench, options)
    if bench.folder:
        text = "FAIL\n" + "\n".join(bench.problems) if bench.problems else "PASS"
        Path(bench.folder, "result.txt").write_text(text + "\n", encoding="utf-8")
        bench.say(f"Log files: {bench.folder}")
    if name != "list":
        bench.say("FAIL" if bench.problems else "PASS")
    return not bench.problems


def main():
    """Reads the command line and runs one command."""
    options = make_parser().parse_args()
    bench = None
    try:
        if options.command == "report":
            folders = sorted(LOGS.glob("*-run")) if LOGS.exists() else []
            if not options.folder and not folders:
                raise BenchError("There is no long test yet. Run: bench run")
            problems = show_report(options.folder or folders[-1])
            print("FAIL" if problems else "PASS")
            return 1 if problems else 0
        if options.command == "flash":
            return 0 if flash(options) else 1
        bench = connect(options)
        return 0 if run_test(bench, options) else 1
    except BenchError as error:
        print(f"FAIL: {error}")
        return 1
    except KeyboardInterrupt:
        print("Stopped.")
        return 1
    finally:
        if bench:
            bench.close()


def start():
    """Runs main(). Uses the Python of PlatformIO if this one cannot open USB ports."""
    if importlib.util.find_spec("serial"):
        return main()
    folder = Path.home() / ".platformio" / "penv"
    for python in (folder / "Scripts" / "python.exe", folder / "bin" / "python"):
        if python.exists() and python != Path(sys.executable):
            return subprocess.call([str(python), __file__, *sys.argv[1:]])
    print("FAIL: PlatformIO was not found. Install it first.")
    return 1


if __name__ == "__main__":
    sys.exit(start())
