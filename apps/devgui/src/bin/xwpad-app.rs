// SPDX-License-Identifier: GPL-2.0-or-later
//! xwpad-app: the window for everyday use. Guides through choosing the adapter and pairing, then shows the controllers.
//! Try it without hardware: xwpad-app --demo
#![cfg_attr(windows, windows_subsystem = "windows")]
#[path = "../adapter.rs"]
mod adapter;
#[allow(dead_code)] // the developer view uses the rest
#[path = "../net.rs"]
mod net;
#[path = "../update.rs"]
mod update;

use adapter::Adapter;
use eframe::egui::{self, Align, Color32, Layout, RichText};
use net::{Link, Pad, send};
use std::sync::mpsc::{Receiver, channel};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

const ICON: &[u8] = include_bytes!("../../../../packaging/icon.png");
const GREEN: Color32 = Color32::from_rgb(50, 140, 65);
const WARN: Color32 = Color32::from_rgb(210, 140, 20);
const BAD: Color32 = Color32::from_rgb(215, 70, 70);
const BATTERY: [&str; 4] = ["≈10%", "≈40%", "≈70%", "100%"];
const ADAPTER_HELP: &str = "https://github.com/LimitlessGreen/xwpad#supported-adapters";
const PAIR_HELP: &str =
    "https://github.com/LimitlessGreen/xwpad/blob/main/docs/troubleshooting.md#the-controller-does-not-pair";

/// Held while listing adapters and storing the result, so that an older list never replaces a newer one.
static SCAN: Mutex<()> = Mutex::new(());

const RELEASES: &str = "https://github.com/LimitlessGreen/xwpad/releases";

type Adapters = Arc<Mutex<Option<Result<Vec<Adapter>, String>>>>;

struct App {
    link: Link,
    adapters: Adapters,
    job: Option<Receiver<Result<(), String>>>,
    error: Option<String>,
    confirm: Option<String>, // key of an adapter in use as network connection, after the first click
    waiting_since: Option<Instant>,
    changing: bool,
    update: Arc<Mutex<Option<update::Status>>>,
    updating: bool, // the running job is an update
}

fn heading(ui: &mut egui::Ui, title: &str, text: &str) {
    ui.add_space(6.0);
    ui.label(RichText::new(title).size(22.0).strong());
    if !text.is_empty() {
        ui.label(RichText::new(text).size(15.0));
    }
    ui.add_space(10.0);
}

fn primary(text: &str) -> egui::Button<'_> {
    egui::Button::new(RichText::new(text).size(16.0).color(Color32::WHITE))
        .fill(GREEN)
        .corner_radius(6)
        .min_size(egui::vec2(0.0, 36.0))
}

fn card(ui: &mut egui::Ui, add: impl FnOnce(&mut egui::Ui)) {
    egui::Frame::new().fill(ui.visuals().faint_bg_color).corner_radius(8).inner_margin(12).show(ui, |ui| {
        ui.set_min_width(ui.available_width());
        add(ui);
    });
    ui.add_space(6.0);
}

impl App {
    fn new(link: Link, ctx: &egui::Context, demo: bool) -> Self {
        let adapters: Adapters = Default::default();
        if !demo {
            let (a, l, ctx) = (adapters.clone(), link.clone(), ctx.clone());
            std::thread::spawn(move || {
                loop {
                    // Nothing to look for while xwpad runs, except once for the name of the adapter.
                    if !l.lock().unwrap().connected || a.lock().unwrap().is_none() {
                        let _scan = SCAN.lock().unwrap();
                        let new = Some(adapter::list());
                        let mut old = a.lock().unwrap();
                        if *old != new {
                            *old = new;
                            ctx.request_repaint();
                        }
                    }
                    std::thread::sleep(Duration::from_secs(2));
                }
            });
        }
        let update: Arc<Mutex<Option<update::Status>>> = Default::default();
        if !demo {
            let (u, ctx) = (update.clone(), ctx.clone());
            std::thread::spawn(move || {
                let Some(status) = update::status() else { return };
                let look = status.mode != "off";
                *u.lock().unwrap() = Some(status);
                ctx.request_repaint();
                if look {
                    let newer = update::check();
                    if let Some(s) = &mut *u.lock().unwrap() {
                        s.newer = newer; // the mode may have been changed in the meantime
                    }
                    ctx.request_repaint();
                }
            });
        }
        App {
            link,
            adapters,
            job: None,
            error: None,
            confirm: None,
            waiting_since: None,
            changing: false,
            update,
            updating: false,
        }
    }

