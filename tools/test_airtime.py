"""Tests for tools/airtime.py and docs/COST.md.

Run: python3 -m unittest discover -s tools

The expected numbers were calculated apart from the tool. If a test fails after
a change in the formula or in a message, find out which side is wrong. Do not
only copy the new number into the test.
"""

import contextlib
import io
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

import airtime

NODE_COUNTS = (10, 20, 50, 100, 200, 320)
TOLERANCE = 0.01
ROOT = Path(__file__).resolve().parent.parent


class ReferenceTest(unittest.TestCase):
    """Compares the tool with the reference numbers."""

    def check(self, actual, expected, name):
        """Checks one value. expected is text, for example "1.65".

        The value must round to the expected text, or be within 1% of it.
        """
        reference = float(expected)
        decimals = len(expected.partition(".")[2])
        same_text = f"{actual:.{decimals}f}" == expected
        close = abs(actual - reference) <= TOLERANCE * reference
        self.assertTrue(same_text or close, f"{name}: got {actual}, want {expected}")

    def check_row(self, function, expected, name):
        """Checks one value for every number of nodes."""
        for nodes, text in zip(NODE_COUNTS, expected.split()):
            self.check(function(nodes), text, f"{name}, N={nodes}")

    def test_message_sizes(self):
        self.assertEqual(airtime.status_bytes(16), 55)
        self.assertEqual(airtime.beacon_bytes(20), 48)
        self.assertEqual(airtime.beacon_bytes(320), 85)
        self.assertEqual(airtime.JOIN_BYTES, 53)
        self.assertEqual(airtime.assign_bytes(3), 61)
        self.assertEqual(airtime.cmd_bytes(3), 68)
        self.assertEqual(airtime.CMD_ACK_BYTES, 33)
        self.assertEqual(airtime.GROUP_CMD_BYTES, 49)
        self.assertEqual(airtime.CHANNEL_MOVE_BYTES, 31)
        self.assertEqual(airtime.PROBE_BYTES, 24)

    def test_one_message(self):
        for size, expected in ((55, "1.65"), (45, "1.57"), (68, "1.75"), (33, "1.47")):
            self.check(airtime.unicast_ms(size), expected, f"unicast {size}")
        for size, expected in (
            (48, "1.28"),
            (85, "1.58"),
            (49, "1.29"),
            (31, "1.14"),
            (24, "1.09"),
            (238, "2.80"),
            (1054, "9.55"),
        ):
            self.check(airtime.broadcast_ms(size), expected, f"broadcast {size}")

    def test_faster_rate_shortens_only_the_data(self):
        # 100 + 43 bytes are 1144 us at 1 Mbps and 104 us at 11 Mbps.
        saved_ms = airtime.broadcast_ms(100) - airtime.broadcast_ms(100, 11.0)
        self.assertAlmostEqual(saved_ms, 1.040)

    def test_airtime_by_nodes(self):
        rows = (
            ("statuses", lambda n: airtime.all_statuses_ms(n, 3),
             "50 99 248 495 990 1584"),
            ("beacons", airtime.all_beacons_ms, "13 26 66 136 291 504"),
            ("round", lambda n: airtime.round_ms(n, 3), "62 125 313 631 1281 2088"),
            ("round with separate ACKs",
             lambda n: airtime.round_ms(n, 3) + airtime.separate_acks_ms(n, 3),
             "106 213 534 1073 2166 3503"),
            ("command", lambda n: airtime.command_ms(3), "10 10 10 10 10 10"),
            ("group command", airtime.group_command_ms, "5 9 22 44 86 138"),
            ("channel move", airtime.channel_move_ms, "34 69 172 343 686 1098"),
            ("joins", lambda n: airtime.all_joins_ms(n, 3), "49 98 245 490 980 1569"),
            ("assigns", lambda n: airtime.all_assigns_ms(n, 3),
             "51 102 255 509 1019 1630"),
        )
        for name, function, expected in rows:
            self.check_row(function, expected, name)

    def test_channel_use(self):
        rows = {
            (2, 5): "0.9 1.8 4.6 9.3 19.0 31.2",
            (3, 5): "1.2 2.5 6.3 12.6 25.6 41.8",
            (4, 5): "1.6 3.2 7.9 15.9 32.2 52.3",
            (2, 10): "0.5 0.9 2.3 4.7 9.5 15.6",
            (3, 10): "0.6 1.2 3.1 6.3 12.8 20.9",
            (4, 10): "0.8 1.6 4.0 8.0 16.1 26.2",
        }
        for (hops, round_s), expected in rows.items():
            self.check_row(
                lambda n, h=hops, r=round_s: 100 * airtime.utilization(n, h, r),
                expected,
                f"H={hops}, {round_s} s",
            )

    def test_largest_network(self):
        expected = {2: "308 583 1488", 3: "232 450 1212", 4: "186 364 1014"}
        for hops, row in expected.items():
            for round_s, text in zip((5, 10, 30), row.split()):
                self.check(airtime.max_nodes(hops, round_s), text, f"H={hops}")
        for round_s, with_ack, text in (
            (5, False, "33"),
            (10, False, "47"),
            (5, True, "24"),
            (10, True, "34"),
        ):
            self.check(airtime.max_flood_nodes(round_s, with_ack), text, "flood")

    def test_status_size(self):
        rows = (
            (1, "40 1.53 2.3 322 246 474"),
            (16, "55 1.65 2.5 308 232 450"),
            (50, "89 1.92 2.8 278 207 403"),
            (100, "139 2.32 3.3 243 178 349"),
            (211, "250 3.21 4.4 190 136 268"),
        )
        for data, expected in rows:
            size = airtime.status_bytes(data)
            actual = (
                size,
                airtime.unicast_ms(size),
                100 * airtime.utilization(20, 3, 5, data),
                airtime.max_nodes(2, 5, data),
                airtime.max_nodes(3, 5, data),
                airtime.max_nodes(3, 10, data),
            )
            for value, text in zip(actual, expected.split()):
                self.check(value, text, f"status data {data}")

    def test_file_transfer_minutes(self):
        rows = {
            20: "2.4 1.7 6 4 52",
            100: "12 8 27 19 262",
            320: "40 28 85 59 838",
        }
        for nodes, expected in rows.items():
            actual = (
                airtime.file_quiet_ms(nodes, 208),
                airtime.file_quiet_ms(nodes, 1024),
                airtime.file_shared_ms(nodes, 208),
                airtime.file_shared_ms(nodes, 1024),
                airtime.file_one_by_one_ms(nodes, 208),
            )
            for value, text in zip(actual, expected.split()):
                self.check(value / 60000, text, f"file, N={nodes}")


