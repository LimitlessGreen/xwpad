#!/bin/sh
# Nothing is started on a first installation: the user chooses the adapter in xwpad-app.
[ -d /run/systemd/system ] || exit 0
systemctl daemon-reload || true
systemctl --global enable xwpad-audio.service >/dev/null 2>&1 || true
if [ -n "$(/usr/lib/xwpad/xwpad-adapter chosen)" ]; then
  systemctl try-restart xwpad.service || true # an update
else
  echo "Open xwpad from the application menu to choose the Wi-Fi adapter and to pair a controller."
fi
