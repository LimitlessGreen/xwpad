# Usage

## Pairing

Pair each controller once:

1. Click *Pair a controller* in the xwpad window or the tray menu, or run `xwpadctl pair`.
2. Switch the controller on and hold its pair button for 3 seconds, until the Xbox button flashes quickly.

Pairing mode ends after one controller or after 2 minutes. `xwpadctl pair off` ends it early. From then on, switching the
controller on is enough. Pairing it with a console or another dongle replaces the pairing with xwpad.

## IDs, names and slots

- The **ID** is the last four digits of the controller's radio address, for example `a1b2`. It never changes.
- The **name** is the ID unless you [choose another one](configuration.md#names).
- The **slot** follows the order in which controllers connect.

A gamepad appears when its controller connects. It stays for 2 minutes after a disconnect, so that games survive a battery
change.

## Commands (Linux)

| Command | Effect |
|---|---|
| `xwpadctl status` | list connected controllers with their battery level |
| `xwpadctl pair` / `pair off` | start or end pairing mode |
| `xwpadctl off [ID]` | switch off one controller or all of them |
| `xwpadctl motor-test` | run all motors in turn |
| `xwpadctl test-tone` | play a tone on all connected headsets |
| `xwpadctl adapter` | list supported adapters, see [Choosing the adapter](installation-linux.md#choosing-the-adapter) |
| `xwpadctl channel N` | move to another radio channel |
| `xwpadctl update` | install the newest version, see [Updates](installation-linux.md#updates) |

On Windows, the same functions are in the menu of the notification area icon, except for the channel.

## Battery

Controllers report only four levels, shown as ≈10%, ≈40%, ≈70% and 100%. A notification appears once when the battery is
almost empty.

Controllers are switched off when the computer shuts down or goes to standby.

## Headset

Plug a headset into the 3.5 mm jack. On Linux, an output device named after the controller appears after a moment; select
it like any other. On Windows, see [Headset output](installation-windows.md#headset-output).

The controller decides between 48 kHz stereo and 24 kHz mono. Some headsets are only offered mono. The microphone is not
supported yet.

## Developer view

`xwpad-dev` shows inputs, latency, radio statistics, device details and messages, and can test every motor separately. Start
it from the tray menu, or try it without hardware: `xwpad-dev --demo`.

**All controllers** above the slots shows every controller side by side, with inputs, battery, input rate, largest gap, signal
and headset. The border of a card lights up while its controller is used. Click a card for the details. `xwpad-dev --overview`
starts in this view, `--demo 8` shows eight made-up controllers.

## The service (Linux)

```sh
journalctl -u xwpad -f          # messages
sudo systemctl stop xwpad       # stop, the adapter can be used for Wi-Fi again
sudo systemctl start xwpad
```
