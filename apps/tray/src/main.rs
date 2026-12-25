// SPDX-License-Identifier: GPL-2.0-or-later
//! xwpad-tray: tray icon (StatusNotifierItem over D-Bus) with connected controllers, battery level, pairing and power-off.
//! Reads /run/xwpad/<id>.connected ("slot name") and <id>.battery ("level kind name") and sends commands through the
//! FIFO /run/xwpad/command. Low-battery warnings come from xwpad-audio. XWPAD_RUN replaces /run/xwpad for testing.
use ksni::blocking::TrayMethods;
use ksni::menu::{StandardItem, SubMenu};
use ksni::{MenuItem, Tray};
use std::collections::BTreeMap;
use std::fs::{self, OpenOptions};
use std::io::Write;
use std::os::unix::fs::OpenOptionsExt;
use std::os::unix::process::CommandExt;
use std::path::PathBuf;
use std::time::Duration;

const LEVELS: [&str; 4] = ["≈10%", "≈40%", "≈70%", "100%"];

#[derive(Clone, PartialEq, Debug)]
struct Pad {
    slot: u32,
    name: String,
    battery: String,
}

#[derive(Clone, PartialEq, Default, Debug)]
struct State {
    running: bool,
    pairing: bool,
    pads: BTreeMap<String, Pad>,
    update: Option<String>, // version announced by xwpad-update.service
} // ID -> controller

fn run() -> PathBuf {
    std::env::var_os("XWPAD_RUN").map(PathBuf::from).unwrap_or_else(|| "/run/xwpad".into())
}

fn read_state() -> State {
    let d = run();
    let mut z = State {
        running: d.join("command").exists(),
        pairing: d.join("pairing").exists(),
        pads: BTreeMap::new(),
        update: announced_update(),
    };
    let Ok(dir) = fs::read_dir(&d) else { return z };
    for e in dir.flatten() {
        let n = e.file_name().to_string_lossy().into_owned();
        let Some(id) = n.strip_suffix(".connected") else { continue };
        let Ok(t) = fs::read_to_string(e.path()) else { continue };
        let Some((slot, name)) = t.trim().split_once(' ') else { continue };
        let Ok(slot) = slot.parse() else { continue };
        let battery = fs::read_to_string(d.join(format!("{id}.battery")))
            .ok()
            .and_then(|a| {
                let mut w = a.split_whitespace();
                let s: usize = w.next()?.parse().ok()?;
                Some(format!("{} {}", w.next()?, LEVELS[s.min(3)]))
            })
            .unwrap_or_default();
        z.pads.insert(id.into(), Pad { slot, name: name.trim().into(), battery });
    }
    z
}

fn announced_update() -> Option<String> {
    let path = std::env::var_os("XWPAD_UPDATE").map(PathBuf::from);
    let path = path.unwrap_or_else(|| "/run/xwpad-update/available".into());
    fs::read_to_string(path).ok().map(|v| v.trim().to_owned()).filter(|v| !v.is_empty())
}

/// Tells about each version only once, not again after every start.
fn notify_update(version: &str) {
    let dir = std::env::var_os("XDG_STATE_HOME")
        .map(PathBuf::from)
        .or_else(|| Some(PathBuf::from(std::env::var_os("HOME")?).join(".local/state")));
    let Some(dir) = dir.map(|d| d.join("xwpad")) else { return };
    let file = dir.join("notified-update");
    if fs::read_to_string(&file).is_ok_and(|v| v == version) {
        return;
    }
    let _ = fs::create_dir_all(&dir).and_then(|()| fs::write(&file, version));
    notify(&format!("xwpad {version} is available"), "Open xwpad to install the update");
}

/// After an update, this process still runs the old program, whose file was replaced.
fn restart_if_replaced() {
    let Ok(path) = fs::read_link("/proc/self/exe") else { return };
    let Some(path) = path.to_str().and_then(|p| p.strip_suffix(" (deleted)")) else { return };
    if fs::exists(path).unwrap_or(false) {
        let error = std::process::Command::new(path).exec(); // only returns on failure
        eprintln!("xwpad-tray: cannot restart: {error}");
    }
}

fn notify(title: &str, text: &str) {
    let _ = notify_rust::Notification::new()
        .appname("xwpad")
        .summary(title)
        .body(text)
        .icon("input-gaming")
        .show();
}

fn command(t: &str) -> bool {
    // O_NONBLOCK: without a reader (xwpad not running) open fails at once instead of blocking
    let ok = OpenOptions::new()
        .write(true)
        .custom_flags(libc_nonblock())
        .open(run().join("command"))
        .and_then(|mut f| f.write_all(format!("{t}\n").as_bytes()))
        .is_ok();
    if !ok {
        open("xwpad-app"); // explains what is missing
    }
    ok
}

