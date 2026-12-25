// SPDX-License-Identifier: GPL-2.0-or-later
//! Choosing the Wi-Fi adapter. The work is done by a helper with the same commands and output on both systems:
//! packaging/linux/xwpad-adapter and "xwpad.exe adapter" (src/windows/adapter.cpp).
use std::path::PathBuf;
use std::process::{Command, Stdio};

#[derive(Clone, PartialEq, Debug)]
pub struct Adapter {
    pub id: String,
    pub key: String, // identifies the device for "use", also among identical adapters on Windows
    pub chip: String,
    pub tested: bool,
    pub chosen: bool,
    pub online: bool,
    pub name: String,
}

fn parse(text: &str) -> Vec<Adapter> {
    text.lines()
        .filter_map(|l| {
            let mut f = l.trim_end().split('\t');
            let (id, chip, tested, state, name) = (f.next()?, f.next()?, f.next()?, f.next()?, f.next()?);
            Some(Adapter {
                id: id.into(),
                key: f.next().unwrap_or(id).into(),
                chip: chip.into(),
                tested: tested == "tested",
                chosen: state == "chosen",
                online: state == "online",
                name: name.into(),
            })
        })
        .collect()
}

pub fn exe_dir() -> PathBuf {
    std::env::current_exe().ok().and_then(|p| p.parent().map(PathBuf::from)).unwrap_or_default()
}

#[cfg(unix)]
fn helper() -> PathBuf {
    std::env::var_os("XWPAD_ADAPTER_TOOL")
        .map(PathBuf::from)
        .unwrap_or_else(|| exe_dir().join("../lib/xwpad/xwpad-adapter"))
}

#[cfg(unix)]
fn command(privileged: bool) -> Command {
    // pkexec compares the path with the polkit policy, so it must not contain "..".
    let helper = helper().canonicalize().unwrap_or_else(|_| helper());
    if privileged {
        let mut c = Command::new("pkexec");
        c.arg(helper);
        c
    } else {
        Command::new(helper)
    }
}

#[cfg(windows)]
fn command(_privileged: bool) -> Command {
    use std::os::windows::process::CommandExt;
    const CREATE_NO_WINDOW: u32 = 0x0800_0000;
    let mut c = Command::new(exe_dir().join("xwpad.exe")); // asks for administrator rights itself
    c.arg("adapter").creation_flags(CREATE_NO_WINDOW);
    c
}

fn run(privileged: bool, args: &[&str]) -> Result<String, String> {
    let out = command(privileged)
        .args(args)
        .stdin(Stdio::null())
        .output()
        .map_err(|e| format!("Cannot start the adapter helper: {e}"))?;
    // On Windows, the helper may ask for a restart although it succeeded.
    let notice = cfg!(windows) && privileged && !out.stderr.is_empty();
    if out.status.success() && !notice {
        return Ok(String::from_utf8_lossy(&out.stdout).into_owned());
    }
    // 126: the password dialog was closed
    if cfg!(unix) && privileged && out.status.code() == Some(126) {
        return Err("Cancelled.".into());
    }
    let text = String::from_utf8_lossy(&out.stderr).trim().to_owned();
    Err(if text.is_empty() { format!("The adapter helper failed ({})", out.status) } else { text })
}

pub fn list() -> Result<Vec<Adapter>, String> {
    run(false, &["list"]).map(|t| parse(&t))
}

pub fn choose(key: &str) -> Result<(), String> {
    run(true, &["use", key])?;
    #[cfg(unix)]
    start_session();
    Ok(())
}

pub fn release() -> Result<(), String> {
    run(true, &["release"]).map(drop)
}

pub fn spawn(program: &str) -> Result<(), String> {
    let path = exe_dir().join(if cfg!(windows) { format!("{program}.exe") } else { program.into() });
    let mut child = Command::new(&path)
        .stdin(Stdio::null())
        .spawn()
        .map_err(|e| format!("Cannot start {}: {e}", path.display()))?;
    std::thread::spawn(move || child.wait());
    Ok(())
}

/// Starts what otherwise only starts at the next sign-in.
#[cfg(unix)]
fn start_session() {
    let _ = Command::new("systemctl").args(["--user", "start", "xwpad-audio.service"]).status();
    // Only our own: other users may be signed in as well.
    use std::os::unix::fs::MetadataExt;
    let uid = std::fs::metadata("/proc/self").map(|m| m.uid().to_string()).unwrap_or_default();
    let running = Command::new("pgrep").args(["-x", "-u", &uid, "xwpad-tray"]).stdout(Stdio::null()).status();
    if running.is_ok_and(|s| !s.success()) {
        let _ = spawn("xwpad-tray");
    }
}

/// On Windows, there is no service: xwpad.exe runs in the session of the user.
#[cfg(windows)]
pub fn start_session() {
    let _ = spawn("xwpad");
}

#[cfg(test)]
mod tests {
    #[test]
    fn device_key_is_optional() {
        let l = super::parse("a:b\tc\ttested\tfree\tn\tUSB\\X\\1\na:b\tc\ttested\tfree\tn\n");
        assert_eq!((l[0].key.as_str(), l[1].key.as_str()), ("USB\\X\\1", "a:b"));
    }

    #[test]
    fn parses_helper_output() {
        let l = super::parse("0bda:8813\tRTL8814AU\ttested\tonline\tRealtek NIC\r\nbroken line\n");
        assert_eq!(l.len(), 1);
        assert!(l[0].tested && l[0].online && !l[0].chosen);
        assert_eq!((l[0].id.as_str(), l[0].name.as_str()), ("0bda:8813", "Realtek NIC"));
    }
}
