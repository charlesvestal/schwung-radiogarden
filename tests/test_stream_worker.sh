#!/usr/bin/env bash
# Build the DSP plugin natively and run it against tests/fake_ffmpeg.c.
# SANITIZE=thread runs it under ThreadSanitizer.
set -euo pipefail

repo_root="$(cd "$(dirname "$0")/.." && pwd)"
work="$(mktemp -d "${TMPDIR:-/tmp}/radiogarden-worker.XXXXXX")"
trap 'rm -rf "$work"' EXIT

mkdir -p "$work/module/bin" "$work/inc"
printf 'static const char RG_UI_HIERARCHY[] = "{}";\nstatic const char RG_CHAIN_PARAMS[] = "[]";\n' \
  > "$work/inc/ui_contract.h"

cc -std=c11 -Wall -Wextra -Werror -O1 "$repo_root/tests/fake_ffmpeg.c" -o "$work/module/bin/ffmpeg"

san=()
[ -n "${SANITIZE:-}" ] && san=(-fsanitize="$SANITIZE" -g)
cc -std=gnu11 -Wall -Wextra -Werror -Wno-comment -O1 "${san[@]}" \
  -I"$repo_root/src/dsp" -I"$work/inc" \
  "$repo_root/tests/test_stream_worker.c" -lpthread -lm -o "$work/test"

# ThreadSanitizer cannot map its shadow memory under some kernels' ASLR.
run=()
[ "${SANITIZE:-}" = thread ] && run=(setarch "$(uname -m)" -R)
"${run[@]}" "$work/test" "$work/module"