    /// Runs something that may show a password dialog without blocking the window.
    fn run(&mut self, ctx: &egui::Context, f: impl FnOnce() -> Result<(), String> + Send + 'static) {
        let (tx, rx) = channel();
        let (ctx, adapters) = (ctx.clone(), self.adapters.clone());
        self.job = Some(rx);
        self.error = None;
        std::thread::spawn(move || {
            let result = f();
            {
                let _scan = SCAN.lock().unwrap();
                *adapters.lock().unwrap() = Some(adapter::list());
            }
            let _ = tx.send(result);
            ctx.request_repaint();
        });
    }

    fn choose(&mut self, ui: &mut egui::Ui, list: &[Adapter]) {
        if list.is_empty() {
            heading(
                ui,
                "Plug in a Wi-Fi adapter",
                "xwpad needs a USB Wi-Fi adapter with a supported chip, for example RTL8812AU or RTL8814AU. \
                 It appears here as soon as it is plugged in.",
            );
            ui.horizontal(|ui| {
                ui.spinner();
                ui.label("Looking for adapters…");
            });
            ui.add_space(10.0);
            ui.hyperlink_to("Which adapters are supported?", ADAPTER_HELP);
            return;
        }
        heading(
            ui,
            "Choose a Wi-Fi adapter",
            "It will be used for controllers only. Until you give it back, it cannot be used for Wi-Fi.",
        );
        for a in list {
            card(ui, |ui| {
                ui.label(RichText::new(&a.name).size(16.0).strong());
                let tested = if a.tested { "tested" } else { "should work, not tested yet" };
                ui.label(format!("{} · {} · {tested}", a.chip, a.id));
                if a.online {
                    ui.colored_label(WARN, "This adapter currently connects your computer to a network.");
                }
                ui.add_space(6.0);
                let sure = self.confirm.as_ref() == Some(&a.key);
                let text = if sure { "Disconnect the network and use it" } else { "Use this adapter" };
                if ui.add_enabled(self.job.is_none(), primary(text)).clicked() {
                    if a.online && !sure {
                        self.confirm = Some(a.key.clone());
                    } else {
                        self.confirm = None;
                        self.changing = false;
                        self.waiting_since = None;
                        let key = a.key.clone();
                        self.run(ui.ctx(), move || adapter::choose(&key));
                    }
                }
            });
        }
        if self.changing && ui.button("Back").clicked() {
            self.changing = false;
        }
    }

    fn starting(&mut self, ui: &mut egui::Ui, chosen: &Adapter) {
        #[cfg(windows)]
        if self.waiting_since.is_none() {
            adapter::start_session(); // does nothing if xwpad is already running
        }
        let since = *self.waiting_since.get_or_insert_with(Instant::now);
        if since.elapsed() < Duration::from_secs(20) {
            heading(ui, "Starting…", "This takes a few seconds.");
            ui.spinner();
            ui.ctx().request_repaint_after(Duration::from_secs(1));
            return;
        }
        heading(
            ui,
            "xwpad did not start",
            "Unplug the adapter, plug it in again and wait a moment. If that does not help, start it again.",
        );
        ui.horizontal(|ui| {
            if ui.add_enabled(self.job.is_none(), primary("Start again")).clicked() {
                self.waiting_since = None;
                let key = chosen.key.clone();
                self.run(ui.ctx(), move || adapter::choose(&key));
            }
            if ui.button("Choose another adapter").clicked() {
                self.changing = true;
            }
        });
    }

