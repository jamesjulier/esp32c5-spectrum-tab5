#!/bin/sh
set -eu

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
sdk_dir="$repo_root/.tools/emsdk"

if [ ! -x "$sdk_dir/emsdk" ]; then
  mkdir -p "$repo_root/.tools"
  git clone --depth 1 https://github.com/emscripten-core/emsdk.git "$sdk_dir"
fi

cd "$sdk_dir"
./emsdk install latest
./emsdk activate latest
