# Contributing

## Set up

You need Linux, macOS or WSL with:

- [PlatformIO](https://platformio.org/install/cli) 6.2
- a C++ compiler and the mbedTLS headers (`libmbedtls-dev` on Ubuntu)
- clang-format 18, clang-tidy 18 and Doxygen 1.9.8, for the code checks

Ubuntu 24.04 has the right versions of these tools.

## Check your change

```sh
pio test -e native -e native17 -e native_asan   # unit tests
setarch -R pio test -e native_tsan              # mistakes between tasks (Linux only)
pio run -e esp32c3-core3                        # build an example for one board
tools/check.sh                                  # format, headers, clang-tidy and docs
```

GitHub Actions runs the same checks on every push, and builds every example for every board.

## Test on a real board

Connect one board with a USB cable and run the line for its chip:

```sh
pio test -e esp32-core3 -vv
pio test -e esp32s3-core3 -vv
pio test -e esp32c3-core3 -vv
```

This replaces the program on the board. It takes a few minutes. The lines that start with `MEASURED` show how long the network key takes at each processor speed, how long encryption takes, and the free memory before and after 100 starts.

Some boards have no USB chip, and use the USB port of the ESP32 itself. If you see no output, add this before the command:

```sh
PLATFORMIO_BUILD_FLAGS="-DARDUINO_USB_MODE=1 -DARDUINO_USB_CDC_ON_BOOT=1"
```

To test a network of two or more boards, see [tools/bench](tools/bench/README.md).

## Code rules

- Board code must compile as C++11.
- Code in `src/nowtree/internal` must also compile on a computer. Do not include Arduino, ESP-IDF or FreeRTOS headers there. That code goes in `src/nowtree/platform`.
- Everything is in `namespace nowtree`. Macros start with `NOWTREE_`.
- Do not use exceptions or `abort`. Return an error instead.
- A compiler warning in our code is an error.
- Every file, class, function, parameter and enum value needs a Doxygen comment, also in internal code. Use short sentences and common words.

## Folders

| Folder | What is in it |
|---|---|
| `src/NowTree.h` | The only file that users include |
| `src/nowtree` | Public interface |
| `src/nowtree/internal` | Core logic, without hardware |
| `src/nowtree/platform` | ESP32 code, and the mbedTLS code that also runs on a computer |
| `examples` | Example sketches |
| `test` | Unit tests, one folder for each test program |
| `sim` | Network simulator |
| `tools` | Development tools |