    fn controllers(&mut self, ui: &mut egui::Ui, pads: &[Pad], pairing: bool) {
        if pairing {
            card(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.spinner();
                    ui.label(RichText::new("Waiting for a controller…").size(18.0).strong());
                });
                ui.add_space(6.0);
                ui.label("1. Switch the controller on with the Xbox button.");
                ui.label("2. Hold the small pair button on its top edge for 3 seconds, until the Xbox button flashes quickly.");
                ui.add_space(6.0);
                ui.horizontal(|ui| {
                    if ui.button("Cancel").clicked() {
                        send(&self.link, "pair off");
                    }
                    ui.hyperlink_to("It does not work", PAIR_HELP);
                });
            });
        } else if pads.is_empty() {
            heading(
                ui,
                "Connect a controller",
                "Pair each controller once. After that, switching it on is enough.",
            );
        }
        for p in pads {
            card(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.vertical(|ui| {
                        ui.label(RichText::new(format!("Controller {}", p.name)).size(17.0).strong());
                        let mut text = format!("Player {}", p.slot);
                        if let Some(b) = &p.battery {
                            let kind = if b.rechargeable { "rechargeable battery" } else { "battery" };
                            text += &format!(" · {kind} {}", BATTERY[b.level.min(3) as usize]);
                        }
                        if p.headset.state == "streaming" {
                            text += " · headset";
                        }
                        ui.label(text);
                    });
                    ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                        if ui.button("Switch off").clicked() {
                            send(&self.link, &format!("off {}", p.id));
                        }
                        let pressed = p.pad.buttons != 0 || p.pad.guide;
                        let (text, color) =
                            if pressed { ("button pressed", GREEN) } else { ("connected", Color32::GRAY) };
                        ui.colored_label(color, text);
                    });
                });
            });
        }
        if !pairing && ui.add(primary("Pair a controller")).clicked() {
            send(&self.link, "pair");
        }
    }

    fn update_banner(&mut self, ui: &mut egui::Ui) {
        let Some(status) = self.update.lock().unwrap().clone() else { return };
        let Some(newer) = &status.newer else { return };
        card(ui, |ui| {
            ui.horizontal(|ui| {
                ui.vertical(|ui| {
                    ui.label(RichText::new(format!("xwpad {newer} is available")).size(16.0).strong());
                    ui.hyperlink_to("What is new?", format!("{RELEASES}/tag/v{newer}"));
                });
                ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                    if !status.installable {
                        ui.hyperlink_to("Download", format!("{RELEASES}/latest"));
                    } else if ui
                        .add(primary("Update now"))
                        .on_hover_text("Controllers are disconnected for a few seconds.")
                        .clicked()
                    {
                        self.updating = true;
                        self.run(ui.ctx(), update::install);
                    }
                });
            });
        });
    }

    fn update_settings(&mut self, ui: &mut egui::Ui) {
        let Some(status) = self.update.lock().unwrap().clone() else { return };
        ui.horizontal(|ui| {
            ui.weak(format!("xwpad {}", status.version));
            let text = |mode: &str| update::MODES.iter().find(|(m, _)| *m == mode).map_or("", |(_, t)| *t);
            let mut chosen = None;
            ui.add_enabled_ui(self.job.is_none(), |ui| {
                egui::ComboBox::from_id_salt("updates")
                    .selected_text(text(&status.mode))
                    .width(210.0)
                    .show_ui(ui, |ui| {
                        for (mode, text) in update::MODES {
                            // Without a package, there is nothing to install automatically.
                            if (*mode != "install" || status.installable)
                                && ui.selectable_label(status.mode == *mode, *text).clicked()
                                && status.mode != *mode
                            {
                                chosen = Some(*mode);
                            }
                        }
                    });
            });
            if let Some(mode) = chosen {
                let update = self.update.clone();
                self.run(ui.ctx(), move || {
                    update::set_mode(mode)?;
                    if let Some(s) = &mut *update.lock().unwrap() {
                        s.mode = mode.into();
                    }
                    Ok(())
                });
            }
        });
    }

    fn footer(&mut self, ui: &mut egui::Ui, connected: bool, pads: bool, demo: bool) {
        ui.horizontal(|ui| {
            if ui.add_enabled(connected && pads, egui::Button::new("Test vibration")).clicked() {
                send(&self.link, "motor-test");
            }
            if ui.button("Developer view").clicked()
                && let Err(e) = adapter::spawn("xwpad-dev")
            {
                self.error = Some(e);
            }
            let chosen = matches!(&*self.adapters.lock().unwrap(), Some(Ok(l)) if l.iter().any(|a| a.chosen));
            let text = if cfg!(windows) { "Restore Wi-Fi driver" } else { "Give adapter back to Wi-Fi" };
            if ui
                .add_enabled(!demo && chosen && self.job.is_none(), egui::Button::new(text))
                .on_hover_text(
                    "Stops xwpad. Controllers stay paired and work again when you choose the adapter again.",
                )
                .clicked()
            {
                self.waiting_since = None;
                self.run(ui.ctx(), adapter::release);
            }
        });
    }
}

