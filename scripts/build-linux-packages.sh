#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Usage: build-linux-packages.sh [VERSION]
# Builds packages for Debian/Ubuntu, Fedora and Arch Linux into dist/. Run it on the oldest distribution that should be
# supported (releases use Ubuntu 22.04), because the programs need at least the C library they were built with.
# BUILD_DIR can be set to keep the results of other builds apart.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."

XWPAD_VERSION=${1:-$(sed -n 's/^project(xwpad VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)}
build=${BUILD_DIR:-build-package}
STAGE=$build/stage
export XWPAD_VERSION STAGE
mkdir -p "$build" dist

nfpm_version=2.49.2
nfpm_sha256=494554fc9105c0bcea5c5e8e6cb9b4ac155ff5b22f27501c9e9e8d8803ca1c15
nfpm=$build/nfpm-$nfpm_version
if [ ! -x "$nfpm" ]; then
  archive=$build/nfpm.tar.gz
  curl -fsSL -o "$archive" \
    "https://github.com/goreleaser/nfpm/releases/download/v$nfpm_version/nfpm_${nfpm_version}_Linux_x86_64.tar.gz"
  echo "$nfpm_sha256  $archive" | sha256sum -c --quiet
  tar -xzf "$archive" -C "$build" nfpm
  mv "$build/nfpm" "$nfpm"
fi

cmake -S . -B "$build/cmake" -G Ninja -DCMAKE_BUILD_TYPE=Release -DXWPAD_BUILD_TESTS=OFF -DXWPAD_STATIC_MBEDTLS=ON \
  -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc -s"
# In parallel, with separate target directories, otherwise the cargo processes wait for each other.
jobs=()
cmake --build "$build/cmake" --target xwpad &
jobs+=($!)
for app in tray devgui update; do
  cargo build --release --locked --manifest-path "apps/$app/Cargo.toml" --target-dir "$build/$app" &
  jobs+=($!)
done
for job in "${jobs[@]}"; do wait "$job"; done

rm -rf "$STAGE"
lib=$STAGE/usr/lib
src=packaging/linux
install -Dm755 -t "$lib/xwpad" "$build/cmake/xwpad" $src/xwpad-run $src/xwpad-audio $src/xwpad-adapter \
  "$build/update/release/xwpad-update"
install -Dm644 -t "$lib/xwpad" packaging/adapters.txt $src/90-xwpad.rules.in
install -Dm755 -t "$STAGE/usr/bin" $src/xwpadctl "$build/tray/release/xwpad-tray" \
  "$build"/devgui/release/xwpad-{app,dev}
install -Dm644 -t "$lib/systemd/system" $src/xwpad.service $src/xwpad-resume.service $src/xwpad-standby.service \
  $src/xwpad-update.service $src/xwpad-update.timer
# Enabled by the package; what the timer does is set in update.conf.
install -d "$lib/systemd/system/timers.target.wants"
ln -s ../xwpad-update.timer "$lib/systemd/system/timers.target.wants/"
install -Dm644 -t "$lib/systemd/user" $src/xwpad-audio.service
install -Dm644 -t "$STAGE/usr/share/applications" $src/xwpad-app.desktop $src/xwpad-dev.desktop
install -Dm644 packaging/icon.svg "$STAGE/usr/share/icons/hicolor/scalable/apps/xwpad.svg"
install -Dm644 -t "$STAGE/usr/share/polkit-1/actions" $src/io.github.limitlessgreen.xwpad.policy
install -Dm644 -t "$STAGE/usr/share/doc/xwpad" README.md THIRD_PARTY.md CHANGELOG.md
install -Dm644 LICENSE "$STAGE/usr/share/doc/xwpad/copyright"
install -Dm644 -t "$STAGE/etc/xdg/autostart" $src/xwpad-tray.desktop
install -Dm644 -t "$STAGE/etc/xwpad" $src/names.conf
# The files in the repository contain the paths of install.sh.
grep -rlIZ /usr/local "$STAGE/usr/bin" "$STAGE/usr/lib" "$STAGE/usr/share/applications" "$STAGE/usr/share/polkit-1" \
  "$STAGE/etc" | xargs -0 sed -i 's|/usr/local/|/usr/|g'

for format in deb rpm archlinux; do
  "$nfpm" package --config $src/nfpm.yaml --packager $format --target dist/
done
ls -l dist
