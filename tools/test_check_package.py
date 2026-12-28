"""Tests for the package check in check_package.py.

Run: python3 -m unittest discover -s tools -p "test_check_package.py"
"""

import unittest

from check_package import FILES, file_problems, lint_problems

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


if __name__ == "__main__":
    unittest.main()
