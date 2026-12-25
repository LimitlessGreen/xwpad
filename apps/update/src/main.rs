// SPDX-License-Identifier: GPL-2.0-or-later
//! xwpad-update: looks for a newer release of xwpad and installs it. Used by the xwpad window, the tray icons, xwpadctl and,
//! on Linux, by xwpad-update.timer.
mod release;
#[cfg_attr(windows, path = "windows.rs")]
#[cfg_attr(not(windows), path = "linux.rs")]
mod system;

use release::Version;
use std::process::ExitCode;

type Result<T> = std::result::Result<T, String>;

const USAGE: &str = "Usage: xwpad-update COMMAND

  check         look for a newer version; prints it and exits with 10 if there is one
  install       install the newest version
  status        print the installed version, the mode and package|manual, separated by tabs
                manual: this kind of installation cannot update itself
  mode MODE     what happens in the background: off, notify or install (install: only on Linux)
  auto          one check in the background according to the mode; exits with 10 to announce a version";

const AVAILABLE: u8 = 10;

#[derive(Clone, Copy, PartialEq, Debug)]
enum Mode {
    Off,
    Notify,
    Install,
}

impl Mode {
    const ALL: [(Mode, &str); 3] = [(Mode::Off, "off"), (Mode::Notify, "notify"), (Mode::Install, "install")];

    fn parse(text: &str) -> Option<Self> {
        Self::ALL.iter().find(|(_, name)| *name == text).map(|(mode, _)| *mode)
    }

    fn name(self) -> &'static str {
        Self::ALL.iter().find(|(mode, _)| *mode == self).expect("every mode has a name").1
    }

    /// From the content of update.conf. Unknown values must not lead to an installation nobody asked for.
    fn from_config(text: &str) -> Self {
        let value = text.lines().rev().find_map(|l| l.trim().strip_prefix("mode="));
        value.and_then(|v| Self::parse(v.trim())).unwrap_or(Mode::Notify)
    }
}

fn check() -> Result<u8> {
    match release::newer()? {
        Some(r) => {
            println!("{}", r.version);
            Ok(AVAILABLE)
        }
        None => {
            eprintln!("xwpad {} is up to date", Version::current());
            Ok(0)
        }
    }
}

fn install() -> Result<u8> {
    match release::newer()? {
        Some(r) => system::install(&r)?,
        None => eprintln!("xwpad {} is up to date", Version::current()),
    }
    Ok(0)
}

fn auto() -> Result<u8> {
    let mode = system::mode();
    if mode == Mode::Off {
        system::announce(None);
        return Ok(0);
    }
    let newer = match release::newer() {
        Ok(newer) => newer,
        Err(e) => {
            // Being offline is normal, the next check follows soon.
            eprintln!("{e}");
            return Ok(0);
        }
    };
    let Some(r) = newer else {
        system::announce(None);
        return Ok(0);
    };
    if mode == Mode::Install && !system::in_use() {
        match system::install(&r) {
            Ok(()) => return Ok(0),
            Err(e) => eprintln!("{e}"),
        }
    }
    system::announce(Some(r.version));
    Ok(AVAILABLE)
}

fn set_mode(name: &str) -> Result<u8> {
    let mode = Mode::parse(name).ok_or("The mode must be off, notify or install")?;
    system::set_mode(mode)?;
    Ok(0)
}

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let args: Vec<&str> = args.iter().map(String::as_str).collect();
    let result = match args[..] {
        ["check"] => check(),
        ["install"] => install(),
        ["auto"] => auto(),
        ["mode", name] => set_mode(name),
        ["status"] => {
            let kind = if system::installable().is_ok() { "package" } else { "manual" };
            println!("{}\t{}\t{kind}", Version::current(), system::mode().name());
            Ok(0)
        }
        #[cfg(windows)]
        ["install-elevated"] => system::install_elevated(),
        ["-h" | "--help" | "help"] => {
            println!("{USAGE}");
            Ok(0)
        }
        _ => {
            eprintln!("{USAGE}");
            Ok(2)
        }
    };
    match result {
        Ok(code) => code.into(),
        Err(e) => {
            eprintln!("{e}");
            ExitCode::FAILURE
        }
    }
}

#[cfg(test)]
mod tests {
    use super::Mode;

    #[test]
    fn reads_the_mode() {
        assert_eq!(Mode::from_config("# comment\nmode=install\n"), Mode::Install);
        assert_eq!(Mode::from_config("mode=off"), Mode::Off);
        assert_eq!(Mode::from_config(""), Mode::Notify);
        assert_eq!(Mode::from_config("mode=always\n"), Mode::Notify);
    }
}
