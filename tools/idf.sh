#!/usr/bin/env bash
# Builds the library with ESP-IDF, without Arduino and PlatformIO. CI runs the same script.
#
#   tools/idf.sh build esp32 esp32c3   build the examples in esp-idf for these chips
#   tools/idf.sh test esp32 esp32c3    run test/esp_idf in QEMU, without a board
#   tools/idf.sh arduino esp32         build basic_root with Arduino as a component
#   tools/idf.sh package               check the files that go to the registry
#
# Run it in a terminal where ESP-IDF works. "test" needs QEMU for ESP32.
# It copies the files to build/idf/nowtree, because ESP-IDF needs this name.
set -euo pipefail
cd "$(dirname "$0")/.."

readonly WORK="$PWD/build/idf/nowtree"
readonly TEST_SECONDS=180

copy_files() {
  mkdir -p "$WORK"
  tar -c src docs esp-idf test/esp_idf CMakeLists.txt idf_component.yml README.md LICENSE |
    tar -x -C "$WORK"
}

# Builds one project for one chip. More arguments go to idf.py.
build_project() {
  local folder=$1 chip=$2
  shift 2
  echo "== $folder for $chip"
  (cd "$WORK/$folder" && rm -rf "build/$chip" &&
    idf.py -B "build/$chip" -D SDKCONFIG="build/$chip/sdkconfig" -D IDF_TARGET="$chip" "$@" build)
}

build_examples() {
  local chip example
  for chip in "$@"; do
    for example in basic_node basic_root; do
      build_project "esp-idf/$example" "$chip"
    done
  done
}

run_tests() {
  local chip emulator output
  for chip in "$@"; do
    build_project test/esp_idf "$chip" -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.qemu"
    case "$chip" in
      esp32c3) emulator=qemu-system-riscv32 ;;
      *) emulator=qemu-system-xtensa ;;
    esac
    output="$WORK/test/esp_idf/build/$chip/output.txt"
    (
      cd "$WORK/test/esp_idf/build/$chip"
      python -m esptool --chip "$chip" merge_bin --fill-flash-size 4MB -o flash.bin @flash_args
      : > output.txt
      timeout "$TEST_SECONDS" "$emulator" -M "$chip" -nographic -no-reboot -monitor none \
        -drive file=flash.bin,if=mtd,format=raw -serial file:output.txt < /dev/null &
      while kill -0 $! 2> /dev/null && ! grep -q "Tests .* Failures" output.txt; do
        sleep 1
      done
      kill $! 2> /dev/null || true
    )
    cat "$output"
    grep -q " 0 Failures" "$output" || { echo "The tests failed on $chip." >&2; return 1; }
  done
}

# Arduino then manages the Wi-Fi, so the library must use ArduinoWifi.cpp.
build_with_arduino() {
  local chip project="$WORK/esp-idf/basic_root"
  printf '  espressif/arduino-esp32: "^3.3.0"\n' >> "$project/main/idf_component.yml"
  printf '%s\n' CONFIG_FREERTOS_HZ=1000 CONFIG_AUTOSTART_ARDUINO=n \
    CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y \
    > "$project/sdkconfig.defaults"
  for chip in "$@"; do
    build_project esp-idf/basic_root "$chip"
    # Only with ARDUINO, the compiler sees the include of WiFi.h.
    if ! python - "$project/build/$chip/compile_commands.json" << 'EOF'; then
import json, sys
commands = [entry["command"] for entry in json.load(open(sys.argv[1]))
            if entry["file"].endswith("/ArduinoWifi.cpp")]
sys.exit(0 if len(commands) == 1 and "-DARDUINO=" in commands[0] else 1)
EOF
      echo "The library did not use Arduino on $chip." >&2
      return 1
    fi
  done
}

# The registry gets only what a user needs, and never a folder like .git.
check_package() {
  local folder="$PWD/build/idf/package" wrong
  rm -rf "$folder"
  compote component pack --name nowtree --dest-dir "$folder"
  wrong=$(tar -tzf "$folder"/nowtree_*[0-9].tgz | sed 's/^\.\///' | grep -v '/$' | sort |
    comm -3 - <(git -c safe.directory="$PWD" ls-files src docs esp-idf CMakeLists.txt \
      idf_component.yml README.md CHANGELOG.md CONTRIBUTING.md SECURITY.md LICENSE | sort))
  if [[ -n "$wrong" ]]; then
    printf 'Wrong files in the package on the left, missing ones on the right:\n%s\n' "$wrong" >&2
    return 1
  fi
  if [[ $(tar -tzf "$folder"/nowtree_*_examples.tgz | grep -c '/main/main.cpp$') -ne 2 ]]; then
    echo "The package of the examples is not complete." >&2
    return 1
  fi
  echo "The package is fine."
}

command=${1:-}
if [[ "$command" == package ]]; then
  check_package
  exit
fi
[[ $# -ge 2 ]] || { sed -n '2,10s/^# \{0,1\}//p' "$0"; exit 1; }
shift
rm -rf "$WORK/esp-idf"
copy_files
case "$command" in
  build) build_examples "$@" ;;
  test) run_tests "$@" ;;
  arduino) build_with_arduino "$@" ;;
  *) echo "Unknown command: $command" >&2; exit 1 ;;
esac
