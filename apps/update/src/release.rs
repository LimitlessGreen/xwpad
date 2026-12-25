// SPDX-License-Identifier: GPL-2.0-or-later
//! Finds the latest release and downloads its files. SHA256SUMS of a release is signed; it names every file with its
//! version and checksum, so nothing else has to be trusted, neither GitHub nor the connection.
use crate::Result;
use minisign_verify::{PublicKey, Signature};
use sha2::{Digest, Sha256};
use std::fmt;
use std::fs::File;
use std::path::Path;
use std::process::{Command, Stdio};

const URL: &str = env!("XWPAD_UPDATE_URL");
const KEY: &str = env!("XWPAD_UPDATE_KEY");

#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Debug)]
pub struct Version([u32; 3]);

impl Version {
    pub fn parse(text: &str) -> Option<Self> {
        let mut parts = text.split('.').map(|p| p.parse().ok());
        let version = [parts.next()??, parts.next()??, parts.next()??];
        parts.next().is_none().then_some(Version(version))
    }

    pub fn current() -> Self {
        Self::parse(env!("XWPAD_VERSION")).expect("valid version")
    }
}

impl fmt::Display for Version {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        write!(f, "{}.{}.{}", self.0[0], self.0[1], self.0[2])
    }
}

/// A release whose signature is valid.
#[derive(Debug)]
pub struct Release {
    pub version: Version,
    sums: String,
}

/// The version in the name of the source archive, which every release has.
fn version(sums: &str) -> Option<Version> {
    files(sums)
        .find_map(|(_, name)| Version::parse(name.strip_prefix("xwpad-")?.strip_suffix("-source.tar.gz")?))
}

/// Checksums and names from the output of sha256sum.
fn files(sums: &str) -> impl Iterator<Item = (&str, &str)> {
    sums.lines()
        .filter_map(|l| l.split_once(' '))
        .map(|(sum, name)| (sum, name.trim_start_matches([' ', '*'])))
}

fn verify(key: &str, sums: &str, signature: &str) -> Result<()> {
    let key = PublicKey::from_base64(key).map_err(|e| format!("Invalid update key: {e}"))?;
    Signature::decode(signature)
        .and_then(|s| key.verify(sums.as_bytes(), &s, false))
        .map_err(|e| format!("The signature of the update is not valid, it will not be installed: {e}"))
}

/// curl belongs to Windows and to practically every Linux system, and uses the certificates of the system.
fn curl(url: &str, limit: &str) -> Command {
    let program = if cfg!(windows) {
        let root = std::env::var("SystemRoot").unwrap_or_else(|_| "C:\\Windows".into());
        format!("{root}\\System32\\curl.exe")
    } else {
        "curl".into()
    };
    let mut c = Command::new(program);
    let protocols = if URL.starts_with("https:") { "=https" } else { "=http" }; // http only in test builds
    c.args(["-q", "--fail", "--silent", "--show-error", "--location", "--proto", protocols]);
    c.args([
        "--proto-redir",
        protocols,
        "--connect-timeout",
        "20",
        "--speed-limit",
        "1000",
        "--speed-time",
        "30",
    ]);
    c.args(["--retry", "2", "--max-filesize", limit, url]).stdin(Stdio::null());
    crate::system::hide_window(&mut c);
    c
}

fn run(mut curl: Command) -> Result<Vec<u8>> {
    let out = curl.output().map_err(|e| format!("Cannot start curl: {e}"))?;
    if out.status.success() {
        return Ok(out.stdout);
    }
    Err(format!("Cannot reach the update server: {}", String::from_utf8_lossy(&out.stderr).trim()))
}

fn fetch(path: &str) -> Result<String> {
    String::from_utf8(run(curl(&format!("{URL}/{path}"), "65536"))?).map_err(|e| e.to_string())
}

/// The latest release if it is newer than this program.
pub fn newer() -> Result<Option<Release>> {
    let sums = fetch("latest/download/SHA256SUMS")?;
    let version = version(&sums).ok_or("The latest release has no version")?;
    // An older one is never installed. Its signature does not matter; 0.1.0 has none.
    if version <= Version::current() {
        return Ok(None);
    }
    // From the same release, even if a newer one appears right now.
    let signature = fetch(&format!("download/v{version}/SHA256SUMS.minisig"))?;
    verify(KEY, &sums, &signature)?;
    Ok(Some(Release { version, sums }))
}

impl Release {
    fn checksum(&self, name: &str) -> Result<&str> {
        let found = files(&self.sums).find(|(_, n)| *n == name);
        found.map(|(sum, _)| sum).ok_or_else(|| format!("The release does not contain {name}"))
    }

    /// `dir` must not be writable for other users, otherwise they could replace the file after the check.
    pub fn download(&self, name: &str, dir: &Path) -> Result<std::path::PathBuf> {
        let sum = self.checksum(name)?;
        let path = dir.join(name);
        let mut c = curl(&format!("{URL}/download/v{}/{name}", self.version), "209715200");
        c.arg("--output").arg(&path);
        run(c)?;
        let mut hash = Sha256::new();
        File::open(&path)
            .and_then(|mut f| std::io::copy(&mut f, &mut hash))
            .map_err(|e| format!("Cannot read {}: {e}", path.display()))?;
        if format!("{:x}", hash.finalize()) != sum {
            return Err(format!("The checksum of {name} is wrong, it will not be installed"));
        }
        Ok(path)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    // Made with minisign and a key that was thrown away.
    const TEST_KEY: &str = include_str!("../testdata/key.pub");
    const SUMS: &str = include_str!("../testdata/SHA256SUMS");
    const SIGNATURE: &str = include_str!("../testdata/SHA256SUMS.minisig");

    fn key() -> &'static str {
        TEST_KEY.lines().nth(1).unwrap()
    }

    #[test]
    fn versions_are_compared_as_numbers() {
        let v = |t| Version::parse(t).unwrap();
        assert!(v("0.10.0") > v("0.9.9") && v("1.0.0") > v("0.10.0"));
        assert_eq!(v("0.2.0").to_string(), "0.2.0");
        for bad in ["", "1.2", "1.2.3.4", "1.2.x", "1.2.3-rc1", "../1.2.3"] {
            assert_eq!(Version::parse(bad), None, "{bad}");
        }
    }

    #[test]
    fn reads_checksums() {
        let r = Release { version: version(SUMS).unwrap(), sums: SUMS.into() };
        assert_eq!(r.version, Version([0, 2, 0]));
        assert!(r.checksum("xwpad-0.2.0-setup.exe").unwrap().starts_with("2cf24dba"));
        assert!(r.checksum("xwpad-0.3.0-setup.exe").is_err());
        assert_eq!(version("abc  something-else\n"), None);
    }

    #[test]
    fn accepts_only_the_signed_text() {
        verify(key(), SUMS, SIGNATURE).unwrap();
        assert!(verify(key(), &SUMS.replace("0.2.0", "0.2.1"), SIGNATURE).is_err());
        assert!(verify(key(), SUMS, "").is_err());
    }

    #[test]
    fn rejects_another_key() {
        assert!(verify(KEY, SUMS, SIGNATURE).is_err());
    }
}
