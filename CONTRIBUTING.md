# Contributing

Thank you for your help. NowTree is in early development, so tests on real boards help the most.

- **Found a bug, or have an idea?** Open an [issue](https://github.com/david48483/NowTree/issues/new/choose). For a
  larger change, ask there before you write the code.
- **Found a security problem?** Do not open an issue. Follow [SECURITY.md](SECURITY.md).
- **Want to know how the code is built?** Read [ARCHITECTURE.md](docs/ARCHITECTURE.md).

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
tools/check.sh                                  # format, versions, headers, clang-tidy and docs
python3 tools/check_package.py                  # the files in the package that users install
```

GitHub Actions runs the same checks on every push, and builds every example for every board. It also runs the [scenarios](docs/SCENARIOS.md), which take some minutes:

```sh
pio test -e native_scenarios
```

If you have ESP-IDF, or its Docker image `espressif/idf`, you can also build without Arduino. The tests run in QEMU, without a board:

```sh
tools/idf.sh build esp32
tools/idf.sh test esp32
```

`tools/check.sh docs` also makes web pages from the comments in the code, in `build/docs/html`.

## Send a change

1. Make one pull request for one topic.
2. Add a test that fails without your change.
3. Update the pages in `docs`, if the change makes them wrong. A new setting belongs in [CONFIGURATION.md](docs/CONFIGURATION.md), and a change on the air in [PROTOCOL.md](docs/PROTOCOL.md).
4. Add a line under **Unreleased** in the [changelog](CHANGELOG.md), if users can notice the change.
5. Tell which boards you used, or that you used none. Do not write that something works on a board if nobody tried it.

Never put passwords, keys or your own `secrets.h` in a commit.

A new dependency needs a good reason. Ask in an issue first.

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

## Text rules

Comments, error messages and pages use simple English, because many readers learned it as a second language.

- Short sentences, one idea in each, and common words.
- One name for one thing: node, root, leader, parent, child, round, island, group, network.
- A unit in each name: `timeoutMs`, `powerDbm`, `sizeBytes`.
- An error message tells what is wrong and what to do.
- A comment tells why, and not what the line does.
- A number from a formula or from the simulator says so. It is not a measurement.

`tools/check_docs.py` compiles the programs in the pages, looks for broken links, and checks that every setting is in CONFIGURATION.md.

`docs/COST.md` is made by `tools/airtime.py`. Change the tool, and not the page.

## Versions

The library uses [semantic versions](https://semver.org). Before 1.0.0, a new minor version can change the public interface.

The radio protocol has its own number. [PROTOCOL.md](docs/PROTOCOL.md#versions) tells when it changes.

## Folders

| Folder | What is in it |
|---|---|
| `src/NowTree.h` | The only file that users include |
| `src/nowtree` | Public interface |
| `src/nowtree/internal` | Core logic, without hardware |
| `src/nowtree/platform` | ESP32 code, and the mbedTLS code that also runs on a computer |
| `examples` | Example sketches for Arduino |
| `esp-idf` | Example projects for ESP-IDF without Arduino |
| `test` | Unit tests, one folder for each test program |
| `sim` | Network simulator |
| `tools` | Development tools |
| `docs` | Pages for users and for contributors |
