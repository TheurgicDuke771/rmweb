#!/usr/bin/env bash
set -euo pipefail
# Repack a published release tarball with the libraries OS 3.29 no longer has (scripts/compat-libs.sh),
# without rebuilding WebKit. Needs no SDK and no Docker.
#   usage: scripts/repack-release.sh <rmweb-X.Y.Z.tar.gz> [version-suffix]
#   writes dist/rmweb-<VERSION><suffix>.tar.gz       (default suffix: +os3.29)
IN="${1:?usage: $0 <release.tar.gz> [version-suffix]}"; SUF="${2:-+os3.29}"
IN="$(cd "$(dirname "$IN")" && pwd)/$(basename "$IN")"
cd "$(dirname "$0")/.."
W="$(mktemp -d)"; trap 'rm -rf "$W"' EXIT
tar -C "$W" -xzf "$IN"
[ -f "$W/VERSION" ] && [ -f "$W/bin/rmweb-wpeqt" ] || { echo "[repack] ERROR: $IN is not an rmweb release" >&2; exit 1; }
[ ! -e "$W/lib/libicuuc.so.74" ] || { echo "[repack] ERROR: $IN already contains ICU 74" >&2; exit 1; }

scripts/compat-libs.sh "$W"
# RMWEB_APP=<binary>: also swap in a rebuilt app and this checkout's device scripts.
if [ -n "${RMWEB_APP:-}" ]; then
  cp "$RMWEB_APP" "$W/bin/rmweb-wpeqt"; chmod 755 "$W/bin/rmweb-wpeqt"
  cp device/rmweb device/rmweb-env.sh device/install.sh device/appload-entry.sh "$W/"
  cp -R device/appload device/xochitl device/koreader "$W/"
  if [ -f build/pdf-link ]; then cp build/pdf-link "$W/bin/"; chmod 755 "$W/bin/pdf-link"
  else echo "[repack] WARN: build/pdf-link missing (scripts/build-pdf-link.sh): web links in PDFs will not open" >&2; fi
fi
cp LICENSE NOTICE "$W/"
VER="$(cat "$W/VERSION")$SUF"; echo "$VER" > "$W/VERSION"

mkdir -p dist
OUT="dist/rmweb-$VER.tar.gz"
# Owner root; no macOS metadata entries (._*), which BusyBox tar would unpack as stray files.
if tar --version | grep -q bsdtar; then own=(--uid 0 --gid 0 --no-xattrs --no-mac-metadata); else own=(--owner=0 --group=0); fi
COPYFILE_DISABLE=1 tar "${own[@]}" -C "$W" -cf - . | gzip -n > "$OUT.tmp"
mv "$OUT.tmp" "$OUT"
echo "[repack] wrote $OUT ($(du -h "$OUT" | cut -f1))"
