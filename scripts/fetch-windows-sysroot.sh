#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Usage: fetch-windows-sysroot.sh TARGET_DIR
# Downloads the MinGW builds of libusb and Mbed TLS (MSYS2 packages) for cross compiling, see cmake/mingw-w64.cmake.
# TARGET_DIR/source receives their source packages, which have to be published together with the installer.
set -eu

target=$(realpath -m "${1:?usage: $0 TARGET_DIR}")
repo=https://repo.msys2.org/mingw/mingw64
mkdir -p "$target/download" "$target/source"

index=$(curl -fsS "$repo/")
for package in libusb mbedtls; do
  file=$(printf '%s' "$index" |
    grep -o "mingw-w64-x86_64-$package-[0-9][^\"]*-any.pkg.tar.zst\"" | tr -d '"' | sort -V | tail -n 1)
  [ -f "$target/download/$file" ] || curl -fsS -o "$target/download/$file" "$repo/$file"
  version=${file#"mingw-w64-x86_64-$package-"}
  source=mingw-w64-$package-${version%-any.pkg.tar.zst}.src.tar.zst
  [ -f "$target/source/$source" ] || curl -fsS -o "$target/source/$source" "https://repo.msys2.org/mingw/sources/$source"
  tar --zstd -xf "$target/download/$file" -C "$target"
done
sed -i "s|^prefix=.*|prefix=$target/mingw64|" "$target"/mingw64/lib/pkgconfig/*.pc
echo "Done. Configure with -DWIN_SYSROOT=$target"
