// SPDX-License-Identifier: GPL-2.0-or-later
//! Settings that are fixed when building, so that nobody can change where updates of an installed xwpad come from:
//! XWPAD_VERSION, XWPAD_UPDATE_URL and XWPAD_UPDATE_KEY replace the defaults. The last two are for testing only.
use std::{env, fs};

const CMAKE: &str = "../../CMakeLists.txt";
const KEY: &str = "../../packaging/update-key.pub";

fn main() {
    println!("cargo:rerun-if-changed={CMAKE}");
    println!("cargo:rerun-if-changed={KEY}");
    let setting = |name: &str, default: &dyn Fn() -> String| {
        println!("cargo:rerun-if-env-changed={name}");
        let value = env::var(name).ok().filter(|v| !v.is_empty()).unwrap_or_else(default);
        println!("cargo:rustc-env={name}={value}");
    };
    setting("XWPAD_VERSION", &|| {
        let text = fs::read_to_string(CMAKE).expect("CMakeLists.txt");
        let line = text.lines().find_map(|l| l.strip_prefix("project(xwpad VERSION "));
        line.and_then(|l| l.split(' ').next()).expect("version in CMakeLists.txt").to_owned()
    });
    setting("XWPAD_UPDATE_URL", &|| "https://github.com/LimitlessGreen/xwpad/releases".to_owned());
    setting("XWPAD_UPDATE_KEY", &|| {
        let text = fs::read_to_string(KEY).expect("update-key.pub");
        text.lines().nth(1).expect("key in update-key.pub").trim().to_owned()
    });
}