impl eframe::App for App {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        if let Some(result) = self.job.as_ref().and_then(|j| j.try_recv().ok()) {
            self.job = None;
            // The installer for Windows closes and opens this window itself.
            if std::mem::take(&mut self.updating) && result.is_ok() && cfg!(unix) {
                self.error = adapter::spawn("xwpad-app").err();
                if self.error.is_none() {
                    ui.ctx().send_viewport_cmd(egui::ViewportCommand::Close);
                }
            } else {
                self.error = result.err();
            }
        }
        let (connected, demo, pads, pairing) = {
            let g = self.link.lock().unwrap();
            let snap = g.snap.as_ref().filter(|_| g.connected);
            let pads =
                snap.map(|s| s.pads.iter().filter(|p| p.linked).cloned().collect()).unwrap_or_default();
            (g.connected, g.demo, pads, snap.is_some_and(|s| s.radio.pairing))
        };
        let pads: Vec<Pad> = pads;
        if connected {
            self.waiting_since = None;
        }
        egui::Panel::bottom("footer").show(ui, |ui| {
            ui.add_space(6.0);
            self.footer(ui, connected, !pads.is_empty(), demo);
            self.update_settings(ui);
            ui.add_space(6.0);
        });
        egui::CentralPanel::default().show(ui, |ui| {
            egui::ScrollArea::vertical().auto_shrink(false).show(ui, |ui| {
                if let Some(e) = &self.error {
                    ui.colored_label(BAD, e);
                    ui.add_space(6.0);
                }
                let adapters = self.adapters.lock().unwrap().clone();
                if self.job.is_none() {
                    self.update_banner(ui);
                }
                if self.job.is_some() {
                    let title = if self.updating { "Updating xwpad…" } else { "One moment…" };
                    heading(ui, title, "Your system may ask for permission.");
                    ui.spinner();
                } else if connected {
                    self.controllers(ui, &pads, pairing);
                } else {
                    match adapters {
                        None => drop(ui.spinner()),
                        Some(Err(e)) => drop(ui.colored_label(BAD, e)),
                        Some(Ok(list)) => match list.iter().find(|a| a.chosen) {
                            Some(chosen) if !self.changing => self.starting(ui, chosen),
                            _ => self.choose(ui, &list),
                        },
                    }
                }
            });
        });
    }
}

/// The service reads its port from xwpad.conf, which is not part of our environment.
fn diag_port() -> u16 {
    let conf = std::fs::read_to_string("/etc/xwpad/xwpad.conf").unwrap_or_default();
    let configured = conf.lines().rev().find_map(|l| l.strip_prefix("XWPAD_DIAG_PORT=")).map(str::to_owned);
    std::env::var("XWPAD_DIAG_PORT")
        .ok()
        .or(configured)
        .and_then(|p| p.trim().trim_matches(['"', '\'']).parse().ok())
        .unwrap_or(47820)
}

fn main() -> eframe::Result {
    let demo = std::env::args().any(|a| a == "--demo");
    let port = diag_port();
    let opts = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([620.0, 480.0])
            .with_min_inner_size([520.0, 360.0])
            .with_app_id("xwpad-app")
            .with_icon(eframe::icon_data::from_png_bytes(ICON).expect("valid icon"))
            .with_title("xwpad"),
        ..Default::default()
    };
    let result = eframe::run_native(
        "xwpad-app",
        opts,
        Box::new(move |cc| {
            let ctx = cc.egui_ctx.clone();
            let repaint = move || ctx.request_repaint();
            let link =
                if demo { net::demo(2, repaint) } else { net::start(format!("127.0.0.1:{port}"), repaint) };
            Ok(Box::new(App::new(link, &cc.egui_ctx, demo)))
        }),
    );
    #[cfg(windows)]
    if let Err(e) = &result {
        show_error(&format!(
            "The window cannot be shown: {e}\n\nUse the xwpad icon in the notification area."
        ));
    }
    result
}

/// Without a console, nobody would see why the window does not appear.
#[cfg(windows)]
fn show_error(text: &str) {
    #[link(name = "user32")]
    unsafe extern "system" {
        fn MessageBoxW(window: *const u8, text: *const u16, title: *const u16, kind: u32) -> i32;
    }
    let wide = |s: &str| s.encode_utf16().chain([0]).collect::<Vec<u16>>();
    // SAFETY: both strings end with zero and live until the call returns.
    unsafe { MessageBoxW(std::ptr::null(), wide(text).as_ptr(), wide("xwpad").as_ptr(), 0x10) };
}
