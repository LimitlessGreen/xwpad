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
autostart=$HOME/.config/autostart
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
    "$applications/xwpad-tray.desktop" "$applications/xwpad-dev.desktop"
  sudo rm -f "$lib/xwpad" "$lib/xwpad-run" "$lib/xwpad-audio" "$bin/xwpadctl" "$bin/xwpad-tray" \
    "$bin/xwpad-dev" "${system_services[@]/#/$units/}" /etc/udev/rules.d/90-xwpad.rules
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
}

# Reads a USB ID from xwpad.conf: usb_id <variable> <default>
usb_id() {
  local id
  id=$(sed -n "s/^$1=[\"']\\{0,1\\}\\([0-9A-Fa-f]\\{4\\}\\)[\"']\\{0,1\\}[[:space:]]*\$/\\1/p" "${conf:-/etc/xwpad/xwpad.conf}" | tail -n1)
  id=${id:-$2}
  echo "${id,,}"
}

# The udev rules for the adapter set in xwpad.conf. PRODUCT has the IDs without leading zeros.
udev_rules() {
  local vid pid
  vid=$(usb_id XWPAD_VID 0b05)
  pid=$(usb_id XWPAD_PID 17d2)
  sed -e "s/(ASUS USB-AC56, 0b05:17d2)/($vid:$pid)/" \
    -e "s/\"0b05\"/\"$vid\"/; s/\"17d2\"/\"$pid\"/" \
    -e "s|b05/17d2|$(printf '%x/%x' "0x$vid" "0x$pid")|" 90-xwpad.rules
}

install_files() {
  sudo install -d "$lib" /etc/xwpad
  # Replace the binary by renaming, so that this also works while it is running.
  sudo install -m755 "$root/build/xwpad" "$lib/xwpad.new"
  sudo mv "$lib/xwpad.new" "$lib/xwpad"
  sudo install -m755 xwpad-run xwpad-audio "$lib/"
  sudo install -m755 xwpadctl "$root/apps/tray/target/release/xwpad-tray" \
    "$root/apps/devgui/target/release/xwpad-dev" "$bin/"
  [ -f /etc/xwpad/names.conf ] || sudo install -m644 names.conf /etc/xwpad/names.conf
  [ -f /etc/xwpad/xwpad.conf ] || sudo install -m644 xwpad.conf /etc/xwpad/xwpad.conf
  sudo install -m644 "${system_services[@]}" "$units/"
  udev_rules | sudo tee /etc/udev/rules.d/90-xwpad.rules >/dev/null
  install -Dm644 xwpad-audio.service "$user_units/xwpad-audio.service"
  install -Dm644 xwpad-tray.desktop "$autostart/xwpad-tray.desktop"
  install -Dm644 xwpad-tray.desktop "$applications/xwpad-tray.desktop"
  install -Dm644 xwpad-dev.desktop "$applications/xwpad-dev.desktop"
}

start_services() {
  sudo systemctl daemon-reload
  systemctl --user daemon-reload
  sudo udevadm control --reload
  sudo systemctl enable -q "${system_services[@]}"
  sudo systemctl restart xwpad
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
    echo "Installed. Pair a controller with: xwpadctl pair"
    echo "GNOME shows the tray icon only with the AppIndicator extension."
    ;;
  *)
    echo "Usage: $0 [--uninstall]" >&2
    exit 2
    ;;
esac
