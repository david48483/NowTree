#!/usr/bin/env python3
"""Checks the pages for users and contributors.

It does three checks:

1. Every C++ block that includes NowTree.h compiles on this computer. Nothing is
   linked or run. A small replacement stands in for Arduino.h. So a program that
   uses Serial but does not include Arduino.h fails, like in PlatformIO.
2. Every link to a file or to a title in this repository leads somewhere. Links to
   web sites are not checked.
3. Every setting in Config.h is in docs/CONFIGURATION.md.

Usage: python3 tools/check_docs.py [folder of the library]
"""

import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ARDUINO = """
#pragma once
#include <cstdint>
struct FakeSerial {
  void begin(unsigned long) {}
  void println(const char*) {}
  void printf(const char*, ...) __attribute__((format(printf, 2, 3))) {}
};
static FakeSerial Serial;
inline uint32_t millis() { return 0; }
inline void delay(uint32_t) {}
"""

BLOCK = re.compile(r"^( *)```(\w*)\n(.*?)^\1```", re.MULTILINE | re.DOTALL)
LINK = re.compile(r"\[[^\]]*\]\(([^)\s]+)\)")
TITLE = re.compile(r"^#+ +(.+?) *$", re.MULTILINE)
STRUCT = re.compile(r"^struct (\w+)(?: : \w+)? \{\n(.*?)^\};", re.MULTILINE | re.DOTALL)
FIELD = re.compile(r"^  ([\w:]+)[ *]+(\w+)(?: = [^;]+)?;", re.MULTILINE)


def pages(root):
    """Lists all pages that Git does not ignore."""
    result = subprocess.run(
        ["git", "ls-files", "--cached", "--others", "--exclude-standard", "*.md"],
        cwd=root, capture_output=True, text=True, check=True)
    return sorted(root / name for name in result.stdout.splitlines())


def anchor(title):
    """Gives the name that GitHub makes from a title, for links like #this-one."""
    return re.sub(r"[^\w\- ]", "", title.lower()).replace(" ", "-")


def check_links(root):
    """Returns one text for each link that leads nowhere."""
    problems = []
    for page in pages(root):
        text = BLOCK.sub("", page.read_text(encoding="utf-8"))
        for link in LINK.findall(text):
            if re.match(r"\w+:", link):
                continue
            path, _, name = link.partition("#")
            target = (page.parent / path).resolve() if path else page
            place = page.relative_to(root)
            if not target.exists():
                problems.append(f"{place}: {link} does not exist")
            elif name and target.suffix == ".md":
                plain = BLOCK.sub("", target.read_text(encoding="utf-8"))
                if name not in map(anchor, TITLE.findall(plain)):
                    problems.append(f"{place}: {link} has no such title")
    return problems


def check_settings(root):
    """Returns one text for each setting that CONFIGURATION.md does not name."""
    header = (root / "src/nowtree/Config.h").read_text(encoding="utf-8")
    page = (root / "docs/CONFIGURATION.md").read_text(encoding="utf-8")
    structs = {name: FIELD.findall(body) for name, body in STRUCT.findall(header)}
    problems = []

    def visit(struct, prefix):
        for kind, name in structs[struct]:
            if kind in structs:
                visit(kind, f"{prefix}{name}.")
            elif f"`{prefix}{name}`" not in page:
                problems.append(f"docs/CONFIGURATION.md: {prefix}{name} is missing")

    for struct in ("CommonConfig", "NodeConfig", "RootConfig"):
        if not structs.get(struct):
            problems.append(f"Config.h: no settings found in {struct}")
        else:
            visit(struct, "")
    return problems


def check_programs(root):
    """Compiles the C++ programs in the pages. Returns the problems and their number."""
    compiler = os.environ.get("CXX", "g++")
    problems = []
    count = 0
    for page in pages(root):
        for _, language, code in BLOCK.findall(page.read_text(encoding="utf-8")):
            if language != "cpp" or "#include <NowTree.h>" not in code:
                continue
            count += 1
            with tempfile.TemporaryDirectory() as folder:
                Path(folder, "Arduino.h").write_text(ARDUINO, encoding="utf-8")
                result = subprocess.run(
                    [compiler, "-std=c++11", "-Wall", "-Wextra", "-Werror", "-fsyntax-only",
                     f"-I{root / 'src'}", f"-I{folder}", "-x", "c++", "-"],
                    input=code, capture_output=True, text=True, check=False)
            if result.returncode != 0:
                problems.append(f"{page.relative_to(root)}: a program does not compile\n"
                                f"{result.stderr}")
    if count == 0:
        problems.append("No program was found in the pages. Is this the right folder?")
    return problems, count


def main():
    """Runs all checks."""
    root = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).parents[1]).resolve()
    problems, count = check_programs(root)
    problems += check_links(root) + check_settings(root)
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        return 1
    print(f"{len(pages(root))} pages and {count} programs are fine.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
