#!/usr/bin/env bash
# Bake the on-screen fonts into main/fonts/*.h (4-bit anti-aliased bitmap fonts for MooncakeUI).
#
#   tools/make_fonts.sh <directory with Inter's static TTFs>
#
# The directory is Inter's release (https://github.com/rsms/inter/releases), "extras/ttf" or the
# Google Fonts "static" folder: it must hold Inter_18pt-Regular.ttf, Inter_18pt-Medium.ttf and
# Inter_24pt-SemiBold.ttf. Needs Python 3 with Pillow. The generated headers are committed, so a
# normal build never runs this. Inter is SIL OFL 1.1 (FONTS-LICENCE.md).
set -euo pipefail
src=${1:?usage: tools/make_fonts.sh <inter-static-ttf-dir>}
here=$(cd "$(dirname "$0")/.." && pwd)
baker=$here/components/mooncake-ui/tools/asset_baker/bake_font.py
out=$here/main/fonts
py=${PYTHON:-python3}
# Printable ASCII, the middle dot, en dash, em dash and ellipsis.
chars="32-126,U+00B7,U+2013,U+2014,U+2026"
bake() { "$py" "$baker" "$src/$1" "$out/$2.h" --size "$3" --name "$4" --charset "$chars"; }
bake Inter_24pt-SemiBold.ttf font_title   30 kFontTitle
bake Inter_18pt-Medium.ttf   font_body    20 kFontBody
bake Inter_18pt-Regular.ttf  font_caption 16 kFontCaption
bake Inter_18pt-Medium.ttf   font_small   14 kFontSmall
echo "fonts written to $out"
