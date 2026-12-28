#!/usr/bin/env python3
"""Checks that the core and the public headers do not depend on hardware.

It does two checks:

1. Every file in src/, except src/nowtree/platform/, includes only standard C++
   headers and files of the library. So a header like Arduino.h, esp_now.h or
   mbedtls/ccm.h fails the check.
2. Every public header compiles alone on this computer, and so does a program
   that uses the whole interface (test/interface/usage.cpp). Nothing is linked,
   so this works even for functions that are not written yet.

Usage: python3 tools/check_headers.py [folder of the library]
"""

import os
import re
import subprocess
import sys
from pathlib import Path

# A list of what is allowed, and not of what is forbidden. This way a new
# hardware header is found even if nobody thought of it.
STANDARD_HEADERS = {
    "algorithm", "array", "atomic", "bitset", "cassert", "cctype", "cinttypes",
    "climits", "cmath", "cstdarg", "cstddef", "cstdint", "cstdio", "cstdlib",
    "cstring", "deque", "functional", "initializer_list", "iterator", "limits",
    "list", "map", "memory", "new", "numeric", "queue", "set", "string", "tuple",
    "type_traits", "unordered_map", "unordered_set", "utility", "vector",
}

SOURCE_ENDINGS = {".h", ".hpp", ".c", ".cpp", ".inl"}
INCLUDE = re.compile(r"^\s*#\s*(?:include|include_next|import)\b\s*(.*)$")
TARGET = re.compile(r'^(?:<([^>]+)>|"([^"]+)")')


def is_inside(path, folder):
    """Tells if a path is in a folder or below it."""
    return folder == path or folder in path.parents


def check_includes(root):
    """Returns one text for each include that is not allowed."""
    source = (root / "src").resolve()
    platform = source / "nowtree" / "platform"
    problems = []
    for file in sorted(source.rglob("*")):
        if file.suffix not in SOURCE_ENDINGS or is_inside(file, platform):
            continue
        for number, line in enumerate(file.read_text(encoding="utf-8").splitlines(), 1):
            include = INCLUDE.match(line)
            if not include:
                continue
            place = f"{file.relative_to(source.parent)}:{number}"
            target = TARGET.match(include.group(1))
            if not target:
                problems.append(f"{place}: write the file name in the include, not a macro")
                continue
            standard, own = target.groups()
            if standard:
                if standard not in STANDARD_HEADERS:
                    problems.append(f"{place}: <{standard}> is not a standard C++ header")
                continue
            found = [p.resolve() for p in (file.parent / own, source / own) if p.is_file()]
            if not found or not is_inside(found[0], source):
                problems.append(f'{place}: "{own}" is not a file of the library')
            elif is_inside(found[0], platform):
                problems.append(f'{place}: "{own}" is hardware code from src/nowtree/platform')
    return problems


def check_compiles(root):
    """Returns one text for each public header or program that does not compile."""
    headers = [root / "src" / "NowTree.h", *sorted((root / "src" / "nowtree").glob("*.h"))]
    compiler = os.environ.get("CXX", "g++")
    problems = []
    for standard in ("c++11", "c++17"):
        for file in [*headers, root / "test" / "interface" / "usage.cpp"]:
            command = [compiler, f"-std={standard}", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
                       "-fsyntax-only", f"-I{root / 'src'}", "-x", "c++", "-"]
            result = subprocess.run(command, input=f'#include "{file.resolve()}"\n', text=True,
                                    capture_output=True, check=False)
            if result.returncode != 0:
                problems.append(f"{file.relative_to(root)} with {standard}:\n{result.stderr}")
    return problems


def main():
    """Runs both checks and prints the problems."""
    root = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).parent.parent).resolve()
    problems = check_includes(root) + check_compiles(root)
    for problem in problems:
        print(problem)
    print(f"{len(problems)} problems found." if problems else "Headers are good.")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
