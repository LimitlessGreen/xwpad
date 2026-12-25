# Development

## Build and test

```sh
git submodule update --init
cmake -S . -B build -G Ninja
cmake --build build                  # service and tests
cmake --build build --target check   # run the tests
```

| Option | Default | Meaning |
|---|---|---|
| `XWPAD_BUILD_TESTS` | `ON` | build the tests |
| `XWPAD_SANITIZE` | `ON` | build the tests with address and undefined behaviour sanitizers |

Use the `check` target instead of plain `ctest`, which would also list the tests of devourer.

The Rust apps are independent of CMake:

```sh
cargo build --release --manifest-path apps/tray/Cargo.toml
cargo build --release --manifest-path apps/devgui/Cargo.toml
cargo build --release --manifest-path apps/update/Cargo.toml
```

## Tests

| Test | Content |
|---|---|
| `selftest` | protocol, delivery, audio and diagnostics without radio |
| `crypto_test` | published test vectors, complete handshakes with a simulated controller |

Neither needs hardware. Changes to radio timing must also be tried with a real controller.

## Style

- C++: `clang-format` with the settings in `.clang-format`. CI uses version 18.
- Rust: `cargo fmt`, and `cargo clippy` without warnings.
- Shell: `shellcheck` without warnings.
- Comments explain why, not what. Mark measured values as such.

## Tools

| Tool | Purpose |
|---|---|
| `xwpad -v -l FILE` | statistics, log of all radio frames |
| `tools/gamepad-test.py 10 [ID]` | rumble and input events through the virtual gamepad |
| `tools/channel-switch-test.py 36` | duration of the interruption during a channel change |
| `tools/analyze-audio-dump.py FILE` | find discontinuities in a recording made with `XWPAD_DUMP_AUDIO` |

Frame logs contain radio addresses and can contain frames from other networks. Do not attach them to public issues without
checking them.

## Packages and releases

`scripts/build-linux-packages.sh` and `scripts/build-windows-installer.sh` build the packages into `dist/`. Pushing a tag such as
`v0.2.0`, which has to match the version in `CMakeLists.txt`, makes the release workflow build everything and create a
**draft** release. Try the files, then sign and publish the draft:

```sh
scripts/publish-release.sh 0.2.0
```

Do not publish it on GitHub by hand: without the signature, installed copies do not find the update. The script needs the
secret key that belongs to `packaging/update-key.pub`. **Keep a backup of it.** If it is lost, installed copies cannot update
themselves to a version with another key, and every user has to install that one by hand.

### Trying updates

`XWPAD_UPDATE_URL` and `XWPAD_UPDATE_KEY`, set while building, replace the source of updates and the public key. Build two
versions with the scripts above, for example `build-linux-packages.sh 0.2.0` and `0.2.1`, and serve the files of the newer one
under `latest/download/` and `download/v0.2.1/`, together with `SHA256SUMS` and its signature made with a test key.

## Porting to another platform

Implement the interfaces in `src/core/platform.h` (gamepad, audio source, names, battery) and a `main` function.
`src/linux` is the smaller example.

## Updating devourer

1. Check out the new commit in `third_party/devourer`.
2. Check that the patches in `patches/` still apply by configuring a Linux and a Windows build.
3. Run the tests, then try pairing, rumble and audio with a real controller.
4. Update the commit in `THIRD_PARTY.md`.
