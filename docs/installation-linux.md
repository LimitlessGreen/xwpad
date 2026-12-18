# Installation on Linux

## Requirements

- A USB adapter with a [supported chip](../README.md#supported-adapters), for example RTL8812AU or RTL8814AU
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

### Using another adapter

xwpad looks for the ASUS USB-AC56 (`0b05:17d2`) by default. For another adapter with a
[supported chip](../README.md#supported-adapters):

1. Find its USB ID with `lsusb`, for example `0bda:8813` for an RTL8814AU.
2. Set it in `/etc/xwpad/xwpad.conf`:

   ```sh
   XWPAD_VID=0bda
   XWPAD_PID=8813
   ```

3. Run `packaging/linux/install.sh` again. It restarts the service and sets up the automatic start for this adapter.

Paired controllers reconnect through the new adapter without pairing again.

## Run without installing

```sh
cmake -S . -B build -G Ninja && cmake --build build
packaging/linux/xwpad-run -p -v
```

`-p` starts in pairing mode, `-v` prints statistics. Press Ctrl+C to stop; the adapter is then returned to its kernel
driver. `/etc/xwpad/xwpad.conf` is not read here. For another adapter, put its USB ID in front of the command:

```sh
XWPAD_VID=0bda XWPAD_PID=8813 packaging/linux/xwpad-run -p -v
```

## Uninstall

```sh
packaging/linux/install.sh --uninstall
```

Your settings in `/etc/xwpad` are kept.
