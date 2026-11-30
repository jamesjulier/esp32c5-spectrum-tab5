#!/usr/bin/env bash
# Build (and optionally flash) esp32c5-spectrum-tab5.
#
#   ./build.sh                      build for ESP32-P4 before v3 (early Tab5 units)
#   REV=v3 ./build.sh               build for ESP32-P4 v3.x
#   ./build.sh /dev/cu.usbmodemXXXX build, then flash the Tab5 on that port and open the monitor
#
# Needs ESP-IDF 5.5 in the environment (source export.sh). Settings come only from the
# sdkconfig.defaults* files: the cached sdkconfig is deleted whenever one of them changes.
set -euo pipefail
cd "$(dirname "$0")"
rev=${REV:-lt-v3}
build=build-$rev
for f in sdkconfig.defaults "sdkconfig.defaults.rev-$rev"; do
  [ "$f" -nt "$build/sdkconfig" ] && rm -f "$build/sdkconfig"
done
idf.py -B "$build" -DSDKCONFIG="$build/sdkconfig" \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.rev-$rev" set-target esp32p4 >/dev/null
idf.py -B "$build" -DSDKCONFIG="$build/sdkconfig" \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.rev-$rev" build
if [ $# -ge 1 ]; then
  idf.py -B "$build" -DSDKCONFIG="$build/sdkconfig" -p "$1" flash
fi
