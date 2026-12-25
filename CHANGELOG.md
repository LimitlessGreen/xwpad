# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow
[Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.2.0] - 2026-12-25

### Added

- Developer view: overview of all controllers side by side (`--overview`)
- Updates: xwpad looks for new versions, shows them in the window and the tray icon, and installs them with one click, or
  automatically on Linux. Only signed versions are installed.
- `xwpadctl update`

### Fixed

- Developer view: a motor test now stops at once when another controller is selected

## [0.1.0] - 2026-12-18

### Added

- Xbox One and Series controllers over the RTL8812AU and RTL8814AU: pairing, inputs, rumble, authentication and encryption
- Up to 16 slots, automatic choice of the quietest channel
- Headset output, battery level, switching off, motor test
- Linux: systemd service, PipeWire devices, `xwpadctl`, tray icon
- Windows (experimental): virtual gamepad through ViGEmBus, audio through WASAPI loopback, notification area icon
- Packages for Debian, Ubuntu, Fedora and Arch Linux, and an installer for Windows
- Window for choosing the adapter and pairing; on Windows, no other tool is needed to change the driver
- Developer view and diagnostics interface
