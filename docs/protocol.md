# Protocol notes

A summary of how the implementation works. The code is the reference; "measured" marks our own observations with an ASUS
USB-AC56. Sources are listed in [Legal notes](legal.md#interoperability).

## Layers

```
GIP packets (inputs, rumble, audio, authentication)
AES-CCMP, after authentication
802.11 data frames
Xbox-specific beacon and pairing, 5 GHz, 20 MHz channels
```

## Beacon and pairing

The access point sends a beacon with a Microsoft vendor element (OUI `00:50:f2`, type `0x11`). It contains:

- a flag that pairing is possible
- three bytes that presumably name fallback channels
- the current channel

Outside pairing mode, only controllers that already know the access point connect. The beacon is sent at 6 Mbit/s so that
every controller can decode it.

## Link

- The controller sends input packets about every 8 ms and sleeps in between. Data for it must follow directly after one of
  its packets. Measured: 10 of 10 frames were acknowledged this way, 2 of 10 otherwise.
- Without any frame from the access point for about 0.5 s, the controller reassociates and **continues with the old key**.
  Only a new association resets the encryption.
- After a lost connection, the controller looks on channels 48 and 149–165 first and on 36–44 only after about 3 s (measured).
- A channel change interrupts the link for at least 1.47 s (measured). The 802.11h channel switch announcement does not
  shorten this.

## GIP

Each packet has a command, an option byte with flags and the device number, a sequence number and a length of variable size.
Device 0 is the gamepad, device 1 the headset. Long packets are split into chunks and acknowledged.

| Command | Meaning |
|---|---|
| `0x01` | acknowledgement |
| `0x02` | announcement: vendor, product, firmware |
| `0x03` | status: connection, battery |
| `0x04` | identification: descriptor with classes, commands and formats |
| `0x05` | power: on, off, reset |
| `0x06` | authentication |
| `0x07` | Xbox button |
| `0x08` | audio control |
| `0x09` | rumble |
| `0x1e` | extended: serial number, capabilities |
| `0x20` | inputs |
| `0x60` | audio data |

## Authentication and encryption

Without authentication the controller sends inputs, but ignores rumble. The handshake resembles TLS 1.2:

1. Both sides exchange random values.
2. They agree on a secret. Version 1 uses RSA with the public key from the certificate that the controller sends, version 2
   uses ECDH on P-256.
3. Both sides confirm the transcript with a checksum.
4. The session key is derived with the TLS pseudorandom function and SHA-256.

Data frames are then encrypted with AES-CCMP, as in WPA2.

xwpad does not check whether the certificate of the controller was issued by Microsoft. `src/core/gip_auth.h` lists all
messages, and `tests/crypto_test.cpp` contains a simulated controller for both versions.

## Rumble

Command `0x09` carries a motor mask and one value from 0 to 100 for each of left trigger, right trigger, left (strong) and right
(weak). A command lasts for about 2.5 s, so longer rumble is repeated.

## Headset audio

1. The headset announces itself as device 1 and lists its audio formats.
2. xwpad proposes one, the controller accepts it or answers with another one. Known: 48 kHz stereo and 24 kHz mono.
3. xwpad sends one packet with 8 ms of PCM data every 8 ms.

Two to three percent of the packets are lost at the first attempt (measured), mostly because the controller is already asleep
again. xwpad keeps 16 ms of audio in reserve in the controller, which leaves enough time to send them again.
