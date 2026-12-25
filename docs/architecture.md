# Architecture

xwpad acts as the access point that controllers expect. devourer drives the Wi-Fi adapter through libusb, the core speaks
the controller protocol, and a thin platform layer connects it to the operating system.

```mermaid
flowchart LR
  C[Controllers] <-- 5 GHz --> A[RTL8812AU / RTL8814AU]
  A <-- libusb --> D[devourer]
  D <--> R[Radio]
  R <--> H[Hub]
  H <--> K[Controller × 16]
  K <--> P[Platform]
  P <--> G[uinput / ViGEmBus]
  P <--> S[PipeWire / WASAPI]
  H --> T[Diag]
  T <-- "TCP, localhost" --> V[xwpad-dev]
```

## Source tree

| Path | Content |
|---|---|
| `src/core/radio` | beacon, channel selection, transmit queue, transmit reports, radio survey |
| `src/core/hub` | assigns frames to controllers, slots, pairing mode, cleanup |
| `src/core/controller` | one controller: link, GIP, encryption, delivery |
| `src/core/gip_auth` | authentication handshake |
| `src/core/headset` | audio format negotiation and packets |
| `src/core/crypto` | the few primitives needed, based on the PSA API of Mbed TLS |
| `src/core/devinfo` | parses device descriptors for diagnostics |
| `src/core/diag` | [diagnostics interface](diagnostics.md) |
| `src/core/platform.h` | interface to the operating system |
| `src/linux`, `src/windows` | `main`, gamepad and audio source for each platform |
| `apps/tray` | Linux tray icon (Rust) |
| `apps/devgui` | developer view (Rust, egui) |
| `apps/update` | finds, checks and installs updates (Rust) |
| `packaging/linux` | service, udev rule, installer, `xwpadctl` |
| `third_party` | devourer and ViGEmClient as submodules |

`src/core` does not depend on an operating system. `Radio` knows nothing about controllers beyond the frames it carries.

## Threads

| Thread | Work |
|---|---|
| receive | all received frames: decryption, GIP, authentication, audio timing, inputs to the gamepad |
| transmit (`Radio::pump`) | beacon, queue, channel changes, survey |
| gamepad | every 4 ms: create gamepads, collect rumble |
| main | link state, pairing mode |
| commands, diagnostics | user requests, handed over through atomics or locked queues |

Inputs are written to the gamepad directly from the receive thread to keep the latency low.

## Delivery

Controllers sleep between their packets, which arrive about every 8 ms. Anything sent outside this window is lost. The
core therefore keeps outgoing packets in a queue per controller and sends them as an immediate answer to a received packet:

1. Lost packets first, as reported by the adapter. They are sent again unchanged, up to three times.
2. Then commands such as rumble and authentication.
3. Then audio, one packet at a time. The next one waits for the report of the previous one, so that packets cannot overtake
   each other. The firmware of the RTL8814AU reports only about 17 ms after a packet, which is too late for this. There,
   audio is sent without waiting, and a lost packet may arrive after its successor.
4. A keep-alive if nothing else is due. Controllers reconnect if they hear nothing for about 0.5 seconds.

The *More Data* bit keeps the controller awake while more is waiting.

## Design decisions

- **Userspace driver.** No kernel module is needed and the core is portable. In return, xwpad needs exclusive access to the
  adapter.
- **Mbed TLS through the PSA API.** Its license is compatible with GPL-2.0, and the API is the same in versions 2.28 and 3.x.
- **Processes talk through simple interfaces.** A FIFO, small status files and JSON lines keep the tray icon, the command line
  tool and the developer view independent of the service.
