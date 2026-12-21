#!/usr/bin/env bash
# Runs the host test and the ESPHome builds in Docker, all in parallel.
#
#   docker/check.sh                      everything
#   docker/check.sh host esp8266         only these targets
#
# Targets: host, esp32-c3-idf, esp32-c3-arduino, esp8266
#
# Toolchains and build output are kept in a Docker volume, so only the first run
# is slow. The checkout is mounted read-only.
#   ESPHOME_VERSION  image tag (default below)
#   CACHE            volume name or absolute path
set -euo pipefail

VERSION="${ESPHOME_VERSION:-2026.12.1}"
CACHE="${CACHE:-esphome-uc8119-cache}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# Git Bash on Windows: Docker needs a Windows path, and /work must not be converted
if command -v cygpath > /dev/null; then ROOT="$(cygpath -m "$ROOT")"; fi
export MSYS_NO_PATHCONV=1

run() {
  docker run --rm -v "$ROOT:/work:ro" -v "$CACHE:/cache" --entrypoint bash \
    "ghcr.io/esphome/esphome:$VERSION" -euo pipefail -c "$1"
}

check() {
  case "$1" in
    host)
      run 'g++ -std=c++20 -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined \
             -fno-sanitize-recover=all -I/work/tests/host/stubs /work/tests/host/test_uc8119.cpp -o /tmp/test
           /tmp/test'
      ;;
    esp32-c3-idf | esp32-c3-arduino | esp8266)
      # The build works on a copy; the build output next to it is reused
      run "export ESPHOME_ESP_IDF_PREFIX=/cache/idf PLATFORMIO_CORE_DIR=/cache/pio CCACHE_DIR=/cache/idf/ccache
           mkdir -p /cache/check/$1/tests && cd /cache/check/$1
           rm -rf components tests/esphome/*.yaml
           cp -r /work/components . && cp -r /work/tests/esphome tests/
           esphome compile tests/esphome/$1.yaml"
      ;;
    *)
      echo "Unknown target: $1" >&2
      return 2
      ;;
  esac
}

if [ $# -eq 0 ]; then set -- host esp32-c3-idf esp32-c3-arduino esp8266; fi

LOGS="$(mktemp -d)"
trap 'rm -rf "$LOGS"' EXIT
pids=()
for target in "$@"; do
  check "$target" > "$LOGS/$target" 2>&1 &
  pids+=($!)
done

status=0
for target in "$@"; do
  if wait "${pids[0]}"; then
    echo "PASS  $target"
    if [ "$target" = host ]; then cat "$LOGS/$target"; fi
  else
    echo "FAIL  $target"
    tail -n 60 "$LOGS/$target"
    status=1
  fi
  pids=("${pids[@]:1}")
done
exit $status
