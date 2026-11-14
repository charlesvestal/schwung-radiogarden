#!/usr/bin/env bash
# Build the Radio Garden module in rootless podman without running repo code
# on the host. The repo is copied to a work dir and made world-readable (a 077
# umask would otherwise ship owner-only files). Only the ffmpeg download has
# the network; the tests and the
# compile run with --network=none.
#
# Usage: scripts/podman-build.sh
# Output: $WORK/dist/radiogarden-module.tar.gz

set -euo pipefail

SRC="$(cd "$(dirname "$0")/.." && pwd)"
WORK="${WORK:-${XDG_CACHE_HOME:-$HOME/.cache}/radiogarden-podman-build}"
IMAGE=radiogarden-builder
TEST_IMAGE="${TEST_IMAGE:-radiogarden-test}"   # built from tests/Containerfile

mkdir -p "$WORK"
rsync -a --delete --exclude /build/ --exclude /dist/ "$SRC/" "$WORK/"
chmod -R go+rX "$WORK"

run() { podman run --rm --userns=keep-id -v "$WORK:/build:Z" -w /build -e HOME=/tmp "$@"; }

podman build -t "$IMAGE" -f "$SRC/scripts/Dockerfile" "$SRC/scripts"
podman build -t "$TEST_IMAGE" -f "$SRC/tests/Containerfile" "$SRC/tests"
run "$IMAGE" ./scripts/build-deps.sh

run --network=none "$TEST_IMAGE" bash -c '
  set -e
  shopt -s nullglob
  for t in tests/*.sh; do bash "$t"; done'
if [ -f "$SRC/tests/test_stream_worker.sh" ]; then
  run --network=none --security-opt seccomp=unconfined -e SANITIZE=thread \
    "$TEST_IMAGE" bash tests/test_stream_worker.sh
fi

run --network=none "$IMAGE" ./scripts/build.sh

tar=$WORK/dist/radiogarden-module.tar.gz
unreadable=$(tar -tzvf "$tar" | awk 'substr($1,1,1) != "l" && substr($1,8,1) != "r"')
if [ -n "$unreadable" ]; then
  echo "$tar has entries others can't read:" >&2
  echo "$unreadable" | head >&2
  exit 1
fi
tar -tzf "$tar" | grep -qx 'radiogarden/FFMPEG_LICENSE.txt' || {
  echo "$tar carries ffmpeg without its licence" >&2
  exit 1
}

run --network=none "$IMAGE" sh -c '
  aarch64-linux-gnu-readelf -d build/module/dsp.so | grep NEEDED
  aarch64-linux-gnu-readelf -W --dyn-syms build/module/dsp.so | grep -o "GLIBC_[0-9.]*" | sort -uV | tail -1'

sha256sum "$tar"
