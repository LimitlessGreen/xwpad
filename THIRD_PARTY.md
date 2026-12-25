# Third-party components

The source files of xwpad are licensed under GPL-2.0-or-later, as stated in each file. devourer contains code under
GPL-2.0-only, so **the combined program `xwpad` is distributed under GPL-2.0-only**.

## Linked into xwpad

| Component | License | Use |
|---|---|---|
| [devourer](https://github.com/OpenIPC/devourer) at `ae18ffe12653` | GPL-2.0, includes code by Realtek | Wi-Fi driver; patched for the RTL8814AU and for Windows, see `patches/` |
| [libusb](https://libusb.info) | LGPL-2.1-or-later | USB access, linked dynamically |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) | Apache-2.0 or GPL-2.0-or-later, used under the GPL | cryptography |
| [ViGEmClient](https://github.com/nefarius/ViGEmClient) at `b66d02d57e32` | MIT, © Benjamin Höglinger-Stelzer | virtual gamepad, Windows only |

Windows builds also link the runtime libraries of GCC and MinGW-w64 statically. Their licenses permit this.

The releases include the source packages of Mbed TLS and, for Windows, libusb.

## Derived code

| Origin | License | Files |
|---|---|---|
| [xone](https://github.com/dlundqvist/xone), © Severin von Wnuck-Lipinski and contributors | GPL-2.0-or-later | `src/core/controller.*`, `gip_auth.*`, `headset.*` |

## Apps

`xwpad-tray`, `xwpad-app`, `xwpad-dev` and `xwpad-update` are separate programs under GPL-2.0-or-later. They use Rust crates under permissive licenses
(mainly MIT and Apache-2.0); `Cargo.lock` lists them. Because some crates are only available under Apache-2.0, binaries of
`xwpad-app` and `xwpad-dev` are distributed under GPL version 3 or later.

## Included in the Windows installer

[ViGEmBus](https://github.com/nefarius/ViGEmBus) 1.22.0, © Nefarius Software Solutions e.U., BSD-3-Clause. The installer
contains the original signed setup program and its license. It is a separate program.

## Drivers that are not part of xwpad

WinUSB is part of Windows. Virtual audio cables have their own terms.
