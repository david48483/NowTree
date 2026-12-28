"""Tests for the package check in check_package.py.

Run: python3 -m unittest discover -s tools -p "test_check_package.py"
"""

import contextlib
import io
import subprocess
import unittest
from unittest import mock

from check_package import (FILES, LICENSE_DOWNLOAD_ERROR, RETRY_WAITS_SECONDS, file_problems,
                           lint_problems, run_pack)

TRACKED = [*FILES, "src/NowTree.h", "docs/COST.md", "test/test_main.cpp", ".gitignore"]
PACKED = [*FILES, "src/NowTree.h", "docs/COST.md"]


def report(rule, result="fail"):
    """Makes a report of arduino-lint with one rule."""
    return {"projects": [
        {"path": "/build/NowTree", "rules": [{"ID": rule, "result": result, "message": "Bad."}]},
        {"path": "/build/NowTree/examples/BasicNode", "rules": None},
    ]}


class FileCheck(unittest.TestCase):
    """Compares lists of names."""

    def test_accepts_the_right_files(self):
        self.assertEqual([], file_problems(PACKED, TRACKED))

    def test_finds_a_missing_file(self):
        self.assertEqual(["src/NowTree.h is missing in the package"],
                         file_problems([n for n in PACKED if n != "src/NowTree.h"], TRACKED))

    def test_finds_files_that_do_not_belong(self):
        for name in ("docs/notes.md", "examples/BasicNode/secrets.h", "test/test_main.cpp",
                     ".gitignore"):
            with self.subTest(name=name):
                self.assertEqual([f"{name} must not be in the package"],
                                 file_problems([*PACKED, name], TRACKED))


class LintCheck(unittest.TestCase):
    """Reads reports of arduino-lint."""

    def test_reports_a_failed_rule(self):
        for private in (False, True):
            self.assertEqual(["NowTree: LP018 Bad."], lint_problems(report("LP018"), private))

    def test_accepts_a_passed_rule(self):
        self.assertEqual([], lint_problems(report("LP018", "pass"), False))

    def test_accepts_a_dead_page_only_while_private(self):
        self.assertEqual([], lint_problems(report("LP042"), True))
        self.assertEqual(["NowTree: LP042 Bad."], lint_problems(report("LP042"), False))


class PackRetry(unittest.TestCase):
    """Replaces PlatformIO with a list of results, and does not wait."""

    def attempts(self, *errors):
        """Packs once. Each error is one failed try, and None is a good one. Counts the tries."""
        results = [subprocess.CompletedProcess([], int(error is not None), "", error or "")
                   for error in errors]
        with mock.patch("subprocess.run", side_effect=results) as run, \
                mock.patch("time.sleep"), contextlib.redirect_stderr(io.StringIO()):
            try:
                run_pack(["pio"])
            except SystemExit as stop:
                return run.call_count, str(stop)
        return run.call_count, None

    def test_tries_again_after_a_failed_download(self):
        self.assertEqual((2, None), self.attempts(LICENSE_DOWNLOAD_ERROR, None))

    def test_stops_at_once_after_a_real_error(self):
        count, message = self.attempts("Invalid semantic versioning format")
        self.assertEqual(1, count)
        self.assertIn("Invalid semantic versioning format", message)

    def test_gives_up_when_the_download_never_works(self):
        tries = len(RETRY_WAITS_SECONDS) + 1
        count, message = self.attempts(*[LICENSE_DOWNLOAD_ERROR] * tries)
        self.assertEqual(tries, count)
        self.assertIn(LICENSE_DOWNLOAD_ERROR, message)


if __name__ == "__main__":
    unittest.main()
