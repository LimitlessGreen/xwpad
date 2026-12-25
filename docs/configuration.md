# Configuration

xwpad works without any configuration.

## Names

Create a line with ID and name for each controller, then restart xwpad:

```
a1b2 Black
c3d4 Living room
```

The file is `/etc/xwpad/names.conf` on Linux and `%ProgramData%\xwpad\names.conf` on Windows.

## Environment variables

On Linux, set them in `/etc/xwpad/xwpad.conf` and apply them with `sudo systemctl restart xwpad`.

| Variable | Default | Meaning |
|---|---|---|
| `XWPAD_CHANNELS` | `48,36,40,44` | channels to choose from at startup, in order of preference |
| `XWPAD_ALLOW_ALL_CHANNELS` | unset | `1` unlocks channels outside 36–48, see below |
| `XWPAD_VID`, `XWPAD_PID` | unset | USB ID of the adapter (hexadecimal), set by [choosing the adapter](installation-linux.md#choosing-the-adapter) |
| `XWPAD_DIAG_PORT` | `47820` | local port of the [diagnostics interface](diagnostics.md), `0` disables it |

For experiments and debugging:

| Variable | Meaning |
|---|---|
| `XWPAD_RATE` | data rate, for example `12M` or `MCS7` (default `6M`) |
| `XWPAD_BEACON_CAND` | three hexadecimal bytes for the vendor element of the beacon |
| `XWPAD_DUMP_AUDIO` | file that receives the audio sent to a headset, see [tools](development.md#tools) |
| `XWPAD_DUMP_DIR` | directory that receives raw device descriptors |

## Channels

At startup, xwpad listens on every channel of the list for 0.3 seconds and takes the quietest one. Channel 48 wins a tie
because controllers find it fastest after a lost connection. `xwpad -c N` selects a fixed channel.

Only channels 36, 40, 44 and 48 are enabled by default. Controllers also know channels 149 to 165, but their use is
restricted in many countries. Set `XWPAD_ALLOW_ALL_CHANNELS=1` only if you have checked that the channel, transmit power
and place of use are permitted where you are. See [Legal notes](legal.md#radio-regulations).

## Files

### Linux

| Path | Content |
|---|---|
| `/etc/xwpad/names.conf` | names |
| `/etc/xwpad/xwpad.conf` | environment variables for the service |
| `/etc/xwpad/update.conf` | `mode=notify`, `install` or `off`, see [Updates](installation-linux.md#updates) |
| `/run/xwpad-update/available` | newer version, exists only if there is one |
| `/var/log/xwpad-update.log` | output of the package manager during the last update |
| `/run/xwpad/command` | command FIFO used by `xwpadctl` |
| `/run/xwpad/<id>.connected` | slot and name while connected |
| `/run/xwpad/<id>.battery` | level (0–3), type and name |
| `/run/xwpad/<id>`, `<id>.format` | audio FIFO and its format |
| `/run/xwpad/pairing` | exists while pairing mode is active |

### Windows

All files are in `%ProgramData%\xwpad`:

| File | Content |
|---|---|
| `names.conf` | names |
| `audio.conf` | output device to capture, as ID (or `*` for all) and part of the device name: `a1b2 CABLE Input` |
| `xwpad.log` | messages, unless started from a console |

`%LocalAppData%\xwpad\update.conf` contains `mode=off` if xwpad does not look for updates.
