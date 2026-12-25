#!/bin/sh
case ${1:-0} in
  upgrade | failed-upgrade | abort-install | abort-upgrade | disappear | 1) exit 0 ;;
esac
rm -f /etc/udev/rules.d/90-xwpad.rules /var/log/xwpad-update.log
rm -rf /run/xwpad-update
[ "${1:-}" != purge ] || rm -rf /etc/xwpad
[ -d /run/systemd/system ] || exit 0
systemctl daemon-reload || true
udevadm control --reload || true
