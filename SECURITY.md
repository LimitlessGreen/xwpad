# Security policy

## Reporting a vulnerability

Please do not open a public issue. Use *Report a vulnerability* on the *Security* tab of the GitHub repository. Only the
latest version receives fixes.

## Security model

- **Privileges:** on Linux, the service runs as root because it accesses USB and uinput. It processes radio frames from
  anyone in range, so errors in parsing received frames are security relevant.
- **Local users** can read inputs through the diagnostics interface on `127.0.0.1` and send commands. Set
  `XWPAD_DIAG_PORT=0` on shared computers.
- **Pairing mode** accepts any controller in range. It ends after one controller or 2 minutes.
- <a id="updates"></a>**Updates** are installed with administrator rights. xwpad only accepts a newer version whose list of
  checksums is signed with the key in `packaging/update-key.pub`. The secret key is not stored on GitHub. To look for updates,
  xwpad downloads that list from GitHub. It sends nothing about you or your computer, but GitHub sees your IP address, as with
  every download. This can be [switched off](docs/installation-linux.md#updates).
- **The radio link** is encrypted after authentication, but xwpad does not verify the identity of a controller.
