#!/bin/sh
# Units in /etc would hide those of the package, and the old program would keep running.
if [ -e /usr/local/lib/xwpad/xwpad ]; then
  echo "xwpad was installed with packaging/linux/install.sh before. Please remove that version first:" >&2
  echo "  packaging/linux/install.sh --uninstall" >&2
  echo "Your settings and paired controllers are kept." >&2
  exit 1
fi
