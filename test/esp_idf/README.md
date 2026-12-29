# Tests with ESP-IDF, without Arduino

This program checks the encryption, the flash memory, and a root with a node that talk over a radio made of memory. On a real board it also starts and stops the Wi-Fi 100 times.

The folder of the repository must have the name `nowtree`. You need [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/get-started/) 5.3 or newer.

On a real board. This replaces its program:

```sh
idf.py set-target esp32
idf.py flash monitor
```

In QEMU, without a board:

```sh
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.qemu" set-target esp32
idf.py qemu monitor
```

The last line tells the number of failures.
