#!/bin/sh
# deb: "remove"; rpm: number of versions left (0 = removal); Arch calls this only when removing.
case ${1:-0} in
  upgrade | deconfigure | failed-upgrade | 1) exit 0 ;;
esac
[ -d /run/systemd/system ] || exit 0
systemctl disable --now xwpad.service xwpad-resume.service xwpad-standby.service >/dev/null 2>&1 || true
systemctl stop xwpad-update.timer >/dev/null 2>&1 || true
systemctl --global disable xwpad-audio.service >/dev/null 2>&1 || true
pkill -x xwpad-tray || true
pkill -x xwpad-audio || true # the helpers in running sessions, they clean up after themselves
