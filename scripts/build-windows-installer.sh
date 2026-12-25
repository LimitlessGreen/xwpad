#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Usage: build-windows-installer.sh [VERSION]
# Builds the installer for Windows on Linux into dist/. Needs MinGW-w64, NSIS, Rust with the target x86_64-pc-windows-gnu
# and WIN_SYSROOT, a directory filled by scripts/fetch-windows-sysroot.sh.
# BUILD_DIR can be set to keep the results of other builds apart.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."

: "${WIN_SYSROOT:?set it to a directory filled by scripts/fetch-windows-sysroot.sh}"
version=${1:-$(sed -n 's/^project(xwpad VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)}
build=$(realpath -m "${BUILD_DIR:-build-installer}")
mkdir -p "$build" dist

# The installer contains this signed driver package unchanged.
vigem=ViGEmBus_1.22.0_x64_x86_arm64.exe
vigem_sha256=89220a7865076b342892f98865f3499fb7c4cfd673159e89d352c360fd014c6a
if ! echo "$vigem_sha256  $build/$vigem" | sha256sum -c --status 2>/dev/null; then
  curl -fsSL -o "$build/$vigem" "https://github.com/nefarius/ViGEmBus/releases/download/v1.22.0/$vigem"
  echo "$vigem_sha256  $build/$vigem" | sha256sum -c --quiet
fi

cmake -S . -B "$build/cmake" -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DWIN_SYSROOT="$WIN_SYSROOT" \
  -DXWPAD_BUILD_TESTS=OFF
cmake --build "$build/cmake" --target xwpad &
native=$!
for app in devgui update; do
  XWPAD_VERSION=$version cargo build --release --locked --target x86_64-pc-windows-gnu \
    --manifest-path "apps/$app/Cargo.toml" --target-dir "$build/$app"
done
wait "$native"

files=$build/files
rm -rf "$files"
mkdir -p "$files"
cp "$build"/cmake/package/* "$build"/devgui/x86_64-pc-windows-gnu/release/xwpad-{app,dev}.exe \
  "$build/update/x86_64-pc-windows-gnu/release/xwpad-update.exe" \
  packaging/windows/ViGEmBus-LICENSE.txt "$files/"
x86_64-w64-mingw32-strip "$files/xwpad.exe"

makensis -V2 -WX -DVERSION="$version" -DFILES="$files" -DVIGEM="$build/$vigem" -DVIGEM_NAME="$vigem" \
  -DOUTPUT="$PWD/dist/xwpad-$version-setup.exe" packaging/windows/installer.nsi
ls -l dist
