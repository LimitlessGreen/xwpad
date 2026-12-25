#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Usage: install.sh [--uninstall]
# Builds xwpad and sets it up as a service. Run it as your normal user, it asks for sudo when needed.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")"

root=../..
lib=/usr/local/lib/xwpad
bin=/usr/local/bin
units=/etc/systemd/system
user_units=$HOME/.config/systemd/user
policy=/usr/share/polkit-1/actions/io.github.limitlessgreen.xwpad.policy
autostart=$HOME/.config/autostart
icon=$HOME/.local/share/icons/hicolor/scalable/apps/xwpad.svg
applications=$HOME/.local/share/applications
system_services=(xwpad.service xwpad-resume.service xwpad-standby.service)

if [ "$(id -u)" = 0 ]; then
  echo "Please run this script without sudo." >&2
  exit 1
fi

uninstall() {
  systemctl --user disable --now xwpad-audio || true
  sudo systemctl disable --now "${system_services[@]}" || true
  pkill -x xwpad-tray || true
  rm -f "$user_units/xwpad-audio.service" "$autostart/xwpad-tray.desktop" \
    "$applications/xwpad-tray.desktop" "$applications/xwpad-dev.desktop" \
    "$applications/xwpad-app.desktop" "$icon"
  sudo rm -f "$lib/xwpad" "$lib/xwpad-run" "$lib/xwpad-audio" "$lib/xwpad-adapter" "$lib/xwpad-update" "$lib/adapters.txt" \
    "$lib/90-xwpad.rules.in" "$policy" "$bin/xwpadctl" "$bin/xwpad-tray" "$bin/xwpad-app" "$bin/xwpad-dev" \
    "${system_services[@]/#/$units/}" /etc/udev/rules.d/90-xwpad.rules
  sudo rmdir --ignore-fail-on-non-empty "$lib" || true
  sudo systemctl daemon-reload
  systemctl --user daemon-reload
  sudo udevadm control --reload
  echo "Removed. Your settings in /etc/xwpad were kept."
}

build() {
  cmake -S "$root" -B "$root/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
  cmake --build "$root/build" --target xwpad
  cargo build --release --locked --manifest-path "$root/apps/tray/Cargo.toml"
  cargo build --release --locked --manifest-path "$root/apps/devgui/Cargo.toml"
  cargo build --release --locked --manifest-path "$root/apps/update/Cargo.toml"
}

install_files() {
  sudo install -d "$lib" /etc/xwpad
  # Replace the binary by renaming, so that this also works while it is running.
  sudo install -m755 "$root/build/xwpad" "$lib/xwpad.new"
  sudo mv "$lib/xwpad.new" "$lib/xwpad"
  sudo install -m755 xwpad-run xwpad-audio xwpad-adapter "$root/apps/update/target/release/xwpad-update" "$lib/"
  sudo install -m644 ../adapters.txt 90-xwpad.rules.in "$lib/"
  sudo install -m644 "$(basename "$policy")" "$policy"
  sudo install -m755 xwpadctl "$root/apps/tray/target/release/xwpad-tray" \
    "$root"/apps/devgui/target/release/xwpad-{app,dev} "$bin/"
  [ -f /etc/xwpad/names.conf ] || sudo install -m644 names.conf /etc/xwpad/names.conf
  [ -f /etc/xwpad/xwpad.conf ] || sudo install -m644 xwpad.conf /etc/xwpad/xwpad.conf
  sudo install -m644 "${system_services[@]}" "$units/"
  install -Dm644 xwpad-audio.service "$user_units/xwpad-audio.service"
  install -Dm644 xwpad-tray.desktop "$autostart/xwpad-tray.desktop"
  install -Dm644 ../icon.svg "$icon"
  install -Dm644 xwpad-app.desktop "$applications/xwpad-app.desktop"
  rm -f "$applications/xwpad-tray.desktop" # replaced by xwpad-app
  install -Dm644 xwpad-dev.desktop "$applications/xwpad-dev.desktop"
}

start_services() {
  sudo systemctl daemon-reload
  systemctl --user daemon-reload
  # Up to version 0.1.0 the ASUS USB-AC56 was used without choosing it.
  if [ -z "$("$lib/xwpad-adapter" chosen)" ] && systemctl -q is-enabled xwpad.service 2>/dev/null; then
    sudo "$lib/xwpad-adapter" use 0b05:17d2
  elif [ -n "$("$lib/xwpad-adapter" chosen)" ]; then
    sudo "$lib/xwpad-adapter" use "$("$lib/xwpad-adapter" chosen)"
  fi
  systemctl --user enable -q xwpad-audio
  systemctl --user restart xwpad-audio
  pkill -x xwpad-tray || true
  setsid "$bin/xwpad-tray" >/dev/null 2>&1 &
}

case ${1:-} in
  --uninstall) uninstall ;;
  "")
    build
    install_files
    start_services
    echo "Installed. Open xwpad from the application menu to choose the adapter and to pair a controller."
    echo "GNOME shows the tray icon only with the AppIndicator extension."
    ;;
  *)
    echo "Usage: $0 [--uninstall]" >&2
    exit 2
    ;;
esac
