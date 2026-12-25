// SPDX-License-Identifier: GPL-2.0-or-later
//! Installs the package of the distribution, so that the package manager stays in charge.
use crate::release::{Release, Version};
use crate::{Mode, Result};
use std::fs::{self, File};
use std::os::unix::fs::MetadataExt;
use std::path::Path;
use std::process::{Command, Stdio};

const CONFIG: &str = "/etc/xwpad/update.conf";
const CACHE: &str = "/var/cache/xwpad-update"; // only root can write to /var/cache
const LOG: &str = "/var/log/xwpad-update.log";
const ANNOUNCEMENT: &str = "/run/xwpad-update/available"; // read by xwpad-tray

#[derive(Clone, Copy, Debug)]
pub enum Package {
    Deb,
    Rpm,
    Arch,
}

fn succeeds(program: &str, args: &[&str]) -> bool {
    Command::new(program).args(args).output().is_ok_and(|o| o.status.success())
}

fn installed_package() -> Option<Package> {
    // dpkg also knows removed packages whose settings were kept.
    let deb = Command::new("dpkg-query").args(["-W", "-f", "${Status}", "xwpad"]).output();
    if deb.is_ok_and(|o| o.stdout.ends_with(b" installed")) {
        Some(Package::Deb)
    } else if succeeds("rpm", &["-q", "xwpad"]) {
        Some(Package::Rpm)
    } else if succeeds("pacman", &["-Q", "xwpad"]) {
        Some(Package::Arch)
    } else {
        None
    }
}

fn file_name(package: Package, v: Version) -> String {
    match package {
        Package::Deb => format!("xwpad_{v}-1_amd64.deb"),
        Package::Rpm => format!("xwpad-{v}-1.x86_64.rpm"),
        Package::Arch => format!("xwpad-{v}-1-x86_64.pkg.tar.zst"),
    }
}

fn command(package: Package, file: &Path) -> Command {
    let (program, args): (_, &[&str]) = match package {
        Package::Deb => (
            "apt-get",
            // Waits for another package manager, and keeps settings the user has changed.
            &["install", "-y", "-o", "DPkg::Lock::Timeout=300", "-o", "Dpkg::Options::=--force-confold"],
        ),
        Package::Rpm => ("dnf", &["install", "-y"]),
        Package::Arch => ("pacman", &["-U", "--noconfirm"]),
    };
    let mut c = Command::new(program);
    c.args(args).arg(file).env("DEBIAN_FRONTEND", "noninteractive").env("LC_ALL", "C.UTF-8");
    c
}

fn need_root() -> Result<()> {
    let root = fs::metadata("/proc/self").is_ok_and(|m| m.uid() == 0);
    if root { Ok(()) } else { Err("This needs root, for example: sudo xwpadctl update".into()) }
}

/// How to install an update, or why this is not possible.
pub fn installable() -> Result<Package> {
    let package = installed_package().ok_or(
        "xwpad was installed from source. Pull the new version and run packaging/linux/install.sh again.",
    )?;
    if Path::new("/run/ostree-booted").exists() {
        return Err("This system is updated as a whole image. Download the new package and install it with rpm-ostree.".into());
    }
    Ok(package)
}

pub fn install(release: &Release) -> Result<()> {
    let package = installable()?;
    need_root()?;
    let _ = fs::remove_dir_all(CACHE);
    fs::create_dir(CACHE).map_err(|e| format!("Cannot create {CACHE}: {e}"))?;
    let result = release
        .download(&file_name(package, release.version), Path::new(CACHE))
        .and_then(|file| run(command(package, &file)));
    let _ = fs::remove_dir_all(CACHE);
    result?;
    announce(None);
    eprintln!("xwpad {} was installed", release.version);
    Ok(())
}

fn run(mut c: Command) -> Result<()> {
    // Into a file instead of a pipe: the package manager must be able to finish even if the window that started us is closed.
    let log = File::create(LOG).map_err(|e| format!("Cannot create {LOG}: {e}"))?;
    let errors = log.try_clone().map_err(|e| e.to_string())?;
    let program = c.get_program().to_string_lossy().into_owned();
    let status = c.stdin(Stdio::null()).stdout(log).stderr(errors).status();
    let status = status.map_err(|e| format!("Cannot start {program}: {e}"))?;
    if status.success() {
        return Ok(());
    }
    let text = fs::read(LOG).unwrap_or_default();
    let text = String::from_utf8_lossy(&text);
    let last: Vec<&str> = text.lines().rev().take(5).collect();
    let last: Vec<&str> = last.into_iter().rev().collect();
    Err(format!("{program} could not install the update, see {LOG}:\n{}", last.join("\n")))
}

/// An update restarts xwpad, which interrupts all controllers for some seconds.
pub fn in_use() -> bool {
    let Ok(dir) = fs::read_dir("/run/xwpad") else { return false };
    dir.flatten().any(|e| e.file_name().to_string_lossy().ends_with(".connected"))
}

pub fn announce(version: Option<Version>) {
    let result = match version {
        Some(v) => fs::write(ANNOUNCEMENT, format!("{v}\n")),
        None if Path::new(ANNOUNCEMENT).exists() => fs::remove_file(ANNOUNCEMENT),
        None => Ok(()),
    };
    if let Err(e) = result {
        eprintln!("Cannot change {ANNOUNCEMENT}: {e}");
    }
}

pub fn mode() -> Mode {
    Mode::from_config(&fs::read_to_string(CONFIG).unwrap_or_default())
}

pub fn set_mode(mode: Mode) -> Result<()> {
    need_root()?;
    fs::create_dir_all("/etc/xwpad")
        .and_then(|()| {
            fs::write(
                CONFIG,
                format!("# off, notify or install, see docs/configuration.md\nmode={}\n", mode.name()),
            )
        })
        .map_err(|e| format!("Cannot write {CONFIG}: {e}"))?;
    if mode == Mode::Off {
        announce(None);
    }
    Ok(())
}

pub fn hide_window(_: &mut Command) {}
