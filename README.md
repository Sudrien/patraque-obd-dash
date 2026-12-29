# Patraque

An OBD-II dash for the M5Stack CardputerZero and a Classic Bluetooth ELM327.
It shows the hybrid battery of a 2016 Prius and the engine's values, reads trouble codes, and has a
console; it only reads. Not yet tried on a board, or in a car.

![Battery](screenshots/battery.png) ![Engine](screenshots/engine.png) ![Codes](screenshots/codes.png) ![Scan](screenshots/scan.png) ![Console](screenshots/console.png) ![Adapters](screenshots/adapters.png) ![PIN](screenshots/pin.png)

*Pictures from the PC build, with a pretend adapter; network, battery and values are made up.*

The header has the network, the time and the CardputerZero's own battery, as
the launcher's does. *OBD* there is grey with no adapter, amber with an adapter
and no answer from the car, and green when the car answers.

## Keys

| Key | |
| --- | --- |
| 4 5 6 7 8 | the page whose word is over it: battery, engine, codes, scan, console; and in the second row adapter |
| 3, 9 | the row of words before, and the next. A mark at that edge says that there is one |
| F X Z C, or Fn and an arrow | up, down, left, right: those that do something are shown after the title, in the red they are printed in |
| Enter | open, choose |
| Esc | out of an adapter, and from other pages to the battery; held, exit |
| R | on adapter: check the adapter and the car again |

As in [Defeatist](https://github.com/Sudrien/defeatist-music-player). In the console
and a PIN, letters and digits are typed; but no command begins with 3 to 9, so
with nothing typed yet those still change the page.

## Pairing

*Adapter* (9, 4; with none remembered it is the first page), *Search*, then Enter on yours. Those named as ELM327s usually are
have a tick and come first; one that gives no name is shown by its address.
The PIN is mostly 1234 or 0000: Tab goes through them, or type another. The
adapter is remembered, and tried every ten seconds while it is not there.
Most adapters take one connection, so disconnect a phone from it first.

The same page then shows what works, in order: Bluetooth, the ELM327 and its
voltage, the car; Enter on either of those two checks them again. An adapter with a silent car usually means that the car is not on.

BLE adapters are not supported.

## Hybrid battery

Charge, volts and amps, and a bar for each block (NiMH) or cell (lithium): which
a 2016 Prius has depends on its trim, and the one that answers is shown. The bars
do not begin at 0, so small differences are seen; the lowest is amber, as one
always is. It tells more under load than standing still. The resistance is the
car's own number, without a unit. What has a ? is not certain, and whether the
amps are above 0 when charging is not known yet.

It asks for as long as the page is open, all in the log.

## Engine

Standard OBD's values, so of other cars too: turns, speed, coolant, load, throttle,
air flow, timing, fuel trims, the temperatures of the air going in, outside, the
catalyst and the oil, fuel level, and the time since the start. The car says which
of them it has, and only those are asked; the others are *not given*. Turns, speed
and load are asked each time, and two of the others in turn. In a hybrid 0 rpm is
an engine that is off, as it often is.

## Trouble codes

Stored, pending and permanent codes that have to do with emissions, of those
computers that answer standard OBD (`03`, `07`, `0A`), and the hybrid system's own
(`1903` at 7D2). *No answer* is not *none*. It does not clear them.

*Scan* asks nine computers of a 2016 Prius, one after the other: engine 700,
transmission 701, hybrid 7D2, brakes 7B0, steering 7A1, airbags 780, instruments
7C0, air conditioning 7C4 and driving support 791. **Do it parked.** It asks for
the speed before each. Someone who moves in the car can make it say 1 km/h, so
that counts as still. At 2 or more it waits, and stops if three in a row, a second
apart, say so. *Will not say* is a computer
that is there and refuses both ways of asking (`19020D` and `13`).

The camera, the radar, the doors and the tires are behind 750, which needs a way
of addressing that many cheap adapters do not have, and are not asked. So a scan
with no codes is not a car with none; the warning lights count for more.

It does not search for computers, and should not be made to: after [another
project](https://github.com/Mohmand122/PriusMonitor) sent requests to every
address, its Prius lit the brake, ABS and oil pressure warnings. The addresses are
OBDb's and [opendbc](https://github.com/commaai/opendbc)'s; that the brakes answer
`13` is from that project's 2014 car.

## Console

Hex, as `010C`, or an AT command. Fn and up or down is what was typed before,
Fn and left or right scrolls.

It sends only what is on a list: OBD services 01, 02, 03, 05, 06, 07, 09, 0A,
13, 19, 21 and 22, and AT commands that set up the adapter. So it cannot clear
codes (04), or control or write anything. The list is in `src/obd/elm.cpp`.

All that is sent and answered is in `~/patraque/<date>-<time>.log`. If you ask
for the VIN (`0902`), it is in there too: look before you share one.

Tab asks a few standard values, then the
hybrid battery's from the hybrid control ECU, header 7D2, which answers at 7DA.
Do it parked, in Ready.

| | |
| --- | --- |
| `221F5B` | charge, in %: A x 100 / 255 |
| `221F9A` | volts and amps |
| `22106C` | the highest and lowest charge |
| `221814`, `221802` | temperatures, fan |
| `221809` or `221816` | volts of each block, or cell |
| `22181B`, `22180D` | resistance of each, spread of charge |
| `221807`, `221002` | limits, probably; 12 V battery |

These are from [OBDb](https://github.com/OBDb/Toyota-Prius) (CC BY-SA 4.0), which
has a 2016 Prius answering the first five and `221002`. The others are asked by the
Dr. Prius app of this generation. OBDb's reading of the amps does not fit that
year's answers, so ours is
another, and Dr. Prius has the same.

## Build

    sudo apt install cmake ninja-build g++ pkg-config libsdl2-dev libfreetype-dev \
        libpng-dev zlib1g-dev libsystemd-dev dbus
    cmake -S . -B build/pc -G Ninja
    cmake --build build/pc
    ctest --test-dir build/pc --output-on-failure

`build/pc/patraque` is the app in a window. `-DPATRAQUE_SANITIZE=ON` is ASan and
UBSan, `-DPATRAQUE_TSAN=ON` ThreadSanitizer. `PATRAQUE_LOG=1` logs Bluetooth.

The `.deb` is made by GitHub (`.github/workflows/deb.yml`) for a `v*` tag, as
`v0.1.0` or `v0.1.0-pre1`, and put in that tag's release. On the board:

    sudo apt install ./patraque-obd-dash_*_arm64.deb

To put it in the [CardputerZero's store](https://cardputer.cc), with `czdev` of
[AppBuilder](https://github.com/m5stack/CardputerZero-AppBuilder), from this
folder, where `app-builder.json` has the store's page:

    czdev login
    czdev publish --deb <the .deb of a release>
    czdev publish --meta-only       # later, the page alone

`czdev` pushes with git over SSH, so GitHub needs a key of yours. The first
time, the store asks for a video of the app on a device, in the pull request.

## What is whose

- `src/obd`: the ELM327, with nothing of the board's in it.
- `src/platform/bluetooth`: from defeatist-music-player, for a serial port.
  `src/ui/arrow`, `src/ui/fonts`, `src/ui/style.h`: its as well.
- `src/config`, `cmake/toolchains`, and `device_status`, `linux_input` and
  `screenshot_service` in `src/platform`, and `src/ui/store_assets`: M5Stack's, MIT (`LICENSE.template`), by way of the same.
- LVGL, MIT, is fetched when building.
