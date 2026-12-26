# Patraque

An OBD-II dash for the M5Stack CardputerZero and a Classic Bluetooth ELM327.
So far it pairs, connects, and has a console that only reads. Gauges come
next. Not yet tried on a board, or in a car.

![Home](screenshots/home.png) ![Adapters](screenshots/adapters.png) ![PIN](screenshots/pin.png) ![Console](screenshots/console.png)

*Pictures from the PC build, with a pretend adapter; network, battery and values are made up.*

The header has the network, the time and the CardputerZero's own battery, as
the launcher's does. *OBD* there is grey with no adapter, amber with an adapter
and no answer from the car, and green when the car answers.

## Pairing

*Adapter*, *Search*, then Enter on yours. Those named as ELM327s usually are
have a tick and come first; one that gives no name is shown by its address.
The PIN is mostly 1234 or 0000: Tab goes through them, or type another. The
adapter is remembered, and tried every ten seconds while it is not there.
Most adapters take one connection, so disconnect a phone from it first.

Home then shows what works, in order: Bluetooth, the ELM327 and its voltage,
the car. An adapter with a silent car usually means that the car is not on.

BLE adapters are not supported.

## Console

Hex, as `010C`, or an AT command. Fn and up or down is what was typed before,
Fn and left or right scrolls.

It sends only what is on a list: OBD services 01, 02, 03, 05, 06, 07, 09, 0A,
19, 21 and 22, and AT commands that set up the adapter. So it cannot clear
codes (04), or control or write anything. The list is in `src/obd/elm.cpp`.

All that is sent and answered is in `~/patraque/<date>-<time>.log`. If you ask
for the VIN (`0902`), it is in there too: look before you share one.

*Try the 2016 Prius reads* asks a few standard values, then the
hybrid battery's from the hybrid control ECU, header 7D2, which answers at 7DA.
Do it parked, in Ready.

| | |
| --- | --- |
| `221F5B` | charge, in %: A x 100 / 255 |
| `221F9A` | volts and amps |
| `22106C` | the highest and lowest charge |
| `221814`, `221802` | temperatures, fan |

These are from [OBDb](https://github.com/OBDb/Toyota-Prius) (CC BY-SA 4.0), which
has a 2016 Prius answering each. Its reading of the amps does not fit that
year's answers, so ours is another, and has a ? until a car has shown it right.

## Build

    sudo apt install cmake ninja-build g++ pkg-config libsdl2-dev libfreetype-dev \
        libpng-dev zlib1g-dev libsystemd-dev dbus
    cmake -S . -B build/pc -G Ninja
    cmake --build build/pc
    ctest --test-dir build/pc --output-on-failure

`build/pc/patraque` is the app in a window. `-DPATRAQUE_SANITIZE=ON` is ASan and
UBSan, `-DPATRAQUE_TSAN=ON` ThreadSanitizer. `PATRAQUE_LOG=1` logs Bluetooth.

The `.deb` is made by GitHub (`.github/workflows/deb.yml`): each push to main
has one as the run's artifact, and a `v*` tag puts it in a release. On the board:

    sudo apt install ./patraque-obd-dash_*_arm64.deb

## What is whose

- `src/obd`: the ELM327, with nothing of the board's in it.
- `src/platform/bluetooth`: from defeatist-music-player, for a serial port.
  `src/ui/fonts`, `src/ui/style.h`: its as well.
- `src/config`, `cmake/toolchains`, and `device_status`, `linux_input` and
  `screenshot_service` in `src/platform`, and `src/ui/store_assets`: M5Stack's, MIT (`LICENSE.template`), by way of the same.
- LVGL, MIT, is fetched when building.
