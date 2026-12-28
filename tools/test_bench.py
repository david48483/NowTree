"""Tests for tools/bench/bench.py, with boards that exist only in this file.

Run: python3 -m unittest discover -s tools -p "test_bench.py"
"""

import re
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).parent / "bench"))

import bench as tool  # noqa: E402  pylint: disable=wrong-import-position

FIRMWARE = Path(__file__).parent / "bench" / "firmware" / "main.cpp"


class FakeClock:
    """A clock that jumps, so that a test of 24 hours takes seconds."""

    def __init__(self):
        self.time = 1_800_000_000.0

    def now(self):
        return self.time

    def sleep(self, seconds):
        self.time += max(seconds, 0.5)


class FakeAir:
    """Knows all fake boards, and which of them are connected to the root."""

    def __init__(self):
        self.boards = []
        self.channel = 6

    def hears(self, a, b):
        """Tells if two boards hear each other."""
        if any(x.settings["trick"] == "password" and x.has_check for x in (a, b)):
            return False
        return all(not x.settings["hear"] or y.mac in x.settings["hear"] for x, y in ((a, b), (b, a)))

    def tree(self):
        """Returns {board: (parent, distance)} of all boards with a path to the root."""
        roots = [b for b in self.boards if b.role == "root"]
        found = {root: (None, 0) for root in roots[:1]}
        level = roots[:1]
        while level:
            following = []
            for parent in level:
                for board in self.boards:
                    if board.role == "node" and board not in found and self.hears(parent, board):
                        found[board] = (parent, found[parent][1] + 1)
                        following.append(board)
            level = following
        return found


class FakePort:
    """A board that speaks like the firmware, behind the same functions as SerialPort."""

    def __init__(self, air, clock, name, mac, chip="ESP32-C3", arduino="3.3.9"):
        self.air, self.clock, self.name, self.mac = air, clock, name, mac
        self.chip, self.arduino = chip, arduino
        self.settings = {"role": "off", "hear": "", "poor": "", "trick": "", "wifi": "", "mhz": "160"}
        self.output = b""
        self.loses_statuses = False
        self.repeats_commands = False
        self.leaks = 0
        self.busy = 1
        self.poor = False
        self.learns = True
        self.has_check = True
        self.crashes = False
        self.sent = self.load = self.got = 0
        self.numbers = {}
        self.follows = True
        self.opens = True
        air.boards.append(self)
        self.boot(1)

    def boot(self, reset):
        self.reset = reset
        self.started = self.reported = self.told = self.clock.now()
        self.role = self.settings["role"]
        self.load = self.sent = self.got = 0
        self.put(f"NT boot reset={reset}")
        self.put_id()

    def put(self, line):
        self.output += line.encode() + b"\r\n"

    def put_id(self):
        s = self.settings
        network = "off" if self.role == "off" else "ok"
        self.put(f"NT id mac={self.mac} chip={self.chip} arduino={self.arduino} role={self.role} "
                 f"network={network} mhz={s['mhz']} hear={s['hear'] or 'all'} "
                 f"router={int(bool(s['wifi']))} reset={self.reset} uptime={self.uptime()}")

    def uptime(self):
        return int(self.clock.now() - self.started)

    def report(self):
        tree = self.air.tree()
        parent, distance = tree.get(self, (None, 0))
        if self.settings["poor"] and self.learns:
            parent, distance = self.air.boards[1], 2
        leaderless = [b for b in self.air.boards if b.role == "node" and b not in tree]
        if self in leaderless and leaderless[0] is not self:
            parent, distance = leaderless[0], 1
        free = 200000 - int(self.leaks * self.uptime())
        self.put(f"NT state role={self.role} uptime={self.uptime()} good={int(self in tree)} "
                 f"parent={parent.mac if parent else '00:00:00:00:00:00'} distance={distance} "
                 f"channel={self.air.channel} free={free} lowest={free - 500} text=A state")
        self.put(f"NT frames sent=1 failed=0 received=1 rejected={self.uptime()} dropped=0")
        if self.settings["trick"] == "replay":
            self.put(f"NT replay count={self.uptime()}")
        if self.role == "root":
            self.put(f"NT commands sent={self.sent} confirmed={self.sent} failed=0 refused=0")
            for board, (above, hops) in tree.items():
                if board is not self:
                    self.put(f"NT route node={board.mac} parent={above.mac} distance={hops} "
                             "online=1 age=0")
        else:
            repeated = self.air.boards[0].sent if self.repeats_commands else 0
            self.put(f"NT commands got={self.got} repeated={repeated}")
        for board in self.air.boards:
            if board is not self:
                self.put(f"NT link other={board.mac} heard=10 rssi=-60 weakest=-70 sent=10 "
                         f"failed=0 time={30000 if board.poor else 11000} one=10000")
        period = int((self.clock.now() - self.reported) * 1e6)
        self.put(f"NT cpu mhz=80 period={period} frames=100 network={period * self.busy // 100} "
                 f"user=0 wifi=5")
        self.put("NT stack network=2000 user=3000")
        self.reported = self.clock.now()

    def tell_statuses(self):
        """The root prints one status of each node in each round."""
        while self.clock.now() - self.told >= tool.ROUND_S:
            self.told += tool.ROUND_S
            self.sent += self.load * tool.ROUND_S
            for board in self.air.tree():
                if board is not self and not board.loses_statuses:
                    self.numbers[board] = self.numbers.get(board, 0) + 1
                    self.put(f"NT status from={board.mac} number={self.numbers[board]} uptime={board.uptime()} "
                             "free=1000 lowest=900")

    # -- The functions of SerialPort --

    def open(self):
        return self.opens

    def close(self):
        pass

    def read(self):
        if not self.opens:
            return None
        if self.role == "root":
            self.tell_statuses()
        if self.role != "off" and self.clock.now() - self.reported >= 10:
            self.report()
        data, self.output = self.output, b""
        return data

    def write(self, data):
        for line in data.decode().split("\n"):
            word, _, rest = line.partition(" ")
            if word == "id":
                self.put_id()
            elif word == "set":
                name, _, value = rest.partition("=")
                self.settings[name] = value
                self.put(f"NT saved name={name} ok=1")
            elif word == "restart":
                self.boot(4 if self.crashes else 3)
            elif word == "load":
                self.load = int(rest)
            elif word == "channel":
                root = next(b for b in self.air.boards if b.role == "root")
                if root.follows:
                    old, self.air.channel = self.air.channel, int(rest.split()[0])
                    root.put(f"NT event old=0 at=1 type=0 reason=1 board=0 from={old} "
                             f"to={self.air.channel} text=Moved")
                self.put(f"NT router ok=1 channel={rest.split()[0]}")
            elif word == "report":
                self.report()
                self.put("NT done command=report")
            elif word == "memory":
                for nodes in (20, 100, 320):
                    self.put(f"NT memory what=root nodes={nodes} ok={int(nodes < 320 or not self.leaks)} "
                             "used=70000 left=100000 largest=90000 after=0")
                self.put("NT done command=memory")


