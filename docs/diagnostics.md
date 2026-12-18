# Diagnostics interface

xwpad listens on `127.0.0.1:47820` for the developer view and for scripts. `XWPAD_DIAG_PORT` changes the port, `0` disables the
interface. Up to 8 clients can connect. The format may change between versions.

```sh
nc 127.0.0.1 47820 | head -n 1 | jq .
```

## Output

About 60 JSON objects per second, one per line:

| Field | Content |
|---|---|
| `t` | uptime in seconds |
| `radio` | channel, pairing mode, counters, `delivery_us` (adapter to service) and `air` (channel load, noise, foreign traffic) |
| `pads` | one object per used slot |
| `log` | messages since the previous line |

The most important fields of a slot:

| Field | Content |
|---|---|
| `slot`, `id`, `name`, `mac` | identity |
| `linked`, `idle_ms` | link state, time since the last frame |
| `rssi`, `snr`, `evm`, `rate` | signal of the last frame, per antenna |
| `auth`, `key`, `enc` | authentication and encryption |
| `battery`, `headset`, `info` | battery, audio format, device details |
| `pad` | buttons, triggers, sticks |
| `inputs_hz`, `gap_max_ms` | input packets per second, longest gap between two of them |
| `lat_us` | time from receiving a frame to writing the gamepad event |

Latencies are measured inside the service and do not include the radio link.

## Commands

One command per line. The same commands, except `motors`, are accepted by the FIFO `/run/xwpad/command` on Linux.

| Command | Effect |
|---|---|
| `pair`, `pair off` | start or end pairing mode |
| `off [ID]` | switch off one or all controllers |
| `motor-test`, `test-tone` | test motors or headsets |
| `motors <slot> <lt> <rt> <left> <right>` | set the motors, 0–100 each |
| `channel <n>` | change the channel immediately |
| `csa <n>` | change the channel with an 802.11h announcement |
| `ie <9 hex bytes or ->` | override bytes of the vendor element, for experiments |

There is no authentication: every local user can read inputs and send commands.
