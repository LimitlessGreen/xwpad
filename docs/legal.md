# Legal notes

This page summarises what the authors found out. It is not legal advice.

## Interoperability

xwpad is an independent implementation for using controllers you own with your own computer. It contains no Microsoft code,
firmware, keys or certificates. The session key of the encrypted link is negotiated with the controller, using the public
key that the controller itself presents. xwpad does not read or modify controller firmware and does not give access to games
or other protected content.

The protocol knowledge comes from published sources:

- [xone](https://github.com/dlundqvist/xone), a GPL-licensed Linux driver
- [MS-GIPUSB](https://learn.microsoft.com/openspecs/windows_protocols/ms-gipusb/), Microsoft's specification of the Gaming
  Input Protocol
- [public notes](https://gist.github.com/devkid/4b3bd50760504d1b93ea684cfd3ed895) on the radio link
- observation of our own devices

Microsoft may hold patents on parts of the protocol. We are not aware of a patent promise that explicitly covers MS-GIPUSB.
Consider this before using xwpad in a product.

## Radio regulations

xwpad turns the Wi-Fi adapter into a small access point. **You are responsible for operating it within the rules of your
country.**

- By default, only channels 36 to 48 (5150–5250 MHz) can be used. In the EU, this range is essentially limited to indoor
  use at up to 200 mW EIRP.
- Channels 149 to 165 are subject to different rules, which often exclude this kind of use. They are locked by default.
- xwpad waits for other Wi-Fi traffic before it transmits. On the RTL8814AU, the additional detection of non-Wi-Fi energy
  is switched off, as in the Linux kernel driver, because the adapter would otherwise never transmit.
- xwpad does not raise the transmit power. An antenna with a higher gain than the original one can still exceed the limit.

For Germany, see the general assignment of the Bundesnetzagentur for WLAN in the 5 GHz range (Vfg. 136/2022).

## Distribution

The complete program is under GPL-2.0-only because it includes devourer, see [THIRD_PARTY.md](../THIRD_PARTY.md). If you pass on
binaries, you must also provide the complete corresponding source: this repository, the exact commits of the submodules and,
the patches in `patches/`.

## Trademarks

Xbox, Xbox Series X|S and Windows are trademarks of the Microsoft group of companies. They are used only to describe
compatibility.
