# Installation on Windows

Windows support is **experimental**. Pairing, inputs, rumble and battery level worked on Windows 11 with an
earlier version. The current version builds, and its offline tests pass under Wine, but it has not been tried on Windows
with a controller yet. There are no ready-made downloads, so you need to build xwpad yourself.

## 1. Build

### With MSYS2

Install [MSYS2](https://www.msys2.org), open the **UCRT64** shell and run:

```sh
pacman -S git mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,pkgconf,libusb,mbedtls,rust}
git clone https://github.com/LimitlessGreen/xwpad.git
cd xwpad
git submodule update --init
cmake -S . -B build-win -G Ninja
cmake --build build-win --target xwpad
cargo build --release --manifest-path apps/devgui/Cargo.toml    # optional developer view
```

### Cross-compile on Linux

```sh
sudo apt install mingw-w64 ninja-build cmake pkg-config curl zstd
scripts/fetch-windows-sysroot.sh ~/xwpad-sysroot
cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DWIN_SYSROOT=$HOME/xwpad-sysroot
cmake --build build-win --target xwpad
```

Both ways put everything you need into `build-win/package`. The CMake step applies a small
[patch](../patches/devourer-winusb-zlp.patch) to the devourer submodule, without which sending fails under WinUSB.

## 2. Install the drivers

1. **ViGEmBus** provides the virtual gamepad: `winget install ViGEm.ViGEmBus`. The driver is no longer developed by its
   author, but still works.
2. **WinUSB** gives xwpad access to the adapter. Start [Zadig](https://zadig.akeo.ie), enable *Options → List All
   Devices*, select the adapter (for example "802.11n NIC", USB ID `0B05 17D2`) and install WinUSB.
   For an adapter other than the ASUS USB-AC56, also set its USB ID in the environment variables `XWPAD_VID` and
   `XWPAD_PID`.

> [!WARNING]
> Check the USB ID before you replace a driver. The adapter cannot be used for Wi-Fi afterwards. To undo this, uninstall
> the device in Device Manager together with its driver and plug it in again.

## 3. Run

Start `xwpad.exe`. It shows an icon in the notification area with pairing, battery level, switching off and *Start at
sign-in*. Remove the controller from the Bluetooth settings if it was used that way before.

## Headset output

Windows cannot create an audio device without a driver. xwpad therefore captures the sound of an existing output device
and sends it to the controller. A virtual cable such as [VB-CABLE](https://vb-audio.com/Cable/) works best. Select the
device in [`audio.conf`](configuration.md#windows); the default output is used otherwise.

## Limitations

- Games see an Xbox 360 controller through XInput, which has no trigger motors and no Share button.
- XInput supports four controllers.
- The adapter sometimes fails to start after a restart of xwpad. Unplug it and plug it in again.
