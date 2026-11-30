<p align="center">
  <img src="packaging/icon.png" width="112" alt="esp32c5-spectrum-tab5 logo: a spectrum peak over waterfall rows">
</p>

<h1 align="center">esp32c5-spectrum-tab5</h1>

<p align="center">
  <b>Your Wi-Fi spectrum analyser, on a 5-inch touchscreen: the M5Stack Tab5.</b><br>
  Plug an ESP32-C5 board into the USB-A port. 2.4 and 5 GHz, live trace, waterfall, density, every band at once, and a channel scorecard you can touch.
</p>

<p align="center">
  <a href="https://jamesjulier.github.io/esp32c5-spectrum/#firmware"><b>Flash an ESP32-C5 board</b></a> ·
  <a href="https://github.com/jamesjulier/esp32c5-spectrum"><b>Main esp32c5-spectrum repo</b></a> ·
  <a href="https://github.com/jamesjulier/esp32c5-spectrum-cardputer"><b>CardputerZero app</b></a> ·
  <a href="#how-to-use-it">How to use it</a> ·
  <a href="#touch-controls">Touch controls</a>
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/licence-GPL--3.0-blue" alt="Licence: GPL-3.0"></a>
  <img src="https://img.shields.io/badge/device-M5Stack%20Tab5%20(ESP32--P4)-orange" alt="M5Stack Tab5 (ESP32-P4)">
  <img src="https://img.shields.io/badge/radio-ESP32--C5%20(2.4%20%26%205%20GHz)-informational" alt="ESP32-C5 2.4 and 5 GHz">
  <img src="https://img.shields.io/badge/radio-receive%20only-success" alt="Receive only">
</p>

<p align="center">
  <img src="docs/images/tab5-24ghz.jpg" width="880" alt="An M5Stack Tab5 with a LilyGO T-Dongle-C5 plugged into its USB-A port, showing a live 2.4 GHz spectrum, waterfall, band overview and channel scorecard">
</p>

<p align="center">
  <img src="docs/images/tab5-5ghz.jpg" width="440" alt="An M5Stack Tab5 with a LilyGO T-Dongle-C5, showing 5 GHz channels 36 to 64 with 20 MHz channel blocks and the channel scorecard">
  <img src="docs/images/tab5-5ghz-zoom.jpg" width="440" alt="An M5Stack Tab5 with a LilyGO T-Dongle-C5, zoomed in on 5 GHz channel 52">
</p>

<p align="center"><sub>Photos of the real device on a studio backdrop. The screens are as photographed, only straightened.</sub></p>

## What is it?

Your Wi-Fi scanner tells you which networks are around. It doesn't tell you about the microwave
in the kitchen, the video sender in the corner, or the cheap camera hammering channel 6. This does.

