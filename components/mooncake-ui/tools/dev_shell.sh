#!/bin/sh
set -eu

CDPATH='' cd -P -- "$(dirname -- "$0")/.."

if [ "$#" -eq 0 ]; then
  set -- bash
fi

exec docker compose -f docker/compose.yml run --rm dev "$@"
