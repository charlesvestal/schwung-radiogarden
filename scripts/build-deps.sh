#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(dirname "$SCRIPT_DIR")"

OUT_DIR="$REPO_ROOT/build/deps/bin"
WORK_DIR="$REPO_ROOT/build/deps/work"

mkdir -p "$OUT_DIR" "$WORK_DIR"

echo "=== Downloading ffmpeg (arm64 static build) ==="
FFMPEG_URL="https://github.com/yt-dlp/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-linuxarm64-gpl.tar.xz"
curl -fL -o "$WORK_DIR/ffmpeg.tar.xz" "$FFMPEG_URL"
# "latest" moves: log what this build got.
echo "ffmpeg sha256: $(sha256sum "$WORK_DIR/ffmpeg.tar.xz" | cut -d' ' -f1)"
rm -rf "$WORK_DIR/ffmpeg-extract"
mkdir -p "$WORK_DIR/ffmpeg-extract"
tar -xJf "$WORK_DIR/ffmpeg.tar.xz" -C "$WORK_DIR/ffmpeg-extract"
FF_DIR="$(find "$WORK_DIR/ffmpeg-extract" -maxdepth 1 -type d -name 'ffmpeg-*linuxarm64*' | head -n 1)"
if [ -z "$FF_DIR" ] || [ ! -f "$FF_DIR/LICENSE.txt" ]; then
  echo "Failed to locate the extracted ffmpeg and its LICENSE.txt"
  exit 1
fi
cp "$FF_DIR/bin/ffmpeg" "$OUT_DIR/ffmpeg"
chmod +x "$OUT_DIR/ffmpeg"
cp "$FF_DIR/LICENSE.txt" "$REPO_ROOT/build/deps/FFMPEG_LICENSE.txt"
basename "$FF_DIR" > "$REPO_ROOT/build/deps/FFMPEG_VERSION.txt"

echo "=== Dependency build complete ==="
ls -lh "$OUT_DIR"
file "$OUT_DIR/ffmpeg" || true