class Tests(unittest.TestCase):
    """Runs each test of the tool with good boards and with bad ones."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        tool.LOGS = Path(folder.name)
        self.clock = FakeClock()
        self.air = FakeAir()
        self.said = []

    def run_tool(self, *arguments, boards=3, change=None, on_say=None):
        """Runs one command. Returns True for PASS."""
        ports = [FakePort(self.air, self.clock, f"COM{i + 3}", f"AA:00:00:00:00:0{i}",
                          "ESP32-S3" if i == 2 else "ESP32-C3") for i in range(boards)]
        if change:
            change(ports)

        def say(text):
            self.said.append(text)
            if on_say:
                on_say(text, ports)

        bench = tool.Bench([tool.Board(port, self.clock) for port in ports], self.clock, say)
        self.addCleanup(bench.close)
        bench.pump(1)
        return tool.run_test(bench, tool.make_parser().parse_args(arguments))

    def text(self):
        return "\n".join(self.said)

    def test_a_line_is_split_into_its_values(self):
        self.assertEqual(("state", {"good": "1", "text": "Two words: a=b"}),
                         tool.parse_line("NT state good=1 text=Two words: a=b"))
        self.assertIsNone(tool.parse_line("Guru Meditation Error"))
        self.assertIsNone(tool.parse_line("NT state go"))

    def test_the_firmware_prints_every_word_that_the_tool_reads(self):
        printed = set(re.findall(r'"NT (\w+)', FIRMWARE.read_text(encoding="utf-8")))
        source = Path(tool.__file__).read_text(encoding="utf-8")
        read = set(re.findall(r'(?:since\([^()]*(?:\[\w+\])?, |last\()"(\w+)"', source))
        self.assertIn("status", read)
        self.assertEqual(set(), read - printed)

    def test_numbers_of_events_match_the_library(self):
        types = (FIRMWARE.parents[3] / "src/nowtree/Types.h").read_text(encoding="utf-8")

        def names(enum):
            body = types.split(f"enum class {enum} : uint8_t {{")[1].split("};")[0]
            return re.findall(r"^  (\w+),", body, re.MULTILINE)

        kinds = names("DiagnosticType")
        self.assertEqual("ChannelChanged", kinds[tool.CHANNEL_CHANGED])
        self.assertEqual("RouterLost", kinds[tool.ROUTER_LOST])
        self.assertEqual("RouterFound", kinds[tool.ROUTER_FOUND])
        self.assertEqual("RouterMoved", names("DiagnosticReason")[tool.ROUTER_MOVED])

    def test_pair_uses_each_kind_of_board_as_the_root(self):
        self.assertTrue(self.run_tool("pair"), self.text())
        self.assertEqual(2, self.text().count("Root: "))

    def test_pair_finds_lost_statuses(self):
        def change(ports):
            ports[1].loses_statuses = True
        self.assertFalse(self.run_tool("pair", change=change))
        self.assertIn("FAIL  statuses from COM4", self.text())

    def test_pair_finds_repeated_commands(self):
        def change(ports):
            ports[1].repeats_commands = True
        self.assertFalse(self.run_tool("pair", change=change))

    def test_chain_forces_the_parents(self):
        self.assertTrue(self.run_tool("chain"), self.text())
        self.assertIn("2 hops, parent 00:01", self.text())

    def test_chain_needs_three_boards(self):
        with self.assertRaises(tool.BenchError):
            self.run_tool("chain", boards=2)

    def test_restart_of_the_root(self):
        self.assertTrue(self.run_tool("restart"), self.text())

    def test_router_waits_for_the_new_channel(self):
        def move(text, ports):
            if "Now change" in text:
                self.air.channel = 11
                ports[0].put("NT event old=0 at=1 type=0 reason=1 board=0 from=6 to=11 text=Moved")

        def change(ports):
            for port in ports:
                port.settings["wifi"] = "61:62"
                port.boot(1)
        self.assertTrue(self.run_tool("router", change=change, on_say=move), self.text())

    def test_router_fails_if_nothing_happens(self):
        def change(ports):
            for port in ports:
                port.settings["wifi"] = "61:62"
                port.boot(1)
        self.assertFalse(self.run_tool("router", change=change))

    def test_channels_follows_a_board_that_is_the_router(self):
        self.air.channel = 1
        self.assertTrue(self.run_tool("channels"), self.text())
        self.assertEqual(9, self.text().count("the root followed"))
        self.assertIn("1 after 20 s without a signal", self.text().replace(",", ""))
        self.assertEqual({""}, {board.settings["wifi"] for board in self.air.boards})

    def test_channels_fails_if_the_root_stays(self):
        self.air.channel = 1

        def change(ports):
            ports[0].follows = False
        self.assertFalse(self.run_tool("channels", change=change))
        self.assertIn("the root did not follow", self.text())

    def test_channels_keeps_the_router_of_the_user(self):
        def change(ports):
            ports[0].settings["wifi"] = "61:62"
            ports[0].boot(1)
        with self.assertRaises(tool.BenchError):
            self.run_tool("channels", change=change)
        self.assertEqual("61:62", self.air.boards[0].settings["wifi"])

    def test_a_long_run_with_load(self):
        self.assertTrue(self.run_tool("run", "--hours", "1", "--load", "20"), self.text())
        self.assertRegex(self.text(), r"Commands: \d+ sent")

    def test_poor_way_to_the_root(self):
        self.assertTrue(self.run_tool("poor"), self.text())
        self.assertEqual("", self.air.boards[2].settings["poor"])

    def test_poor_fails_if_the_node_stays(self):
        def change(ports):
            ports[2].learns = False
        self.assertFalse(self.run_tool("poor", change=change))
        self.assertIn("100% of the time", self.text())

    def test_storm(self):
        self.assertTrue(self.run_tool("storm"), self.text())

    def test_storm_with_two_boards(self):
        self.assertTrue(self.run_tool("storm", boards=2), self.text())

    def test_storm_finds_a_crash(self):
        def change(ports):
            ports[1].crashes = True
        self.assertFalse(self.run_tool("storm", change=change))
        self.assertIn("crash", self.text())

    def test_replay(self):
        self.assertTrue(self.run_tool("replay"), self.text())
        self.assertEqual("", self.air.boards[0].settings["trick"])

    def test_replay_finds_a_command_that_ran_again(self):
        def change(ports):
            ports[1].repeats_commands = True
        self.assertFalse(self.run_tool("replay", change=change))

    def test_password(self):
        self.assertTrue(self.run_tool("password"), self.text())
        self.assertEqual("", self.air.boards[2].settings["trick"])

    def test_password_finds_a_stranger_inside(self):
        def change(ports):
            ports[2].has_check = False
        self.assertFalse(self.run_tool("password", change=change))

    def test_cpu(self):
        self.assertTrue(self.run_tool("cpu"), self.text())
        self.assertIn("middle node library 1.00%", self.text())

    def test_cpu_above_the_goal_fails(self):
        def change(ports):
            ports[1].busy = 3
        self.assertFalse(self.run_tool("cpu", change=change))

    def test_memory(self):
        self.assertTrue(self.run_tool("memory"), self.text())

    def test_a_board_becomes_a_node(self):
        self.assertTrue(self.run_tool("node", boards=2), self.text())
        self.assertEqual({"node"}, {board.role for board in self.air.boards})

    def test_a_long_run_passes(self):
        self.assertTrue(self.run_tool("run", "--hours", "2"), self.text())
        folder = next(tool.LOGS.glob("*-run"))
        self.assertIn("2.0", (folder / "report.txt").read_text(encoding="utf-8"))

    def test_a_long_run_shows_the_links(self):
        def change(ports):
            ports[1].poor = True
        self.assertTrue(self.run_tool("run", "--hours", "2", change=change), self.text())
        self.assertIn("100% of the time: parent AA:00:00:00:00:00, 1 hops, signal -60 dBm, "
                      "weakest -70 dBm", self.text())
        self.assertIn("3.0 times as long as one try. POOR LINK", self.text())
        self.assertEqual(1, self.text().count("POOR LINK"))

    def test_a_parent_without_a_cable(self):
        self.assertIn("no USB cable", tool.describe_link(None))

    def test_a_long_run_finds_a_crash(self):
        def crash(text, ports):
            if "1.0 hours left" in text and ports[1].reset != 4:
                ports[1].boot(4)
        self.assertFalse(self.run_tool("run", "--hours", "2", on_say=crash))
        self.assertIn("1 restarts (crash)", self.text())

    def test_a_long_run_finds_lost_memory(self):
        def change(ports):
            ports[2].leaks = 1
        self.assertFalse(self.run_tool("run", "--hours", "2", change=change))
        self.assertIn("lost", self.text())

    def test_a_board_without_power_for_some_time(self):
        def unplug(text, ports):
            if "1.0 hours left" in text and ports[1].opens:
                ports[1].opens = False
                ports[1].role = "off"
            if "0.5 hours left" in text and not ports[1].opens:
                ports[1].opens = True
                ports[1].boot(1)
        self.assertFalse(self.run_tool("run", "--hours", "2", on_say=unplug))
        self.assertIn("1 restarts (power on)", self.text())
        self.assertRegex(self.text(), r"longest gap 1[89]\d\d s")

    def test_freshness(self):
        share, gap = tool.freshness([0, 5, 10, 40], 0, 45)
        self.assertEqual(30, gap)
        self.assertAlmostEqual(30 / 45, share)

    def test_upload_tries_the_other_chip(self):
        calls = []

        def run(command, **_):
            calls.append(command[command.index("-e") + 1])
            good = "esp32s3" in calls[-1]
            return SimpleNamespace(returncode=0 if good else 1,
                                   stdout="This chip is ESP32-S3, not ESP32-C3.")

        tool.platformio = lambda: ["pio"]
        info = SimpleNamespace(device="COM3", vid=0x303A)
        self.assertTrue(tool.upload(info, 3, run))
        self.assertEqual(["bench-esp32c3-core3", "bench-esp32s3-core3"], calls)
        calls.clear()
        self.assertTrue(tool.upload(SimpleNamespace(device="COM4", vid=0x10C4), 3, run))
        self.assertEqual(["bench-esp32-core3", "bench-esp32s3-core3"], calls)


if __name__ == "__main__":
    unittest.main()
