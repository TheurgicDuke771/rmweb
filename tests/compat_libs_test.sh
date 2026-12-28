#!/usr/bin/env bash
# Host test for scripts/compat-libs.sh: a package with the wrong checksum must never reach a bundle.
# Offline: the bad file is pre-seeded in the download cache.
set -u
ROOT_REPO="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
fails=0

echo "case 1: tampered package -> non-zero exit, nothing added to lib/"
mkdir -p "$TMP/bundle/lib" "$TMP/cache"
echo tampered > "$TMP/cache/libicu74_74.2-1ubuntu3.3_arm64.deb"
out=$(RMWEB_DEB_CACHE="$TMP/cache" bash "$ROOT_REPO/scripts/compat-libs.sh" "$TMP/bundle" 2>&1); rc=$?
[ "$rc" != 0 ] || { echo "  FAIL: expected non-zero"; fails=$((fails+1)); }
echo "$out" | grep -q "SHA-256" || { echo "  FAIL: expected a checksum error, got: $out"; fails=$((fails+1)); }
[ -z "$(ls -A "$TMP/bundle/lib")" ] || { echo "  FAIL: files were added to lib/"; fails=$((fails+1)); }

echo "case 2: not a bundle -> non-zero exit"
RMWEB_DEB_CACHE="$TMP/cache" bash "$ROOT_REPO/scripts/compat-libs.sh" "$TMP/cache" >/dev/null 2>&1 \
  && { echo "  FAIL: expected non-zero (no lib/ dir)"; fails=$((fails+1)); }

if [ "$fails" = 0 ]; then echo "compat_libs_test: OK"; else echo "compat_libs_test: $fails FAIL"; exit 1; fi