class CodecTest(unittest.TestCase):
    """Compares the message sizes with the ones that the codec writes."""

    def codec_sizes(self):
        """Builds tools/message_sizes and returns {(name, parameter): size}."""
        sources = (
            "tools/message_sizes/main.cpp",
            "src/nowtree/MacAddress.cpp",
            "src/nowtree/internal/Codec.cpp",
        )
        with tempfile.TemporaryDirectory() as folder:
            program = str(Path(folder) / "message_sizes")
            command = [os.environ.get("CXX", "c++"), "-std=c++11", "-Isrc"]
            command += ["-Itest/support", *sources, "-o", program]
            build = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([program], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)
        lines = (line.split() for line in run.stdout.splitlines())
        return {(name, int(value)): int(size) for name, value, size in lines}

    def test_sizes_match_the_codec(self):
        expected = {
            ("JOIN", 0): airtime.JOIN_BYTES,
            ("CMD_ACK", 0): airtime.CMD_ACK_BYTES,
            ("GROUP_CMD", 0): airtime.GROUP_CMD_BYTES,
            ("CHANNEL_MOVE", 0): airtime.CHANNEL_MOVE_BYTES,
            ("PROBE", 0): airtime.PROBE_BYTES,
        }
        for data_bytes in (1, 16, 211, 1431):
            expected["STATUS", data_bytes] = airtime.status_bytes(data_bytes)
        for hops in (1, 3, 16):
            expected["CMD", hops] = airtime.cmd_bytes(hops)
            expected["ASSIGN", hops] = airtime.assign_bytes(hops)
        for ack_bytes in (0, 3, 40):
            expected["BEACON", ack_bytes] = airtime.beacon_bytes(8 * ack_bytes)
        self.assertEqual(
            self.codec_sizes(),
            expected,
            "Change the sizes in tools/airtime.py. Then create docs/COST.md again.",
        )


class SimulationTest(unittest.TestCase):
    """Compares the formula with the networks that the simulator measured."""

    def test_formula_matches_the_simulation(self):
        for nodes, round_s, hops, measured in airtime.SIMULATED:
            with self.subTest(nodes=nodes):
                formula = airtime.utilization(nodes, hops, round_s) * 100
                self.assertLess(abs(measured / formula - 1), 0.10)


class DocumentTest(unittest.TestCase):
    """Checks that docs/COST.md matches the tool."""

    def test_document_is_up_to_date(self):
        self.assertEqual(
            airtime.DOC_PATH.read_text(encoding="utf-8"),
            airtime.document(),
            "Run: python3 tools/airtime.py --write-doc",
        )


class CommandLineTest(unittest.TestCase):
    """Checks the command line."""

    def run_tool(self, *arguments):
        """Runs the tool and returns what it printed."""
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(airtime.main(list(arguments)), 0)
        return output.getvalue()

    def test_report(self):
        text = self.run_tool("--nodes", "320", "--hops", "3", "--round", "5")
        self.assertIn("41.8%, above the 30% limit", text)
        self.assertIn("232 nodes", text)

    def test_large_status_needs_v2(self):
        self.assertNotIn("needs ESP-NOW V2", self.run_tool("--status-bytes", "211"))
        self.assertIn("needs ESP-NOW V2", self.run_tool("--status-bytes", "212"))

    def test_bad_values_are_refused(self):
        for option, value in (
            ("--nodes", "0"),
            ("--hops", "x"),
            ("--round", "7"),
            ("--status-bytes", "1432"),
            ("--rate", "54"),
        ):
            with self.subTest(option=option):
                with contextlib.redirect_stderr(io.StringIO()):
                    with self.assertRaises(SystemExit):
                        airtime.main([option, value])


if __name__ == "__main__":
    unittest.main()
