#!/usr/bin/env bash
set -euo pipefail
# Build build/pdf-link: finds the web link at a point of a PDF page (device/pdf-link.c).
cd "$(dirname "$0")/.."
mkdir -p build
docker run --rm -v "$PWD":/work -w /work rmweb-sdk bash -lc '$CC -O2 -Wall -Wextra -Werror -o build/pdf-link device/pdf-link.c -ldl'
echo "[pdf-link] built build/pdf-link"
