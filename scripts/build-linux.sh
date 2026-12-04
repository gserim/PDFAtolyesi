#!/usr/bin/env bash
# PDF Atölyesi — Linux derleme betiği.
# Gerekenler: g++ (C++20), cmake, ninja, git, Qt 6.5+ geliştirme paketleri (qt6-base-dev),
#             OpenSSL geliştirme paketi (dijital imza için).
# Kullanım: scripts/build-linux.sh [Qt kurulum yolu]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEPS="$ROOT/deps"
MUPDF_VERSION="1.26.10"
QT_PREFIX="${1:-}"
mkdir -p "$DEPS"

if [ ! -f "$DEPS/mupdf-install/lib/libmupdf.a" ]; then
    if [ ! -d "$DEPS/mupdf" ]; then
        git clone --depth 1 --branch "$MUPDF_VERSION" --recurse-submodules --shallow-submodules \
            https://github.com/ArtifexSoftware/mupdf.git "$DEPS/mupdf"
    fi
    make -C "$DEPS/mupdf" -j"$(nproc)" build=release HAVE_X11=no HAVE_GLUT=no HAVE_CURL=no \
        prefix="$DEPS/mupdf-install" install-libs
fi

cmake -S "$ROOT" -B "$ROOT/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DMUPDF_ROOT="$DEPS/mupdf-install" ${QT_PREFIX:+-DCMAKE_PREFIX_PATH="$QT_PREFIX"}
cmake --build "$ROOT/build" --parallel
"$ROOT/build/core_tests" "$ROOT/tests/fixtures"
echo "Hazır: $ROOT/build/PDFAtolyesi"
