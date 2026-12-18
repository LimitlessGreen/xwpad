# Troubleshooting

Look at the messages first: `journalctl -u xwpad -e` on Linux, `%ProgramData%\xwpad\xwpad.log` on Windows.

## The adapter does not appear in the xwpad window

- Only adapters with a [supported chip](../README.md#supported-adapters) are shown. `lsusb` on Linux or the Device Manager on
  Windows shows the USB ID.
- Try another USB port, without a hub.
- On Linux, see [Choosing the adapter](installation-linux.md#choosing-the-adapter) for an ID that is not in the list.

## The adapter no longer works for Wi-Fi

This is expected while xwpad uses it. Click *Give adapter back to Wi-Fi* (Windows: *Restore Wi-Fi driver*) in the xwpad
window. If the network does not come back, unplug the adapter and plug
it in again.

## The controller does not pair

- Hold the small pair button, not the Xbox button, until the light flashes quickly.
- Move closer, and keep the adapter away from USB 3 devices. A short extension cable often helps.
- On Windows, remove the controller from the Bluetooth settings.
- Try another channel, for example `xwpadctl channel 36`.

## The controller disconnects or reacts with a delay

Open `xwpad-dev` and look at *Channel load* and *Largest gap*. Gaps well above 8 ms point to a poor radio link: shorten the
distance or choose a quieter channel.

After a channel change or restart, controllers need between 1.5 and several seconds to come back.

## Inputs work, but there is no rumble

Controllers ignore rumble until authentication has finished. Run `xwpadctl motor-test`. If nothing happens, switch the
controller off and on again and look for authentication messages.

## No headset device

- Check the messages for "headset detected".
- On Linux, check the helper: `systemctl --user status xwpad-audio`.
- Plug the headset in again after the controller has connected.

## Headset audio crackles

Lost packets are sent again, but a weak link loses too many of them. Move closer to the adapter or place it in direct line
of sight, for example with an extension cable. `xwpad-dev` shows the signal and the lost audio packets of each controller.

## The tray icon is missing

GNOME needs the AppIndicator extension. `xwpad-tray` can be started from a terminal to see its messages.

## Reporting a problem

Please include the adapter with its USB ID, the controller model, your operating system and the messages from startup on.
Radio addresses and serial numbers identify your devices; replace them if you prefer.
