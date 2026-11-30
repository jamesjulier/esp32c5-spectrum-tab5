# CLAUDE.md

Notes for Claude Code (and anyone else) working in this repository. What the project is and how
to use it: [README.md](README.md). How it works: [docs/technical.md](docs/technical.md).

## What is here

- `main/`: the app. `radio.cc` (USB host, CDC-ACM, ESP-SDR protocol), `spectrum.cc` (the model:
  bins, waterfall, density, scorecard, overview), `ui.cc` (screen and touch), `console.cc`
  (USB-C console: screenshots and test commands), `tab5_display.h` (MooncakeUI's Tab5 host, MIT).
- `components/mooncake-ui/`: a pinned, unchanged copy of MooncakeUI (MIT). See its `VENDORED.md`.
- `tools/`: `shot.py` (screenshots over the console), `make_fonts.sh` (bakes `main/fonts/`).

## Rules

- **Levels are dB above the noise floor, never dBm.** ESP-SDR's gain is not calibrated.
- **Receive only.** Never send the C5 a command that transmits, and never use the Tab5's Wi-Fi.
- **Never draw detail that was not measured.** Zoom stops at 3 px per FFT bin; every pixel is the
  strongest bin under it, never an interpolation.
- **Keep DTR and RTS low on the C5.** On its USB Serial/JTAG they reset the chip.
- **Settings come only from `sdkconfig.defaults*`.** `build.sh` deletes the cached sdkconfig when
  they change. Both ESP32-P4 revisions have their own file.
- **Do not edit `components/mooncake-ui/`.** Copy a newer upstream over it and record the commit.
- **Credit ESP-SDR** (Florian Euchner, ESPARGOS, GPL-3.0) in the README as the siblings do, and
  list anything new that ships in the image in `THIRD-PARTY-NOTICES.md`.
- British English in text. Commits use conventional prefixes (`feat:`, `fix:`, `docs:`, `build:`).

## Commands

```sh
./build.sh [/dev/cu.usbmodemXXXX]       # build (and flash); REV=v3 for ESP32-P4 v3.x
./make-release.sh                       # release/ images and SHA256SUMS
python3 tools/shot.py <port> out.png [command ...]   # screenshot (restarts the Tab5 on a Mac)
```

Console commands (`main/console.h`): `shot`, `shot2`, `band N`, `pane N`, `width MHz`, `zoom CH`,
`pinch a b c d`, `tap x y`, `demo on|off`, `usb on|off`, `stats`. Verify every screen change with a
screenshot: dark colours look different on the real panel, so also look at the device.
