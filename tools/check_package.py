#!/usr/bin/env python3
"""Checks the package that users install. It does not publish anything.

It packs the library with PlatformIO and unpacks the result to build/package. Then:

1. It compares the files in the package with the files in Git. All of src, examples
   and docs must be there, and nothing that Git does not know.
2. "lint" runs arduino-lint on the package, with the rules of the Arduino Library Manager.
3. "install" makes a new project, as a user does it, installs the package there and
   builds BasicNode. It uses the platform and the board of an environment in
   platformio.ini, and nothing else from that file.

Usage:
  python3 tools/check_package.py                       check only the files
  python3 tools/check_package.py lint [--private]
  python3 tools/check_package.py install esp32c3-core3

--private accepts that nobody can open the page of the library yet. Do not use it
after the repository is public.

Needs PlatformIO. "lint" also needs arduino-lint 1.3.
"""

import argparse
import json
import re
import shutil
import subprocess
import sys
import tarfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "package"

FOLDERS = ("src", "examples", "docs")
FILES = ("library.json", "library.properties", "LICENSE", "README.md", "CHANGELOG.md",
         "CONTRIBUTING.md", "SECURITY.md")

# arduino-lint: the url in library.properties does not open.
DEAD_URL_RULE = "LP042"

# PlatformIO downloads the list of license names each time it packs, and does not try again.
LICENSE_DOWNLOAD_ERROR = "Could not load SPDX licenses"
RETRY_WAITS_SECONDS = (5, 15, 30)


def file_problems(packed, tracked):
    """Compares the names in the package with the names in Git. Returns one text for each problem."""
    expected = {name for name in tracked
                if name in FILES or name.split("/")[0] in FOLDERS} | set(FILES)
    return ([f"{name} is missing in the package" for name in sorted(expected - set(packed))]
            + [f"{name} must not be in the package" for name in sorted(set(packed) - expected)])


def lint_problems(report, private):
    """Returns one text for each error or warning in a JSON report of arduino-lint."""
    problems = []
    for project in report["projects"]:
        for rule in project["rules"] or []:
            if rule["result"] != "fail" or (private and rule["ID"] == DEAD_URL_RULE):
                continue
            problems.append(f"{Path(project['path']).name}: {rule['ID']} {rule['message']}")
    return problems


def run_pack(command):
    """Runs the pack command. Only a failed download of the license list starts it again."""
    for wait in (*RETRY_WAITS_SECONDS, None):
        result = subprocess.run(command, capture_output=True, text=True, check=False)
        if result.returncode == 0:
            return
        output = result.stdout + result.stderr
        if wait is None or LICENSE_DOWNLOAD_ERROR not in output:
            sys.exit(f"PlatformIO could not pack the library.\n{output}")
        print(f"The license list did not download. Next try in {wait} seconds.", file=sys.stderr)
        time.sleep(wait)


def pack():
    """Packs the library. Returns the package file and the names of the files in it."""
    shutil.rmtree(BUILD, ignore_errors=True)
    BUILD.mkdir(parents=True)
    package = BUILD / "NowTree.tar.gz"
    run_pack(["pio", "pkg", "pack", "--output", package, ROOT])
    with tarfile.open(package) as archive:
        archive.extractall(BUILD / "NowTree", filter="data")
        return package, [member.name for member in archive.getmembers() if not member.isdir()]


def check_files(packed):
    """Checks the names of the files in the package."""
    result = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True,
                            check=True)
    return file_problems(packed, result.stdout.splitlines())


def check_lint(private):
    """Runs arduino-lint on the unpacked package."""
    # After the library is in the Library Manager, "submit" must become "update".
    result = subprocess.run(
        ["arduino-lint", "--library-manager", "submit", "--compliance", "strict",
         "--format", "json", BUILD / "NowTree"],
        capture_output=True, text=True, check=False)
    try:
        report = json.loads(result.stdout)
    except ValueError:
        return [f"arduino-lint did not finish.\n{result.stdout}{result.stderr}"]
    return lint_problems(report, private)


def check_install(package, environment):
    """Builds BasicNode in a new project that gets the library only from the package."""
    result = subprocess.run(["pio", "project", "config", "--json-output"], cwd=ROOT,
                            capture_output=True, text=True, check=True)
    options = dict(json.loads(result.stdout)).get(f"env:{environment}")
    if options is None:
        return [f"platformio.ini has no environment {environment}"]
    options = dict(options)

    project = BUILD / "project"
    source = project / "src"
    source.mkdir(parents=True)
    (project / "platformio.ini").write_text(
        f"[env:{environment}]\n"
        f"platform = {options['platform']}\n"
        f"board = {options['board']}\n"
        "framework = arduino\n"
        f"lib_deps = {package.as_uri()}\n", encoding="utf-8")

    # The steps in examples/README.md: take the sketch, and fill in secrets.h.
    example = BUILD / "NowTree" / "examples" / "BasicNode"
    shutil.copy(example / "BasicNode.ino", source)
    secrets = (example / "secrets.example.h").read_text(encoding="utf-8")
    secrets, count = re.subn(r'(#define MESH_PASSWORD) ""', r'\1 "only-for-this-build"', secrets)
    if count != 1:
        return ["secrets.example.h of BasicNode has no empty MESH_PASSWORD"]
    (source / "secrets.h").write_text(secrets, encoding="utf-8")

    if subprocess.run(["pio", "run", "--project-dir", project], check=False).returncode != 0:
        return [f"BasicNode does not build in a new project for {environment}"]
    return []


def main():
    """Packs the library and runs the checks."""
    parser = argparse.ArgumentParser(description="Checks the package that users install.")
    commands = parser.add_subparsers(dest="command")
    commands.add_parser("lint").add_argument("--private", action="store_true")
    commands.add_parser("install").add_argument("environment")
    arguments = parser.parse_args()

    package, packed = pack()
    problems = check_files(packed)
    if arguments.command == "lint":
        problems += check_lint(arguments.private)
    elif arguments.command == "install":
        problems += check_install(package, arguments.environment)
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        return 1
    print(f"The package is fine. It has {len(packed)} files.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
