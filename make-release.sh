#!/usr/bin/env bash
# Build the release images into release/:
#
#   esp32c5-spectrum-tab5.bin              the app image: what M5Launcher installs from the SD card
#   esp32c5-spectrum-tab5-full.bin         bootloader + partition table + app, for esptool at 0x0
#   SHA256SUMS.txt
#
#   ./make-release.sh            for ESP32-P4 before v3 (early Tab5 units, chip revision v1.x)
#   REV=v3 ./make-release.sh     for ESP32-P4 v3.x (adds -p4v3 to the file names)
#
# Needs ESP-IDF 5.5 in the environment. Refuses to run with uncommitted changes, so every
# image can be traced to a commit (written into SHA256SUMS.txt).
set -euo pipefail
cd "$(dirname "$0")"
if [ -n "$(git status --porcelain -- main components CMakeLists.txt sdkconfig.defaults* partitions.csv version.txt)" ]; then
  echo "uncommitted changes: commit first" >&2
  exit 1
fi
rev=${REV:-lt-v3}
suffix=""
[ "$rev" = "v3" ] && suffix="-p4v3"
build=build-$rev
REV=$rev ./build.sh
out=release
mkdir -p "$out"
name=esp32c5-spectrum-tab5$suffix
cp "$build/esp32c5-spectrum-tab5.bin" "$out/$name.bin"
python -m esptool --chip esp32p4 merge_bin -o "$out/$name-full.bin" \
  --flash_mode dio --flash_freq 40m --flash_size 16MB \
  0x2000 "$build/bootloader/bootloader.bin" \
  0x8000 "$build/partition_table/partition-table.bin" \
  0x10000 "$build/esp32c5-spectrum-tab5.bin"
(
  cd "$out"
  echo "# esp32c5-spectrum-tab5 $(cat ../version.txt), commit $(git rev-parse --short HEAD), ESP32-P4 $rev"
  shasum -a 256 "$name.bin" "$name-full.bin"
) > "$out/SHA256SUMS$suffix.txt"
ls -l "$out"
