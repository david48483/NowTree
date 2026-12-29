#!/usr/bin/env bash
# Checks the code without building it for a board. CI runs the same script.
#
#   tools/check.sh          run every check
#   tools/check.sh format   run one check: format, version, headers, tidy or docs
#
# Needs clang-format 18, clang-tidy 18, Doxygen 1.9.8 and libmbedtls-dev.
# Other versions can give different results.
set -euo pipefail
cd "$(dirname "$0")/.."

# The name of a tool may end with its version, for example clang-format-18.
find_tool() {
  command -v "$1-18" || command -v "$1" || { echo "$1 is not installed." >&2; return 1; }
}

list_files() {
  git ls-files --cached --others --exclude-standard -- "$@"
}

check_format() {
  local tool
  tool=$(find_tool clang-format)
  list_files '*.h' '*.cpp' '*.ino' | xargs -r "$tool" --dry-run -Werror
}

# The version is written in four files. They must agree.
check_version() {
  local header json properties component
  header=$(sed -n 's/^#define NOWTREE_VERSION "\(.*\)"$/\1/p' src/NowTree.h)
  json=$(sed -n 's/^  "version": "\(.*\)",$/\1/p' library.json)
  properties=$(sed -n 's/^version=//p' library.properties)
  component=$(sed -n 's/^version: "\(.*\)"$/\1/p' idf_component.yml)
  if [[ -z "$header" || "$header" != "$json" || "$header" != "$properties" ||
    "$header" != "$component" ]]; then
    echo "Versions differ. NowTree.h: $header, library.json: $json," \
      "library.properties: $properties, idf_component.yml: $component" >&2
    return 1
  fi
}

# The core and the public headers must work without a board.
check_headers() {
  python3 tools/check_headers.py
}

# Code in platform/ needs the ESP32 headers, so only the board builds check it.
# MbedtlsCrypto is the exception. It uses only mbedTLS.
check_tidy() {
  local tool
  tool=$(find_tool clang-tidy)
  list_files 'src/*.h' 'src/*.cpp' 'sim/*.h' 'sim/*.cpp' |
    grep -vP '^src/nowtree/platform/(?!MbedtlsCrypto\.)' |
    xargs -r -P "$(nproc)" -I{} "$tool" --quiet {} -- -x c++ -std=c++11 -Wall -Wextra -Isrc -Isim
}

check_docs() {
  local missing
  python3 tools/check_docs.py
  # Doxygen gives no warning for a file without a file comment.
  missing=$(list_files 'src/*.h' 'src/*.cpp' | xargs -r grep -L '@file' || true)
  if [[ -n "$missing" ]]; then
    printf 'These files need an @file comment:\n%s\n' "$missing" >&2
    return 1
  fi
  mkdir -p build/docs
  doxygen Doxyfile
}

if [[ $# -eq 0 ]]; then
  set -- format version headers tidy docs
fi
for check in "$@"; do
  echo "== $check"
  "check_$check"
done
echo "All checks passed."
