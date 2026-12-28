"""Tests for the include check in check_headers.py.

Run: python3 -m unittest discover -s tools -p "test_check_headers.py"
"""

import tempfile
import unittest
from pathlib import Path

from check_headers import check_includes


class IncludeCheck(unittest.TestCase):
    """Writes small libraries to a temporary folder and checks them."""

    def problems(self, files):
        """Returns the problems of a library with these files."""
        with tempfile.TemporaryDirectory() as folder:
            for name, text in files.items():
                path = Path(folder, "src", name)
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            return check_includes(Path(folder))

    def test_accepts_standard_and_own_headers(self):
        self.assertEqual([], self.problems({
            "NowTree.h": '#include "nowtree/Error.h"\n',
            "nowtree/Error.h": "#include <cstdint>\n",
            "nowtree/internal/Tree.cpp": '#include "../Error.h"\n',
        }))

    def test_rejects_hardware_headers(self):
        for header in ("<Arduino.h>", '"Arduino.h"', "<esp_now.h>", "<WiFi.h>",
                       "<freertos/FreeRTOS.h>", "<mbedtls/ccm.h>", "<nvs_flash.h>"):
            for file in ("NowTree.h", "nowtree/Node.h", "nowtree/internal/Tree.cpp"):
                with self.subTest(header=header, file=file):
                    self.assertEqual(1, len(self.problems({file: f"  #  include {header}\n"})))

    def test_rejects_a_macro(self):
        self.assertEqual(1, len(self.problems({"nowtree/Node.h": "#include HEADER\n"})))

    def test_platform_can_use_hardware_but_the_core_cannot_use_platform(self):
        platform = {"nowtree/platform/Radio.h": "#include <esp_now.h>\n"}
        self.assertEqual([], self.problems(platform))
        core = {"nowtree/internal/Tree.h": '#include "../platform/Radio.h"\n'}
        self.assertEqual(1, len(self.problems({**platform, **core})))


if __name__ == "__main__":
    unittest.main()