fn open(program: &str) {
    match std::process::Command::new(program).spawn() {
        // Wait in the background, otherwise a zombie process remains.
        Ok(mut child) => drop(std::thread::spawn(move || child.wait())),
        Err(_) => notify(&format!("{program} is missing"), "Please install xwpad again"),
    }
}
const fn libc_nonblock() -> i32 {
    0o4000
} // O_NONBLOCK on Linux

struct TrayIcon {
    state: State,
}

fn item(label: &str, enabled: bool, f: impl Fn(&mut TrayIcon) + Send + 'static) -> MenuItem<TrayIcon> {
    StandardItem { label: label.into(), enabled, activate: Box::new(f), ..Default::default() }.into()
}

impl Tray for TrayIcon {
    fn id(&self) -> String {
        "xwpad".into()
    }
    fn title(&self) -> String {
        "xwpad".into()
    }
    fn icon_name(&self) -> String {
        "input-gaming".into()
    }
    fn category(&self) -> ksni::Category {
        ksni::Category::Hardware
    }
    fn tool_tip(&self) -> ksni::ToolTip {
        let text = match (self.state.running, self.state.pads.len()) {
            (false, _) => "xwpad is not running".into(),
            (_, 0) => "no controller connected".into(),
            (_, n) => format!("{n} connected"),
        };
        ksni::ToolTip { title: "xwpad".into(), description: text, ..Default::default() }
    }
    fn menu(&self) -> Vec<MenuItem<Self>> {
        let (running, pads) = (self.state.running, !self.state.pads.is_empty());
        let mut m = vec![item("Open xwpad…", true, |_| open("xwpad-app")), MenuItem::Separator];
        if let Some(version) = &self.state.update {
            m.insert(1, item(&format!("Update to {version}…"), true, |_| open("xwpad-app")));
        }
        if !running {
            m.push(item("xwpad is not running", false, |_| {}));
        } else if !pads {
            m.push(item("No controller connected", false, |_| {}));
        }
        let mut sorted: Vec<_> = self.state.pads.iter().collect();
        sorted.sort_by_key(|(_, p)| p.slot);
        for (id, p) in sorted {
            let id = id.clone();
            let label = if p.battery.is_empty() {
                format!("{}: {}", p.slot, p.name)
            } else {
                format!("{}: {} – {}", p.slot, p.name, p.battery)
            };
            m.push(
                SubMenu {
                    label,
                    submenu: vec![item("Switch off", true, move |_| {
                        command(&format!("off {id}"));
                    })],
                    ..Default::default()
                }
                .into(),
            );
        }
        m.push(MenuItem::Separator);
        if self.state.pairing {
            m.push(item("Stop pairing", running, |_| {
                command("pair off");
            }));
        } else {
            m.push(item("Pair a controller…", running, |_| {
                if command("pair") {
                    notify(
                        "Ready to pair for 2 minutes",
                        "Hold the pair button on the controller for 3 seconds",
                    );
                }
            }));
        }
        m.push(item("Switch all off", running && pads, |_| {
            command("off");
        }));
        m.push(item("Motor test", running && pads, |_| {
            command("motor-test");
        }));
        m.push(item("Test tone", running && pads, |_| {
            command("test-tone");
        }));
        m.push(MenuItem::Separator);
        m.push(item("Developer view…", true, |_| {
            open("xwpad-dev");
        }));
        m.push(item("Close tray icon", true, |_| std::process::exit(0)));
        m
    }
}

fn main() {
    let mut old = read_state();
    // assume_sni_available: at login the panel (on GNOME the AppIndicator extension) may start after us
    let h = match (TrayIcon { state: old.clone() }).assume_sni_available(true).spawn() {
        Ok(h) => h,
        Err(e) => {
            eprintln!("xwpad-tray: no tray available: {e}");
            std::process::exit(1)
        }
    };
    if let Some(version) = &old.update {
        notify_update(version);
    }
    loop {
        std::thread::sleep(Duration::from_secs(2));
        restart_if_replaced();
        let new = read_state();
        if new == old {
            continue;
        }
        for (id, p) in &new.pads {
            if !old.pads.contains_key(id) {
                notify(&format!("Controller {} connected", p.name), &format!("Slot {}", p.slot));
            }
        }
        for (id, p) in &old.pads {
            if !new.pads.contains_key(id) {
                notify(&format!("Controller {} disconnected", p.name), "");
            }
        }
        if let Some(version) = new.update.as_ref().filter(|v| old.update.as_ref() != Some(v)) {
            notify_update(version);
        }
        let state = new.clone();
        h.update(move |t| t.state = state);
        old = new;
    }
}
