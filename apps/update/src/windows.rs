// SPDX-License-Identifier: GPL-2.0-or-later
//! Runs the new installer without questions. It closes xwpad and opens the new version afterwards.
use crate::release::{self, Release, Version};
use crate::{Mode, Result};
use std::fs;
use std::os::windows::process::CommandExt;
use std::path::PathBuf;
use std::process::Command;
use std::ptr::null_mut;
use windows_sys::Win32::Foundation::{CloseHandle, ERROR_CANCELLED, GetLastError};
use windows_sys::Win32::System::Threading::{GetExitCodeProcess, INFINITE, WaitForSingleObject};
use windows_sys::Win32::UI::Shell::{SEE_MASK_NOCLOSEPROCESS, SHELLEXECUTEINFOW, ShellExecuteExW};
use windows_sys::Win32::UI::WindowsAndMessaging::{MB_ICONERROR, MB_SETFOREGROUND, MessageBoxW, SW_HIDE};

const CREATE_NO_WINDOW: u32 = 0x0800_0000;

fn wide(text: &str) -> Vec<u16> {
    text.encode_utf16().chain([0]).collect()
}

fn own_path() -> Result<PathBuf> {
    std::env::current_exe().map_err(|e| e.to_string())
}

/// The installer leaves an uninstaller; a copy that was built by hand has none.
pub fn installable() -> Result<()> {
    if own_path()?.with_file_name("uninstall.exe").exists() {
        return Ok(());
    }
    Err("xwpad was not installed with its installer. Download the new version yourself.".into())
}

/// Asks for administrator rights. Everything that can go wrong before was already checked without them.
pub fn install(_: &Release) -> Result<()> {
    installable()?;
    let program = wide(&own_path()?.to_string_lossy());
    let (verb, args) = (wide("runas"), wide("install-elevated"));
    let mut info = SHELLEXECUTEINFOW {
        cbSize: size_of::<SHELLEXECUTEINFOW>() as u32,
        fMask: SEE_MASK_NOCLOSEPROCESS,
        lpVerb: verb.as_ptr(),
        lpFile: program.as_ptr(),
        lpParameters: args.as_ptr(),
        nShow: SW_HIDE,
        ..Default::default()
    };
    let mut code = 1;
    // SAFETY: the strings end with zero and live until the end of the function, and so does `info`. The handle is valid
    // after success because of SEE_MASK_NOCLOSEPROCESS.
    unsafe {
        if ShellExecuteExW(&mut info) == 0 {
            return Err(match GetLastError() {
                ERROR_CANCELLED => "Cancelled.".into(),
                e => format!("Cannot get administrator rights (error {e})"),
            });
        }
        WaitForSingleObject(info.hProcess, INFINITE);
        GetExitCodeProcess(info.hProcess, &mut code);
        CloseHandle(info.hProcess);
    }
    if code == 0 { Ok(()) } else { Err("The update was not installed.".into()) }
}

/// Runs as administrator without a console, so errors are shown in a window.
pub fn install_elevated() -> Result<u8> {
    let result = start_installer();
    if let Err(e) = &result {
        let (text, title) = (wide(e), wide("xwpad update"));
        // SAFETY: both strings end with zero and live until the call returns.
        unsafe { MessageBoxW(null_mut(), text.as_ptr(), title.as_ptr(), MB_ICONERROR | MB_SETFOREGROUND) };
    }
    result.map(|()| 0)
}

fn start_installer() -> Result<()> {
    let Some(release) = release::newer()? else { return Ok(()) };
    // The installation directory, because only administrators can write there.
    let dir = own_path()?.with_file_name("update");
    let _ = fs::remove_dir_all(&dir);
    fs::create_dir(&dir).map_err(|e| format!("Cannot create {}: {e}", dir.display()))?;
    let file = release.download(&format!("xwpad-{}-setup.exe", release.version), &dir)?;
    // Not waiting for it: it has to replace this program, too.
    let started = Command::new(&file).args(["/S", "/UPDATE"]).spawn();
    started.map(drop).map_err(|e| format!("Cannot start {}: {e}", file.display()))
}

pub fn in_use() -> bool {
    true // never installs without being asked, because Windows wants a confirmation anyway
}

pub fn announce(_: Option<Version>) {} // xwpad.exe uses the exit code

/// Every user has their own setting, because xwpad.exe runs in the session of the user.
fn config() -> Result<PathBuf> {
    let dir = std::env::var_os("LOCALAPPDATA").ok_or("LOCALAPPDATA is not set")?;
    Ok(PathBuf::from(dir).join("xwpad").join("update.conf"))
}

pub fn mode() -> Mode {
    let text = config().ok().and_then(|p| fs::read_to_string(p).ok()).unwrap_or_default();
    match Mode::from_config(&text) {
        Mode::Off => Mode::Off,
        _ => Mode::Notify,
    }
}

pub fn set_mode(mode: Mode) -> Result<()> {
    if mode == Mode::Install {
        return Err("On Windows, xwpad cannot install updates without being asked".into());
    }
    let path = config()?;
    fs::create_dir_all(path.parent().expect("has a directory"))
        .and_then(|()| fs::write(&path, format!("mode={}\n", mode.name())))
        .map_err(|e| format!("Cannot write {}: {e}", path.display()))
}

pub fn hide_window(c: &mut Command) {
    c.creation_flags(CREATE_NO_WINDOW);
}
