# Security

## Reporting a problem

Please report security problems privately, through GitHub's
[**Report a vulnerability**](https://github.com/jamesjulier/esp32c5-spectrum-tab5/security/advisories/new)
form, rather than in a public issue. I aim to reply within a week.

Problems in the ESP32-C5 firmware belong with
[jamesjulier/esp32c5-spectrum](https://github.com/jamesjulier/esp32c5-spectrum), and problems in
ESP-SDR itself with [ESPARGOS/esp-sdr](https://github.com/ESPARGOS/esp-sdr).

## What to expect from this project

- **Receive only.** The Tab5 app never asks the ESP32-C5 to transmit, and it never uses the
  Tab5's own Wi-Fi. The C5's radio chip may emit a brief internal calibration tone at power-up.
- **No network, no storage.** The app does not join a network, open a port or write to the SD
  card or flash. What it measures stays on the screen.
- **Anyone with the USB-C port has the Tab5.** The app is built without secure boot or flash
  encryption, so anyone who can plug into the Tab5 can reflash it. Its USB-C port also carries a
  small console (screenshots, band and view changes, USB-A power for testing): it reads and draws,
  and changes nothing that survives a restart.
- **The board on the USB-A port is trusted to speak the protocol.** The app reads only fixed-size
  frames and bounded lines from it, and stops and re-syncs on anything else.
