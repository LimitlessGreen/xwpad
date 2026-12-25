# xwpad

[![CI](https://github.com/LimitlessGreen/xwpad/actions/workflows/ci.yml/badge.svg)](https://github.com/LimitlessGreen/xwpad/actions/workflows/ci.yml)
[![License: GPL v2](https://img.shields.io/badge/license-GPL--2.0-blue.svg)](LICENSE)

Use Xbox One and Xbox Series controllers over their native radio link with an ordinary USB Wi-Fi adapter, without the
dedicated wireless dongle. xwpad runs entirely in userspace on Linux and, experimentally, on Windows.

It is not tied to one dongle: two Wi-Fi chips work so far, and more are within reach. One adapter has 16 controller slots,
twice as many as the official one supports. [More about the potential](#why-an-ordinary-wi-fi-adapter)

![Developer view with demo data](docs/images/developer-view.png)

## Features

- Several controllers on one adapter (16 slots, tested with two)
- Rumble, including the trigger motors through the test tools
- Headset output through the 3.5 mm jack, offered as a PipeWire device on Linux
- Battery level, pairing and power-off from the tray or the command line
- Developer view with inputs, latency, radio statistics and motor tests

## Why an ordinary Wi-Fi adapter?

| | Xbox Wireless Adapter | xwpad |
|---|---|---|
| Controllers on one adapter | [up to 8](https://www.microsoft.com/en-us/d/xbox-wireless-adapter-for-windows/91dqrb97l130) | 16 slots, tested with two |
| Hardware | one dedicated dongle | ordinary Wi-Fi adapters, two chips tested so far |
| Software | closed driver for Windows | open source, in userspace, for Linux and experimentally Windows |

There is room for much more:

- **More adapters.** [devourer](https://github.com/OpenIPC/devourer), the driver underneath, also supports newer chips such
  as the RTL8812BU, RTL8812CU and RTL8812EU, and Wi-Fi 6 chips such as the RTL8832CU. xwpad does not build or support them
  yet, but the radio code is separate from the controller code.
- **More controllers.** 16 is a constant in the code, not a limit of the radio protocol we know of. How many work well at
  the same time is still to be measured. Headset audio needs far more airtime than inputs and will set the limit first.
- **More insight.** Because everything runs in userspace, latency, signal and losses of every controller are visible.

Do you have another adapter or a pile of controllers? [Test results](docs/adapters.md) are the most useful contribution right
now.

## Getting started

You need a controller with Xbox radio (Xbox One or Xbox Series) and a USB Wi-Fi adapter with one of the
[supported chips](#supported-adapters).

1. **Download** the file for your system from the [latest release](https://github.com/LimitlessGreen/xwpad/releases/latest):

   | System | File | How to install it |
   |---|---|---|
   | Windows 10/11 (experimental) | `xwpad-…-setup.exe` | open it, see [the note about the warning](docs/installation-windows.md#install) |
   | Ubuntu 22.04+, Debian 13+, Mint | `xwpad_…_amd64.deb` | open it, or `sudo apt install ./xwpad_*.deb` |
   | Fedora | `xwpad-….x86_64.rpm` | open it, or `sudo dnf install ./xwpad-*.rpm` |
   | Arch Linux | `xwpad-…-x86_64.pkg.tar.zst` | `sudo pacman -U xwpad-*.pkg.tar.zst` |

2. **Open xwpad** from the application menu, plug in the adapter and click *Use this adapter*.
3. Click **Pair a controller** and follow the two steps in the window. From then on, switching the controller on is enough.

![The xwpad window](docs/images/app.png)

xwpad tells you when there is a new version and installs it with one click
([Linux](docs/installation-linux.md#updates), [Windows](docs/installation-windows.md#updates)).

While xwpad uses the adapter, it cannot be used for Wi-Fi. *Give adapter back to Wi-Fi* undoes this.

## Supported adapters

| Chip | Status | Tested with |
|---|---|---|
| Realtek RTL8812AU | works on Linux, experimental on Windows | ASUS USB-AC56 (`0b05:17d2`) |
| Realtek RTL8814AU | works on Linux, starts on Windows, not tried there with a controller | one adapter with the USB ID `0bda:8813` |
| Realtek RTL8811AU, RTL8821AU | untested, may work: they share the driver code of the RTL8812AU | – |

xwpad recognizes [these USB IDs](packaging/adapters.txt) and shows matching adapters by itself. Other chips, including the
Wi-Fi cards built into most computers, are not supported. Please
[report](https://github.com/LimitlessGreen/xwpad/issues/new/choose) what works for you.

## Documentation

| For users | For developers |
|---|---|
| [Installation on Linux](docs/installation-linux.md) | [Architecture](docs/architecture.md) |
| [Installation on Windows](docs/installation-windows.md) | [Protocol notes](docs/protocol.md) |
| [Usage](docs/usage.md) | [Diagnostics interface](docs/diagnostics.md) |
| [Configuration](docs/configuration.md) | [Development](docs/development.md) |
| [Troubleshooting](docs/troubleshooting.md) | [Adapter notes](docs/adapters.md) |
| | [Contributing](CONTRIBUTING.md) |

## Status

xwpad is young software and has been tested with very little hardware. Reports about other adapters and controllers are
welcome. Known gaps: headset audio can crackle when the radio link is weak, there is no microphone input, and games cannot
address the trigger motors yet.

## License and legal

The combined program is distributed under the [GNU GPL, version 2](LICENSE). See [THIRD_PARTY.md](THIRD_PARTY.md) for
components and their licenses, and [Legal notes](docs/legal.md) for radio regulations and interoperability.

xwpad is an unofficial project for using your own controllers. It is not affiliated with, endorsed by or supported by
Microsoft. Xbox is a trademark of the Microsoft group of companies.
