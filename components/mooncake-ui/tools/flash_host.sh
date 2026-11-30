#!/bin/sh
set -eu

usage() {
  printf '%s\n' \
    'Usage: tools/flash_host.sh (--idf BUILD_DIR | --pio ENV_DIR) --port SERIAL_PORT' \
    '                           [--baud BAUD] [--chip CHIP]' \
    '       tools/flash_host.sh --help' \
    'The build directory must contain flash_args. Defaults: baud 921600, chip esp32.'
}

fail() {
  printf 'flash_host: %s\n' "$*" >&2
  exit 1
}

require_value() {
  case ${2-} in
    ''|-*) fail "$1 requires a value" ;;
  esac
}

build_dir=
port=
baud=921600
chip=esp32

while [ "$#" -gt 0 ]; do
  case $1 in
    --help)
      usage
      exit 0
      ;;
    --idf|--pio)
      require_value "$@"
      [ -z "$build_dir" ] || fail 'specify exactly one of --idf or --pio'
      build_dir=$2
      ;;
    --port)
      require_value "$@"
      port=$2
      ;;
    --baud)
      require_value "$@"
      baud=$2
      ;;
    --chip)
      require_value "$@"
      chip=$2
      ;;
    *)
      fail "unknown argument: $1 (see --help)"
      ;;
  esac
  shift 2
done

[ -n "$build_dir" ] || fail 'specify --idf BUILD_DIR or --pio ENV_DIR (see --help)'
[ -n "$port" ] || fail 'specify --port SERIAL_PORT (see --help)'
case $baud in
  *[!0-9]*) fail '--baud must be a positive integer' ;;
  *[1-9]*) ;;
  *) fail '--baud must be a positive integer' ;;
esac

flash_args=$build_dir/flash_args
[ -f "$flash_args" ] && [ -r "$flash_args" ] && [ -s "$flash_args" ] ||
  fail "missing, unreadable or empty flash arguments: $flash_args"

if command -v esptool.py >/dev/null 2>&1; then
  set -- esptool.py
elif command -v python3 >/dev/null 2>&1 && python3 -m esptool version >/dev/null 2>&1; then
  set -- python3 -m esptool
else
  fail 'esptool is required. Activate a Python virtual environment and run: python3 -m pip install esptool'
fi

CDPATH='' cd -P -- "$build_dir" || fail "cannot enter build directory: $build_dir"
exec "$@" --chip "$chip" --port "$port" --baud "$baud" write_flash @flash_args