It is the native **M5Stack Tab5** companion app for
[**esp32c5-spectrum**](https://github.com/jamesjulier/esp32c5-spectrum), and the big-screen sibling
of [**esp32c5-spectrum-cardputer**](https://github.com/jamesjulier/esp32c5-spectrum-cardputer). Plug
an ESP32-C5 dev board (or a tiny USB stick like the **LilyGO T-Dongle-C5**) into the Tab5's USB-A
port and you get a 2.4 GHz and 5 GHz RF spectrum analyser with a 1280 × 720 touchscreen.

It shows **all** the radio energy across 2.4 and 5 GHz, Wi-Fi or not, with the Wi-Fi channels
marked over it, so you can see what's actually sharing the air with your network.

The clever bit isn't mine: [ESP-SDR](https://github.com/ESPARGOS/esp-sdr) by Florian Euchner
(ESPARGOS) worked out how to read raw IQ / FFT samples from the ESP32-C5's own dual-band Wi-Fi 6
receiver. I gave it a screen, buttons, a browser app, a CardputerZero app, and now this.

## What you're looking at

- **The trace** is the level right now: red at the noise floor, green on strong signals (+36 dB).
  Wi-Fi shows up as a hump about 20 MHz wide. A narrow spike is usually something that isn't Wi-Fi
  (Bluetooth, Zigbee, wireless mice or video senders).
- **The grey line** is peak hold, the highest level seen so far.
- **The shaded blocks** are the Wi-Fi channels, so you can read a hump against the channel it sits in.
  On 2.4 GHz channels 1, 6 and 11 are shaded and the rest are thin brackets; on 5 GHz pick 20, 40,
  80 or 160 MHz to see the bonded groups access points are actually planned in.
- **The waterfall** is history, newest at the top: the last 2 minutes, or the last 10 minutes.
  Solid colour is something that never stops, flecks are bursts of traffic.
- **The strip along the top** is every band at once, from the most recent sweep of each. The app
  measures one slice of another band after every sweep of yours, so the whole strip refreshes about
  every 5 seconds. Tap a band to open it.
- **The panel on the right** is the channel scorecard: the quietest channel, and how much of the time
  each channel is busy (above +6 dB). On 2.4 GHz only 1, 6 and 11 count for "quietest".

| **Zoomed** on one channel (5 GHz ch 52, 80 MHz blocks) | **Density**: how often each level turns up |
|---|---|
| <img src="screenshots/zoom-5ghz.png" width="420" alt="Zoomed on 5 GHz channel 52 with 80 MHz channel blocks"> | <img src="screenshots/density.png" width="420" alt="Density view under the trace"> |

| **Last 10 minutes** of history | **Waiting** for a board |
|---|---|
| <img src="screenshots/history-10min.png" width="420" alt="Ten-minute waterfall with its time scale"> | <img src="screenshots/waiting.png" width="420" alt="The plug-in screen with a Try the demo button"> |

Levels are in **dB above the noise floor**, not dBm. The receiver's gain isn't calibrated, so the
numbers are good for comparing signals, not for measuring exactly how strong they are.

## How to use it

### 1. Put the firmware on an ESP32-C5 board (once)

1. Open **https://jamesjulier.github.io/esp32c5-spectrum/#firmware** in Chrome or Edge on your
   computer.
2. Pick your board (**Waveshare ESP32-C5-LCD-1.47**, **Waveshare ESP32-C5-Touch-LCD-2.8**,
   **LilyGO T-Dongle-C5**, or **Seeed XIAO ESP32-C5**), plug it in and click **Flash**. Half a
   minute later it's done.

### 2. Install the app on your Tab5

Download `esp32c5-spectrum-tab5.bin` from the releases page. Early Tab5 units have ESP32-P4 chip
revision v1.x and need the plain build; later units with v3.x silicon need the `-p4v3` build (see
[Worth knowing](#worth-knowing)).

- **With [M5Launcher](https://github.com/bmorcelli/Launcher)** (keeps your launcher): copy
  `esp32c5-spectrum-tab5.bin` to the SD card, put it in the Tab5, and install it from the launcher's
  SD menu.
- **With esptool** (replaces whatever is on the Tab5, launcher included): connect the Tab5's USB-C
  port to your computer and write the full image from address 0:
  ```bash
  esptool.py --chip esp32p4 -p /dev/cu.usbmodemXXXX write_flash 0x0 esp32c5-spectrum-tab5-full.bin
  ```

### 3. Plug the board into the USB-A port

1. Start the app. It says **Plug in an ESP32-C5** until it finds one.
2. Plug your ESP32-C5 board into the Tab5's USB-A port (directly with a LilyGO T-Dongle-C5, or with a
   USB-A to USB-C cable). The Tab5 powers it, asks it who it is (`ID?`) and starts sweeping within a
   few seconds. If your board has its own screen, it says **PHONE CONNECTED** while the Tab5 has the
   radio.
3. Unplug it any time: the app notices at once and waits for the next one.

No board handy? Tap **Try the demo** on the plug-in screen.

## Touch controls

| Touch | What it does |
|---|---|
| Tap a band in the strip at the top | Open that band: **2.4 GHz**, **5 GHz ch 36–64**, **ch 100–144** or **ch 149–165** |
| Tap or drag on the trace | Frequency marker: MHz, nearest Wi-Fi channel and dB above the floor, in the header. Tap the marker again to remove it |
| Pinch on the trace or waterfall | Zoom in or out around your fingers |
| Drag on the waterfall (zoomed) | Pan along the band |
| Tap a channel number under the plot, or a row in the scorecard | Zoom to that channel (its 20 MHz and a little either side). Tap it again to zoom out |
| Double tap the plot, or **Full band** | Back to the whole band |
| **Last 2 min** / **Last 10 min** / **Density** | What the lower pane shows |
| **Channels** | Wi-Fi channel blocks on or off |
| **20** / **40** / **80** / **160** (5 GHz) | Channel width the blocks are drawn at |
| **Peak** | Peak hold on or off |
| **Pause** | Freeze the screen; **Resume** carries on |
| **Clear** | Clear the history and peak hold |

Zoom stops at 3 pixels per FFT bin (78 kHz): closer than that there is nothing more to see, and the
app will not draw detail that was never measured.

## Supported ESP32-C5 boards

| Board | Form factor | Notes with the Tab5 |
|---|---|---|
| **LilyGO T-Dongle-C5** | USB-A stick | Plugs straight into the Tab5's USB-A port with no cable. Tested |
| **Seeed XIAO ESP32-C5** | Thumb-sized USB-C | Needs a short USB-A to USB-C cable or adapter |
| **Waveshare ESP32-C5-LCD-1.47** | USB-A / USB-C | Works standalone on its own screen, or hands over the radio when plugged in |
| **Waveshare ESP32-C5-Touch-LCD-2.8** | USB-C | Full standalone touch analyser that also works as a USB radio for the Tab5 |

Any of them running the esp32c5-spectrum firmware works the same way: the Tab5 talks to the C5's
built-in USB serial port. Only the T-Dongle-C5 has been tried on a Tab5 so far.

## Worth knowing

- **It only listens.** Nothing is transmitted once it's running, though the ESP32-C5 radio chip may
  make a tiny internal calibration blip as it powers up. The Tab5's own Wi-Fi is never used.
- **Levels are relative (`dB above the noise floor`, never `dBm`).** ESP-SDR's gain is not
  calibrated, and each 32 MHz slice is measured against its own smoothed 15th-percentile noise floor.
  Where a busy channel straddles two slices you can sometimes see a small step at the seam; the
  CardputerZero app shows the same.
- **Every FFT bin is kept.** The app stores the current band at the receiver's full resolution
  (78 kHz bins) and the last 10 minutes of waterfall, so zooming and panning never need a new sweep.
- **Sweep speed.** On the T-Dongle-C5 the 2.4 GHz band sweeps about 3 to 4.5 times a second,
  5 GHz ch 100–144 about twice a second, including the overview slice after each sweep.
- **Two ESP32-P4 chip revisions.** Tab5 units have shipped with ESP32-P4 v1.x and v3.x silicon, and
  a build for one does not start on the other. The boot log says which you have
  (`chip revision: v1.3`). The v1.x build is the tested one.
- **Runs from a launcher too.** If a launcher app sits in the Tab5's factory partition and installs
  this app into an OTA slot, a **Quit** button appears top right. It asks first ("Quit Spectrum?",
  since the waterfall history is cleared), then goes back to the launcher. Flashed on its own, there
  is no button. The app reads the partition table at run time, so it does not mind
  which slot it is in.
- **Built with** ESP-IDF 5.5, [MooncakeUI](https://github.com/Forairaaaaa/mooncake-ui) for the
  interface, and [M5GFX](https://github.com/m5stack/M5GFX) for the screen and touch.

## Build it yourself

```bash
# ESP-IDF 5.5 in your shell (source export.sh), then:
./build.sh                          # ESP32-P4 v1.x (early Tab5 units)
REV=v3 ./build.sh                   # ESP32-P4 v3.x
./build.sh /dev/cu.usbmodemXXXX     # build and flash the Tab5 on that port
./make-release.sh                   # release/esp32c5-spectrum-tab5.bin, -full.bin and SHA256SUMS
```

The Tab5's USB-C port also carries a small console. `tools/shot.py` uses it to take screenshots
(`python3 tools/shot.py /dev/cu.usbmodemXXXX out.png`), which is how the pictures above were made.
Opening that port on a Mac restarts the Tab5, so the script waits for it to come back first.

## Credits

<img src="https://github.com/jamesjulier.png?size=128" width="64" align="left" alt="JJ">

Made by **[JJ](https://github.com/jamesjulier)** (James Julier, [LinkedIn](https://www.linkedin.com/in/james-alexander-julier-2137844/)). Issues, ideas and photos of it
finding something odd in your house are all welcome.
<br clear="left">

- **[ESP-SDR](https://github.com/ESPARGOS/esp-sdr) by Florian Euchner (ESPARGOS)** does the hard
  part, the radio. The firmware and browser app live at
  [jamesjulier/esp32c5-spectrum](https://github.com/jamesjulier/esp32c5-spectrum), and the exact
  ESP-SDR base is kept at [jamesjulier/esp-sdr](https://github.com/jamesjulier/esp-sdr/tree/esp32c5-spectrum-base).
- **[MooncakeUI](https://github.com/Forairaaaaa/mooncake-ui)** by Forairaaaaa for the interface, and
  its Tab5 display host.
- **M5Stack** for the Tab5 and [M5GFX](https://github.com/m5stack/M5GFX), built on
  [LovyanGFX](https://github.com/lovyan03/LovyanGFX) by lovyan03.
- **[Inter](https://github.com/rsms/inter)**, the font on the screen ([FONTS-LICENCE.md](FONTS-LICENCE.md)).

Everything else that ships in the image, and its licence: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

## Keywords & Topics

`m5stack` · `tab5` · `m5stack-tab5` · `esp32-p4` · `esp32p4` · `esp32-c5` · `esp32c5` · `spectrum-analyser` · `spectrum-analyzer` · `wifi-analyzer` · `wifi-6` · `2.4ghz` · `5ghz` · `rf` · `sdr` · `esp-sdr` · `waterfall` · `chanalyzer` · `esp-idf` · `usb-host` · `mooncake-ui`

## Licence

Copyright © 2026 James Julier. Licensed under **GPL-3.0** ([LICENSE](LICENSE)), the same as ESP-SDR.
The font tables in `main/fonts/` are licensed under the SIL Open Font License 1.1 ([FONTS-LICENCE.md](FONTS-LICENCE.md)).
MooncakeUI in `components/mooncake-ui/` is MIT ([its LICENSE](components/mooncake-ui/LICENSE)).

Found a security problem? Please see [SECURITY.md](SECURITY.md).
