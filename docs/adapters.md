# Adapter notes

What has been tested with which adapter, and what we learned on the way. Please add your own results.

## Test results

All tests on Linux with Xbox One S controllers. "Missing" counts audio packets that a second Wi-Fi card did not see on the
air; a few of them may have been missed by that card.

| | RTL8812AU (ASUS USB-AC56) | RTL8814AU (`0bda:8813`) |
|---|---|---|
| Pairing a new controller | works | not tested |
| Reconnecting a paired controller | works | works, also one paired through the other adapter |
| Buttons, sticks, triggers | works | works |
| All four motors | works | works |
| Headset audio, 48 kHz stereo | works, occasional crackles | works, no crackles heard |
| Missing audio packets, one controller | 48 of 636 (some only late) | 4 of 2246 |
| Two controllers at once | works | not tested |
| Windows | experimental | not tested |

## RTL8814AU

The driver needed several corrections, kept in `patches/devourer-rtl8814au.patch` and `src/core/radio.cpp`:

- **Firmware start:** the adapter needs time after power-on, and the DMA engine for the firmware has to be enabled first.
- **Never sending:** the default energy detection threshold marked the channel as always busy.
- **Dropped, repeated and stuck packets:** the link table of the transmit buffer was started with the wrong bit (bit 16 instead
  of bit 0 of register `0x0208`). Single packets went out, but as soon as packets queued up, some were lost although
  the adapter reported them as delivered. In the end, it stopped sending altogether. A load test without a controller went
  from 2 to 150 of 150 packets.
- **Late transmit reports:** they arrive about 17 ms after the packet, also with the setup of the Linux driver. We found no
  setting that changes this. Audio therefore does not wait for them.
- **Transmit reports** have their own format, and the retry limit has to be set in a register as well.

## RTL8812AU

Audio packets sent within about 8 ms after a beacon are often missing or one wake-up late, which is once per 102.4 ms. This
may explain occasional crackles. A higher data rate does not help. The RTL8814AU does not show this. Not solved yet.

## Measuring

- The adapter's own statistics are not enough: they showed no losses while a quarter of the packets was missing. Record the
  air with a second Wi-Fi card in monitor mode, and USB with `usbmon`, and compare.
- If xwpad is killed instead of stopped, the adapter keeps sending beacons. Controllers then try to connect to it and do not
  find the running xwpad. Plug the adapter in again.
