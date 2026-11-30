# How it works

## The pieces

```
ESP32-C5 board ──USB (CDC-ACM)──▶ radio task ──▶ model (spectrum.cc) ──▶ UI task ──▶ Tab5 screen
  ESP-SDR firmware                 radio.cc        under one mutex          ui.cc      MooncakeUI + M5GFX
```

- **USB host.** `M5GFX` initialisation switches on the Tab5's USB-A 5 V supply. The app installs the
  ESP-IDF USB host stack and Espressif's CDC-ACM driver, opens the first CDC-ACM device it finds,
  sets DTR and RTS low (on the C5's USB Serial/JTAG they reset the chip) and reads into a stream
  buffer. A disconnect event is noticed within 50 ms.
- **Protocol** (the same as the browser viewer and the CardputerZero app): `SYNC <nonce>` until it is
  echoed, `INFO`, `ID?` (`ID <MAC> <board name>` on esp32c5-spectrum builds), then `BANDWIDTH 0`,
  `DC 1`, `GAIN HARDWARE`. Each capture is `FREQ <centre MHz>` (`OK`), then `SPEC 50 1 1 0 0 1024`
  (`SPEC …`, then `SPC1` frames: a 28-byte header, 1024 power codes of 2 × dB, a CRC32, then a
  `SPECEND` line). Any byte stops a stream; a failed capture is retried once after a re-sync.
- **Sweep.** A band is measured in 32 MHz slices, each the centre of an 80 MHz capture. Every slice
  is levelled against its own smoothed 15th-percentile noise floor, and the DC bins are replaced by
  their neighbours' mean. After each sweep of the band on screen, one slice of another band is
  measured for the overview strip (every band refreshed in about 5 s).
- **Model.** The current band is kept at full FFT resolution: 78 kHz bins, 1024 for 2.4 GHz and up to
  3072 for 5 GHz ch 100–144. Per bin: this sweep, a short average (the trace), peak hold, a level
  histogram (density) and a waterfall of 1200 rows, one every 500 ms (10 minutes). Channel busy % is
  the share of bins within ±10 MHz of a channel centre at +6 dB or more, over every sweep since the
  last clear.
- **Screen.** 1280 × 720 landscape, drawn by MooncakeUI into a PSRAM framebuffer, with only the
  changed rectangles rotated onto the panel by the P4's PPA. The trace, waterfall, density and
  overview are drawn into their own RGB565 surfaces and composited as blits; text, overlays and
  controls are MooncakeUI commands and kit widgets. Each screen column shows the strongest bin
  under it; zoom stops at 3 px per bin.

## Measured on a Tab5 (ESP32-P4 v1.3) with a LilyGO T-Dongle-C5

| What | Figure |
|---|---|
| 2.4 GHz sweeps per second | 3.2 to 4.6 (with the overview slice) |
| 5 GHz ch 100–144 sweeps per second | about 2.1 |
| Overview: every band refreshed | 4.9 s |
| Frames per second | about 5: the screen redraws when a sweep lands, not faster |
| Frame time | about 32 ms drawing plus 17 ms moving it to the panel |
| Unplug noticed | within 50 ms; a re-plugged T-Dongle-C5 is sweeping again after about 7 s |
