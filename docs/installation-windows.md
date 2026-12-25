# Installation on Windows

Windows support is **experimental**. Pairing, inputs, rumble and battery level worked on Windows 11 with an earlier version.
With the current version, the installer, the choice of the adapter and the start of the radio were tested on Windows 11, but
not yet a controller.

## Install

1. Download `xwpad-…-setup.exe` from the [latest release](https://github.com/LimitlessGreen/xwpad/releases/latest) and open it.
2. Windows may show *Windows protected your PC*, because the installer has no paid code signature. Check that you downloaded
   it from the page above, then click *More info* and *Run anyway*.
3. At the end, the xwpad window opens. Plug in the adapter, click *Use this adapter* and allow the change.
4. Click *Pair a controller* and follow the steps. Remove the controller from the Bluetooth settings if it was used that way
   before.

xwpad then shows an icon in the notification area and starts when you sign in, which you can switch off in its menu.

### What the installer changes

- It installs xwpad and, unless it is already there, the driver [ViGEmBus](https://github.com/nefarius/ViGEmBus) 1.22.0,
  which provides the virtual gamepads. The driver is signed but no longer developed by its author.
- *Use this adapter* gives the adapter the driver **WinUSB**, which is part of Windows. Tools such as Zadig are not needed. The
  adapter cannot be used for Wi-Fi until you click *Restore Wi-Fi driver*.

Uninstalling xwpad in the Windows settings restores the Wi-Fi driver. ViGEmBus stays, because other programs may use it, and
can be uninstalled separately.

### Updates

xwpad looks for a new version every six hours and tells you about it. Open xwpad and click *Update now*. Windows asks for
permission, then xwpad closes, updates itself and opens again. To switch this off, select *Do not look for updates* at the
bottom of the window. Only [signed](../SECURITY.md#updates) versions are installed.

Version 0.1.0 cannot update itself. Download the new installer and open it; the adapter and paired controllers are kept.

### In a terminal

xwpad is not in the search path, so change to its directory first. The prompt may return before the output appears.

```bat
cd "C:\Program Files\xwpad"
xwpad adapter list
xwpad adapter use 0bda:8813
xwpad adapter release
```

With two identical adapters, pass the last column of the list to `adapter use`, in quotation marks.

## Headset output

Windows cannot create an audio device without a driver. xwpad therefore captures the sound of an existing output device
and sends it to the controller. A virtual cable such as [VB-CABLE](https://vb-audio.com/Cable/) works best. Select the
device in [`audio.conf`](configuration.md#windows); the default output is used otherwise.

## Limitations

- Games see an Xbox 360 controller through XInput, which has no trigger motors and no Share button.
- XInput supports four controllers.
- The adapter sometimes fails to start after a restart of xwpad. Unplug it and plug it in again.

## Build it yourself

On Linux, this builds the same installer as the releases:

```sh
sudo apt install mingw-w64 nsis ninja-build cmake pkg-config curl zstd
rustup target add x86_64-pc-windows-gnu
scripts/fetch-windows-sysroot.sh ~/xwpad-sysroot
WIN_SYSROOT=~/xwpad-sysroot scripts/build-windows-installer.sh
```

On Windows, install [MSYS2](https://www.msys2.org), open the **UCRT64** shell and run:

```sh
pacman -S git mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,pkgconf,libusb,mbedtls,rust}
git clone https://github.com/LimitlessGreen/xwpad.git
cd xwpad
git submodule update --init
cmake -S . -B build-win -G Ninja
cmake --build build-win --target xwpad
cargo build --release --manifest-path apps/devgui/Cargo.toml
cargo build --release --manifest-path apps/update/Cargo.toml
```

Copy `xwpad-app.exe`, `xwpad-dev.exe` and `xwpad-update.exe` next to `xwpad.exe` in `build-win/package`. ViGEmBus has to be
installed separately. The CMake step applies a small [patch](../patches/devourer-winusb-zlp.patch) to the devourer submodule,
without which sending fails under WinUSB.
