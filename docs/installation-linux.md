# Installation on Linux

## Requirements

- A USB adapter with the RTL8812AU chip
- A C++20 compiler, CMake 3.20 or newer, Ninja, libusb 1.0 and Mbed TLS (2.28 or 3.x)
- Rust 1.88 or newer for the tray icon and the developer view
- systemd; PipeWire with `pactl` for headset output; `notify-send` for battery warnings

On Ubuntu and Debian:

```sh
sudo apt install git cmake ninja-build g++ pkg-config libusb-1.0-0-dev libmbedtls-dev \
  pulseaudio-utils libnotify-bin
```

The Rust packages of most distributions are too old. Install it with [rustup](https://rustup.rs), on Ubuntu 24.04 and newer
with `sudo apt install rustup && rustup default stable`.

## Get the source

```sh
git clone https://github.com/LimitlessGreen/xwpad.git
cd xwpad
git submodule update --init
```

Leave out `--recursive`: the nested submodules are large and not needed.

## Install

```sh
packaging/linux/install.sh
```

Run the script as your normal user. It builds everything, asks for `sudo` where needed and sets up:

| Component | Location |
|---|---|
| Service `xwpad` and its helpers | `/usr/local/lib/xwpad`, `/etc/systemd/system` |
| `xwpadctl`, `xwpad-tray`, `xwpad-dev` | `/usr/local/bin` |
| Settings | `/etc/xwpad` |
| Start when the adapter is plugged in | `/etc/udev/rules.d/90-xwpad.rules` |
| Headset output devices | user service `xwpad-audio` |

The service starts with the computer and when the adapter is plugged in, and restarts after standby. To update, pull the
new version, run `git submodule update` and start the script again.

GNOME shows the tray icon only with the AppIndicator extension, which Ubuntu includes.

### Using an adapter with another USB ID

Set `XWPAD_VID` and `XWPAD_PID` in `/etc/xwpad/xwpad.conf` and change both IDs in `/etc/udev/rules.d/90-xwpad.rules`.
Only adapters with the RTL8812AU chip can work.

## Run without installing

```sh
cmake -S . -B build -G Ninja && cmake --build build
packaging/linux/xwpad-run -p -v
```

`-p` starts in pairing mode, `-v` prints statistics. Press Ctrl+C to stop; the adapter is then returned to its kernel
driver.

## Uninstall

```sh
packaging/linux/install.sh --uninstall
```

Your settings in `/etc/xwpad` are kept.
