#!/usr/bin/env bash
set -euo pipefail
# Add ICU 74 and libxml2.so.2 to a bundle's lib/ dir.
#
# Why: WPE WebKit and friends are linked against the 3.27 SDK, which has ICU 74 and libxml2.so.2.
# OS 3.29 has ICU 78 and libxml2.so.16 instead, so the loader finds neither and rmweb exits with
# rc=127 (issue #5). Symlinking the new files to the old names is NOT a fix: ICU puts its version in
# its function names (u_strlen_74 / u_strlen_78) and libxml2 changed its ABI.
#
# The files are Ubuntu 24.04 arm64 builds, pinned by SHA-256. They need glibc >= 2.38 (3.28 has 2.39,
# 3.29 has 2.43) plus the system's libz and liblzma. No SDK or Docker needed.
#   usage: scripts/compat-libs.sh <bundle-dir>      (downloads are kept in build/compat-debs)
B="${1:?usage: $0 <bundle-dir>}"
[ -d "$B/lib" ] || { echo "[compat-libs] ERROR: $B/lib not found" >&2; exit 1; }
B="$(cd "$B" && pwd)"
cd "$(dirname "$0")/.."
CACHE="${RMWEB_DEB_CACHE:-$PWD/build/compat-debs}"
mkdir -p "$CACHE"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT

sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }

# add <package> <pool dir> <deb file> <sha256> <soname>...
add() {
  local pkg="$1" pool="$2" deb="$3" want="$4" so real got; shift 4
  if [ ! -f "$CACHE/$deb" ]; then
    # The pool drops superseded versions; Launchpad keeps every published build.
    curl -fsSL --retry 2 -o "$TMP/$deb" "http://ports.ubuntu.com/ubuntu-ports/$pool/$deb" \
      || curl -fsSL --retry 2 -o "$TMP/$deb" "https://launchpad.net/ubuntu/+archive/primary/+files/$deb" \
      || { echo "[compat-libs] ERROR: could not download $deb" >&2; return 1; }
    mv "$TMP/$deb" "$CACHE/$deb"
  fi
  got="$(sha256 "$CACHE/$deb")"
  [ "$got" = "$want" ] || { echo "[compat-libs] ERROR: $CACHE/$deb has SHA-256 $got, expected $want" >&2; return 1; }
  mkdir -p "$TMP/$pkg" "$B/share/licenses/$pkg"
  # .deb = ar archive holding data.tar.zst (needs a tar with zstd support: bsdtar, or GNU tar + zstd)
  (cd "$TMP/$pkg" && ar x "$CACHE/$deb" && tar -xf data.tar.zst)
  for so in "$@"; do
    real="$(readlink "$TMP/$pkg/usr/lib/aarch64-linux-gnu/$so")"
    cp "$TMP/$pkg/usr/lib/aarch64-linux-gnu/$real" "$B/lib/$real"
    chmod 755 "$B/lib/$real"
    ln -sfn "$real" "$B/lib/$so"
    echo "[compat-libs] $so -> $real ($deb)"
  done
  cp "$TMP/$pkg/usr/share/doc/$pkg/copyright" "$B/share/licenses/$pkg/copyright"
}

add libicu74 pool/main/i/icu libicu74_74.2-1ubuntu3.3_arm64.deb \
  a5abce487148a526b674ada9f9e01506055d5f66ff3dcc540cb0c507d8cd1b73 \
  libicudata.so.74 libicuuc.so.74 libicui18n.so.74
add libxml2 pool/main/libx/libxml2 libxml2_2.9.14+dfsg-1.3ubuntu3.10_arm64.deb \
  a80d5bb7f41abae8cf3bd822672f732bd91eef8f2fabdadec3beab02acd1ca01 \
  libxml2.so.2
