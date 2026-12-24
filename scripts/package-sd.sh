#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
PLUGIN_OUT="$ROOT_DIR/plugin/3DSTranslate.3gx"
DIST_SD="$ROOT_DIR/dist/sd-card"
ZIP_OUT="$ROOT_DIR/dist/3DS-Instant-Translate-SD.zip"

if [ ! -f "$PLUGIN_OUT" ]; then
  echo "ERROR: $PLUGIN_OUT not found. Run scripts/build-3gx.sh first." >&2
  exit 1
fi

rm -rf "$DIST_SD" "$ZIP_OUT"
mkdir -p "$DIST_SD/luma/plugins" "$DIST_SD/3ds/3ds-translate"

cp "$PLUGIN_OUT" "$DIST_SD/luma/plugins/default.3gx"
cp "$ROOT_DIR/sd-card-template/3ds/3ds-translate/config.txt" "$DIST_SD/3ds/3ds-translate/config.txt"

(cd "$DIST_SD" && zip -qr "$ZIP_OUT" .)
echo "Packaged SD card bundle:"
echo "  Folder: $DIST_SD"
echo "  ZIP:    $ZIP_OUT"
ls -lh "$DIST_SD/luma/plugins/default.3gx" "$ZIP_OUT"
