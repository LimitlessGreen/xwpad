# Installation on Linux

## Packages

Download the package for your distribution from the [latest release](https://github.com/LimitlessGreen/xwpad/releases/latest)
and open it, or install it in a terminal:

```sh
sudo apt install ./xwpad_*_amd64.deb            # Ubuntu 22.04 or newer, Debian 13 or newer, Linux Mint
sudo dnf install ./xwpad-*.x86_64.rpm           # Fedora
sudo pacman -U xwpad-*-x86_64.pkg.tar.zst       # Arch Linux
```

Then open **xwpad** from the application menu, choose the adapter and pair a controller. Headset output needs PipeWire.

To remove xwpad, use the package manager, for example
`sudo apt remove xwpad`.

If you installed xwpad from source before, remove that version first with `packaging/linux/install.sh --uninstall`. Settings
and paired controllers are kept.

### Updates

xwpad looks for a new version every six hours and tells you about it. *Update now* in the xwpad window or `xwpadctl update`
installs it with the package manager. Controllers are disconnected for a few seconds.

Below the buttons in the window, you can choose what happens instead:

| In the window | In a terminal | Effect |
|---|---|---|
| Tell me about updates | `sudo xwpadctl update mode notify` | the default |
| Install updates automatically | `sudo xwpadctl update mode install` | installs new versions while no controller is connected |
| Do not look for updates | `sudo xwpadctl update mode off` | no connections to GitHub in the background |

Only [signed](../SECURITY.md#updates) versions are installed. Version 0.1.0 cannot update itself: install the newer package
the same way as the first one. This also works for every other version.

xwpad cannot update itself on systems that are updated as a whole image, such as Fedora Silverblue or Bazzite. Replace the
package with `rpm-ostree` there. xwpad has not been tested on these systems.

GNOME shows the tray icon only with the AppIndicator extension, which Ubuntu includes. The xwpad window works without it.

## Choosing the adapter

xwpad does not take an adapter without being asked, because it might be the one that connects the computer to the internet.
The only exception: updating an installation from source that used the ASUS USB-AC56 (`0b05:17d2`) by default keeps it.
Choose the adapter in the xwpad window or in a terminal:

```sh
xwpadctl adapter                  # list supported adapters that are plugged in
xwpadctl adapter use 0bda:8813    # use this one
xwpadctl adapter release          # stop xwpad and use the adapter for Wi-Fi again
```

From then on, xwpad starts with the computer and when the adapter is plugged in, and restarts after standby. Paired
controllers reconnect through another adapter without pairing again.

An adapter whose USB ID is not in the [list](../packaging/adapters.txt) can be tried by setting `XWPAD_VID` and `XWPAD_PID` in
`/etc/xwpad/xwpad.conf` and running `xwpadctl adapter use` with the same ID. Please report if it works.

## Install from source

You need a C++20 compiler, CMake 3.20 or newer, Ninja, libusb 1.0, Mbed TLS (2.28 or 3.x), Rust 1.88 or newer and systemd. On
Ubuntu and Debian:

```sh
sudo apt install git cmake ninja-build g++ pkg-config libusb-1.0-0-dev libmbedtls-dev \
  pulseaudio-utils libnotify-bin
sudo apt install rustup && rustup default stable   # Ubuntu 22.04: install it from https://rustup.rs instead
git clone https://github.com/LimitlessGreen/xwpad.git
cd xwpad
git submodule update --init # without --recursive: the nested submodules are large and not needed
packaging/linux/install.sh
```

Run the script as your normal user. It builds everything, asks for `sudo` where needed and installs to `/usr/local`. To update,
pull the new version, run `git submodule update` and start the script again. `packaging/linux/install.sh --uninstall` removes
it and keeps your settings in `/etc/xwpad`.

## Run without installing

```sh
cmake -S . -B build -G Ninja && cmake --build build
packaging/linux/xwpad-run -p -v
```

`-p` starts in pairing mode, `-v` prints statistics. Press Ctrl+C to stop; the adapter is then returned to its kernel
driver. The chosen adapter is used, or the only supported one that is plugged in. To use another one, put its USB ID in front
of the command:

```sh
XWPAD_VID=0bda XWPAD_PID=8813 packaging/linux/xwpad-run -p -v
```
