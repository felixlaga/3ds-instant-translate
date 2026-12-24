#!/usr/bin/env bash
set -euo pipefail

# Builds 3DSTranslate.3gx using the official devkitPro (devkitARM + libctru + libctrpf + 3ds-mbedtls + 3gxtool) toolchain.
# Also packages a ready-to-unzip SD card folder in dist/sd-card/.

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
export DEVKITARM="${DEVKITARM:-$DEVKITPRO/devkitARM}"
export PATH="$DEVKITPRO/tools/bin:$DEVKITARM/bin:$PATH"

if [ ! -d "$DEVKITARM" ]; then
  echo "ERROR: devkitARM not found at $DEVKITARM." >&2
  echo "Install devkitPro first:" >&2
  echo "  macOS: download devkitpro-pacman-installer.pkg from https://github.com/devkitPro/pacman/releases" >&2
  echo "         sudo dkp-pacman -S 3ds-dev 3ds-mbedtls" >&2
  echo "  Or push this repo to GitHub — .github/workflows/build-3gx.yml compiles it automatically!" >&2
  exit 1
fi

if ! command -v 3gxtool >/dev/null 2>&1; then
  echo "ERROR: 3gxtool not found in PATH ($PATH)." >&2
  echo "Install via thepixellizeross pacman repo or build from https://gitlab.com/thepixellizeross/3gxtool" >&2
  exit 1
fi

if [ ! -f "$DEVKITPRO/libctrpf/lib/libctrpf.a" ]; then
  echo "ERROR: libctrpf not found at $DEVKITPRO/libctrpf/lib/libctrpf.a." >&2
  echo "Install via: sudo dkp-pacman -S libctrpf (with [thepixellizeross-lib] repo enabled)." >&2
  exit 1
fi

echo "==> Building 3DSTranslate.3gx..."
make -C "$ROOT_DIR/plugin" clean all

echo "==> Packaging SD card bundle..."
"$ROOT_DIR/scripts/package-sd.sh"
