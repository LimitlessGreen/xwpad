// SPDX-License-Identifier: GPL-2.0-or-later
//! Updates of xwpad. The work is done by xwpad-update (apps/update).
use crate::adapter::exe_dir;
use std::path::PathBuf;
use std::process::{Command, Output, Stdio};

/// What happens in the background: name for xwpad-update and text for the window.
pub const MODES: &[(&str, &str)] = &[
    ("notify", "Tell me about updates"),
    #[cfg(unix)]
    ("install", "Install updates automatically"),
    ("off", "Do not look for updates"),
];

#[derive(Clone, Default, PartialEq, Debug)]
pub struct Status {
    pub version: String,
    pub mode: String,
    pub installable: bool,
    pub newer: Option<String>,
}

fn helper() -> PathBuf {
    if cfg!(windows) {
        return exe_dir().join("xwpad-update.exe"); // asks for administrator rights itself
    }
    // pkexec compares the path with the polkit policy, so it must not contain "..".
    let path = std::env::var_os("XWPAD_UPDATE_TOOL")
        .map(PathBuf::from)
        .unwrap_or_else(|| exe_dir().join("../lib/xwpad/xwpad-update"));
    path.canonicalize().unwrap_or(path)
}

fn run(privileged: bool, args: &[&str]) -> Result<Output, String> {
    let mut c = if privileged && cfg!(unix) {
        let mut c = Command::new("pkexec");
        c.arg(helper());
        c
    } else {
        Command::new(helper())
    };
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    c.args(args).stdin(Stdio::null()).output().map_err(|e| format!("Cannot start xwpad-update: {e}"))
}

fn change(args: &[&str]) -> Result<(), String> {
    let out = run(true, args)?;
    if out.status.success() {
        return Ok(());
    }
    // 126: the password dialog was closed
    if cfg!(unix) && out.status.code() == Some(126) {
        return Err("Cancelled.".into());
    }
    let text = String::from_utf8_lossy(&out.stderr).trim().to_owned();
    Err(if text.is_empty() { format!("The update failed ({})", out.status) } else { text })
}

fn parse(status: &str) -> Option<Status> {
    let mut f = status.trim_end().split('\t');
    let (version, mode, kind) = (f.next()?, f.next()?, f.next()?);
    Some(Status { version: version.into(), mode: mode.into(), installable: kind == "package", newer: None })
}

/// None if xwpad-update is missing, for example when running from the source tree.
pub fn status() -> Option<Status> {
    parse(&String::from_utf8_lossy(&run(false, &["status"]).ok()?.stdout))
}

/// The newest version if it is newer than this one. Being offline is no reason to bother the user.
pub fn check() -> Option<String> {
    let out = run(false, &["check"]).ok()?;
    (out.status.code() == Some(10)).then(|| String::from_utf8_lossy(&out.stdout).trim().to_owned())
}

pub fn install() -> Result<(), String> {
    change(&["install"])
}

pub fn set_mode(mode: &str) -> Result<(), String> {
    change(&["mode", mode])
}

#[cfg(test)]
mod tests {
    #[test]
    fn parses_status() {
        let s = super::parse("0.2.0\tnotify\tpackage\r\n").unwrap();
        assert_eq!((s.version.as_str(), s.mode.as_str(), s.installable), ("0.2.0", "notify", true));
        assert!(!super::parse("0.2.0\toff\tmanual\n").unwrap().installable);
        assert_eq!(super::parse(""), None);
    }
}
