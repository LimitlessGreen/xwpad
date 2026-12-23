#![cfg_attr(windows, windows_subsystem = "windows")] // no console window on Windows
// SPDX-License-Identifier: GPL-2.0-or-later
//! xwpad-dev: developer interface for xwpad (Linux and Windows). Shows radio, slots, inputs, latency, transmit statistics and
//! messages from the diagnostics interface (127.0.0.1:47820, src/core/diag.h) and sends commands back.
//! Usage: xwpad-dev [--addr host:port] [--demo [controllers]] [--overview]
mod motor;
mod net;
mod overview;
mod pad;

use eframe::egui::{self, Color32, RichText};
use egui_plot::{Legend, Line, Plot, PlotPoints};
use net::{Hist, Link, Pad, send};
use std::collections::{HashMap, VecDeque};

const LEVELS: [&str; 4] = ["≈10%", "≈40%", "≈70%", "100%"];
const SLOTS: u8 = 16; // Hub::MAX in src/core/hub.h
const OK: Color32 = Color32::from_rgb(70, 170, 80);
const WARN: Color32 = Color32::from_rgb(230, 170, 40);
const BAD: Color32 = Color32::from_rgb(220, 70, 70);
const DIM: Color32 = Color32::from_rgb(120, 124, 132);

#[derive(Default)]
struct PerPad {
    trail_l: VecDeque<(f64, i32, i32)>,
    trail_r: VecDeque<(f64, i32, i32)>,
    peak: (i32, i32),
    presses: [u32; 16],
    prev: u16,
    last_t: f64,
    extreme: [i32; 4], // range of lx, ly over time: min x, max x, min y, max y
}

struct App {
    link: Link,
    overview: bool, // all controllers side by side instead of the selected one
    sel: u8,
    pads: HashMap<String, PerPad>,
    motor: motor::MotorTest,
    filter: String,
    follow: bool,
    glow: f32,
    smoothed: bool, // stick view: afterglow in s, smoothed trail
}

fn badge(ui: &mut egui::Ui, text: &str, c: Color32) {
    egui::Frame::new()
        .fill(c.gamma_multiply(0.25))
        .stroke(egui::Stroke::new(1.0, c))
        .corner_radius(4)
        .inner_margin(egui::Margin::symmetric(6, 1))
        .show(ui, |ui| ui.label(RichText::new(text).color(c).small().strong()));
}

fn tile(ui: &mut egui::Ui, title: &str, value: String, hint: &str, c: Color32) {
    egui::Frame::new()
        .fill(ui.visuals().faint_bg_color)
        .corner_radius(6)
        .inner_margin(8)
        .show(ui, |ui| {
            ui.set_min_width(ui.available_width());
            ui.vertical(|ui| {
                ui.label(RichText::new(title).small().color(DIM));
                ui.label(RichText::new(value).size(20.0).strong().color(c));
                ui.label(RichText::new(hint).small().color(DIM));
            });
        })
        .response
        .on_hover_text(hint);
}

fn section(ui: &mut egui::Ui, title: &str) {
    ui.add_space(6.0);
    ui.label(RichText::new(title).heading().size(15.0));
    ui.separator();
}

// Time plot: x is fixed to the last HIST_S seconds, no dragging or zooming. The time axis follows the local clock
// (time of the last snapshot + its age), otherwise lines and grid jump against each other with every snapshot.
fn time_plot(id: &str, h: f32) -> Plot<'_> {
    Plot::new(id)
        .height(h)
        .allow_drag(false)
        .allow_zoom(false)
        .allow_scroll(false)
        .allow_double_click_reset(false)
        .default_x_bounds(-net::HIST_S, 0.0)
        .auto_bounds([false, true])
}
fn line(name: &str, pts: Vec<[f64; 2]>, c: Color32) -> Line<'static> {
    Line::new(name.to_string(), PlotPoints::from(pts)).color(c)
}

impl App {
    fn new(link: Link, overview: bool) -> Self {
        Self {
            link,
            overview,
            sel: 1,
            pads: HashMap::new(),
            motor: Default::default(),
            filter: String::new(),
            follow: true,
            glow: 0.25,
            smoothed: false,
        }
    }

    /// Leaves the current controller: a running motor test ends there, not on the next one
    fn leave(&mut self, ctx: &egui::Context) {
        self.motor.stop();
        self.motor.tick(ctx, &self.link, self.sel, true);
    }

    fn track(&mut self, p: &Pad, t: f64) {
        let s = self.pads.entry(p.id.clone()).or_default();
        if t == s.last_t {
            return;
        }
        s.last_t = t;
        let i = &p.pad;
        for (tr, (x, y)) in [(&mut s.trail_l, (i.lx, i.ly)), (&mut s.trail_r, (i.rx, i.ry))] {
            if tr.back().map(|b| (b.1, b.2)) != Some((x, y)) {
                tr.push_back((t, x, y));
            }
            while tr.front().is_some_and(|f| t - f.0 > 2.0) || tr.len() > 600 {
                tr.pop_front();
            } // at most 2 s, the slider goes up to 1 s
        }
        s.peak = (s.peak.0.max(i.lt), s.peak.1.max(i.rt));
        let rising = i.buttons & !s.prev;
        for (b, count) in s.presses.iter_mut().enumerate() {
            if rising >> b & 1 != 0 {
                *count += 1;
            }
        }
        s.prev = i.buttons;
        s.extreme =
            [s.extreme[0].min(i.lx), s.extreme[1].max(i.lx), s.extreme[2].min(i.ly), s.extreme[3].max(i.ly)];
    }
}

impl eframe::App for App {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        let (connected, demo, addr, snap, age, lps, hist, radio_hist) = {
            let g = self.link.lock().unwrap();
            let id = g
                .snap
                .as_ref()
                .and_then(|s| s.pads.iter().find(|p| p.slot == self.sel))
                .map(|p| p.id.clone());
            (
                g.connected,
                g.demo,
                g.addr.clone(),
                g.snap.clone(),
                g.received.map(|r| r.elapsed()),
                g.lines_per_s,
                id.and_then(|i| g.hist.get(&i).cloned()).unwrap_or_default(),
                g.radio_hist.clone(),
            )
        };
        let up = connected && age.is_some_and(|a| a.as_secs_f64() < 1.0);
        if let Some(s) = &snap {
            for p in &s.pads {
                self.track(p, s.t);
            }
        }
        // smooth "now" for the plots, at most 1 s beyond the last snapshot
        let now_t = snap.as_ref().map(|s| s.t + age.map_or(0.0, |a| a.as_secs_f64().min(1.0))).unwrap_or(0.0);
        if up {
            ui.ctx().request_repaint();
        }

        // --- Header ---
        egui::Panel::top("header").show(ui, |ui| {
            ui.horizontal(|ui| {
                ui.label(RichText::new("xwpad Dev").size(18.0).strong());
                ui.separator();
                if up {
                    badge(ui, if demo { "DEMO" } else { "connected" }, OK);
                } else if connected {
                    badge(ui, "no data", WARN);
                } else {
                    badge(ui, "xwpad not reachable", BAD);
                }
                ui.label(RichText::new(&addr).monospace().color(DIM));
                if let (Some(s), Some(a)) = (&snap, age) {
                    ui.label(
                        RichText::new(format!(
                            "uptime {:.0} s · {:.0} lines/s · age {} ms",
                            s.t,
                            lps,
                            a.as_millis()
                        ))
                        .small()
                        .color(DIM),
                    );
                }
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    ui.add_enabled_ui(up, |ui| {
                        if ui.button("Test tone").on_hover_text("short tone on all headsets").clicked() {
                            send(&self.link, "test-tone");
                        }
                        if ui
                            .button("Motor test")
                            .on_hover_text("all motors in turn, on all controllers")
                            .clicked()
                        {
                            send(&self.link, "motor-test");
                        }
                        let pairing = snap.as_ref().is_some_and(|s| s.radio.pairing);
                        if ui
                            .add(
                                egui::Button::new(if pairing { "Stop pairing" } else { "Pair" })
                                    .selected(pairing),
                            )
                            .clicked()
                        {
                            send(&self.link, if pairing { "pair off" } else { "pair" });
                        }
                    });
                });
            });
        });

        // --- Log at the bottom ---
        egui::Panel::bottom("log").resizable(true).default_size(180.0).show(ui, |ui| {
            ui.horizontal(|ui| {
                ui.label(RichText::new("Log").strong());
                ui.add(
                    egui::TextEdit::singleline(&mut self.filter).hint_text("Filter …").desired_width(200.0),
                );
                ui.checkbox(&mut self.follow, "follow");
                if ui.button("Clear").clicked() {
                    self.link.lock().unwrap().log.clear();
                }
            });
            let g = self.link.lock().unwrap();
            let f = self.filter.to_lowercase();
            let lines: Vec<&String> =
                g.log.iter().filter(|l| f.is_empty() || l.to_lowercase().contains(&f)).collect();
            let h = ui.text_style_height(&egui::TextStyle::Monospace);
            egui::ScrollArea::vertical().auto_shrink(false).stick_to_bottom(self.follow).show_rows(
                ui,
                h,
                lines.len(),
                |ui, rows| {
                    for l in &lines[rows] {
                        let lc = l.to_lowercase();
                        let c = if lc.contains("error") || lc.contains("cannot") || lc.contains("stalled") {
                            BAD
                        } else if lc.contains("disconnected") || lc.contains("lost") {
                            WARN
                        } else if lc.contains("connected") || lc.contains("powered on") {
                            OK
                        } else {
                            ui.visuals().text_color()
                        };
                        ui.label(RichText::new(*l).monospace().color(c));
                    }
                },
            );
        });

        // --- Radio and slots on the left ---
        egui::Panel::left("slots").resizable(false).default_size(230.0).show(ui, |ui| { egui::ScrollArea::vertical().show(ui, |ui| {
            section(ui, "Radio");
            if let Some(s) = &snap {
                let r = &s.radio; let last = radio_hist.back().copied().unwrap_or_default();
                egui::Grid::new("radio").num_columns(2).spacing([12.0, 3.0]).show(ui, |ui| {
                    ui.label("Channel"); ui.label(RichText::new(format!("{} ({} MHz)", r.chan, 5000 + 5 * r.chan as u32)).monospace()); ui.end_row();
                    ui.label("Pairing"); if r.pairing { badge(ui, "active", WARN) } else { ui.label(RichText::new("off").color(DIM)); } ui.end_row();
                    ui.label("TX queue"); ui.label(RichText::new(r.queue.to_string()).monospace()); ui.end_row();
                    ui.label("Received"); ui.label(RichText::new(format!("{:.0} /s", last.1)).monospace()).on_hover_text(format!("{} frames in total", r.rx)); ui.end_row();
                    ui.label("Sent"); ui.label(RichText::new(format!("{:.0} /s", last.2)).monospace()).on_hover_text(format!("{} frames in total", r.tx)); ui.end_row();
                    ui.label("TX errors"); ui.label(RichText::new(r.txfail.to_string()).monospace().color(if r.txfail > 0 { BAD } else { DIM })); ui.end_row();
                    ui.label("CRC errors"); ui.label(RichText::new(r.rxcrc.to_string()).monospace().color(DIM)).on_hover_text("frames dropped because of checksum errors (including other devices)"); ui.end_row();
                    let a = &r.air; let na = || RichText::new("–").color(DIM);
                    let pct = |v: i32, warn: i32, bad: i32| if v < 0 { na() } else { RichText::new(format!("{v}%")).monospace().color(if v >= bad { BAD } else if v >= warn { WARN } else { DIM }) };
                    ui.label("Channel load"); ui.label(pct(a.busy, 30, 60)).on_hover_text("Share of time the adapter saw the channel busy (CLM, 250 ms per second). Own transmissions are not counted, so it tends to be low."); ui.end_row();
                    ui.label("Interference"); ui.label(pct(a.energy, 20, 50)).on_hover_text("Energy above the noise floor, including non-Wi-Fi sources (microwave ovens, wireless cameras)"); ui.end_row();
                    ui.label("Noise floor"); ui.label(if a.noise <= -128 { na() } else { RichText::new(format!("{} dBm", a.noise)).monospace() }); ui.end_row();
                    ui.label("Other traffic"); ui.label(RichText::new(format!("{:.0} /s · {:.1} kB/s", a.foreign_fps, a.foreign_bps / 1000.0)).monospace().color(if a.foreign_fps > 200.0 { WARN } else { DIM }))
                        .on_hover_text("Frames of other networks and devices on this channel"); ui.end_row();
                    ui.label("False alarms"); ui.label(if a.fa < 0 { na() } else { RichText::new(format!("{} / {} CCA", a.fa, a.cca)).monospace().color(DIM) })
                        .on_hover_text(format!("False alarms (OFDM+CCK) and busy reports since the last measurement; receive gain IGI {}", a.igi)); ui.end_row();
                    ui.label("Retries"); ui.label(RichText::new(format!("{} /s", a.retries)).monospace().color(if a.retries > 50 { WARN } else { DIM }))
                        .on_hover_text("Hardware retries according to the transmit reports"); ui.end_row();
                    ui.label("TX power"); ui.label(if a.tx_ofdm < 0 { na() } else { RichText::new(format!("index {} (CCK {}){}", a.tx_ofdm, a.tx_cck,
                        if a.tx_offset_qdb != 0 { format!(" {:+.1} dB", a.tx_offset_qdb as f64 / 4.0) } else { String::new() })).monospace() })
                        .on_hover_text("TXAGC index for 6M (OFDM) and CCK, path A; one step ≈ 0.5 dB. Not a calibrated dBm value."); ui.end_row();
                    ui.label("Temperature"); ui.label(if a.therm < 0 { na() } else { RichText::new(format!("{} ({:+})", a.therm, a.therm_delta)).monospace()
                        .color(if a.therm_delta >= 25 { BAD } else if a.therm_delta >= 15 { WARN } else { DIM }) })
                        .on_hover_text("Thermal meter of the adapter, raw value and offset from the factory calibration (not °C)"); ui.end_row();
                });
                let pts = |k: usize| radio_hist.iter().map(|x| [x.0 - now_t, if k == 1 { x.1 } else { x.2 }]).collect::<Vec<_>>();
                time_plot("radioplot", 90.0).show_axes(false).include_y(0.0)
                    .show(ui, |pu| { pu.line(line("received/s", pts(1), OK)); pu.line(line("sent/s", pts(2), Color32::LIGHT_BLUE)); });
            } else { ui.label(RichText::new("—").color(DIM)); }

            section(ui, "Slots");
            let linked = snap.as_ref().map_or(0, |s| s.pads.iter().filter(|p| p.linked).count());
            let all = egui::Button::selectable(self.overview, format!("All controllers   {linked} connected"));
            if ui.add(all.min_size(egui::vec2(ui.available_width(), 24.0))).clicked() && !self.overview {
                self.leave(ui.ctx());
                self.overview = true;
            }
            for slot in 1..=SLOTS {
                let p = snap.as_ref().and_then(|s| s.pads.iter().find(|p| p.slot == slot));
                let (dot, text) = match p {
                    Some(p) if p.linked => (OK, format!("{}  {}", p.name, p.battery.as_ref().map(|b| LEVELS[b.level.min(3) as usize]).unwrap_or(""))),
                    Some(p) => (WARN, format!("{}  disconnected", p.name)),
                    None => (DIM, "free".into()),
                };
                let t = RichText::new(format!("      {slot}   {text}")).color(if p.is_some() { ui.visuals().text_color() } else { DIM });
                let r = ui.add(egui::Button::selectable(!self.overview && self.sel == slot, t).min_size(egui::vec2(ui.available_width(), 24.0)));
                ui.painter().circle_filled(r.rect.left_center() + egui::vec2(12.0, 0.0), 4.5, dot);
                if r.clicked() { if self.sel != slot { self.leave(ui.ctx()); } self.sel = slot; self.overview = false; }
            }
        }); });

        // --- All controllers or the selected one ---
        egui::CentralPanel::default().show(ui, |ui| {
            const OFFLINE: &str = "No connection to xwpad.\nIs the service running? (Linux: systemctl status xwpad)\nTo try the interface: xwpad-dev --demo";
            let message = |ui: &mut egui::Ui, t: &str| { ui.centered_and_justified(|ui| ui.label(RichText::new(t).size(15.0).color(DIM))); };
            if self.overview {
                match snap.as_ref().filter(|_| up) {
                    None => message(ui, OFFLINE), // no cards with old data
                    Some(s) if s.pads.is_empty() => message(ui, "No controller connected.\nSwitch one on, or press Pair above and hold the pair button on the controller for 3 seconds."),
                    Some(s) => if let Some(slot) = overview::show(ui, &s.pads) { self.sel = slot; self.overview = false; },
                }
                return;
            }
            let Some(p) = snap.as_ref().and_then(|s| s.pads.iter().find(|p| p.slot == self.sel)).cloned() else {
                if up { message(ui, &format!("Slot {} is free.\nTo pair: press Pair above, then hold the pair button on the controller for 3 seconds.", self.sel)); } else { message(ui, OFFLINE); }
                return;
            };
            egui::ScrollArea::vertical().auto_shrink(false).show(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.label(RichText::new(format!("Slot {} · {}", p.slot, p.name)).size(20.0).strong());
                    ui.label(RichText::new(format!("{} · {}", p.id, p.mac)).monospace().color(DIM));
                    if p.linked { badge(ui, "connected", OK) } else { badge(ui, "disconnected", BAD) }
                    if p.enc { badge(ui, "AES-CCMP", OK) } else if p.key { badge(ui, "key, plaintext", WARN) } else { badge(ui, "unencrypted", WARN) }
                    if p.headset.state == "streaming" { badge(ui, &format!("Audio {} Hz {}", p.headset.rate, if p.headset.ch == 2 { "stereo" } else { "mono" }), OK) }
                    if let Some(b) = &p.battery { badge(ui, &format!("{} {}", if b.rechargeable { "Rechargeable" } else { "Battery" }, LEVELS[b.level.min(3) as usize]), if b.level <= 1 { BAD } else { OK }) }
                });
                ui.add_space(4.0);
                ui.columns(2, |cols| {
                    self.inputs(&mut cols[0], &p);
                    let radio = snap.as_ref().map(|s| s.radio.clone()).unwrap_or_default();
                    status(&mut cols[1], &p, &hist, now_t, &radio);
                });
            });
        });
    }
}

impl App {
    fn inputs(&mut self, ui: &mut egui::Ui, p: &Pad) {
        let st = self.pads.entry(p.id.clone()).or_default();
        section(ui, "Inputs");
        let w = ui.available_width().min(520.0);
        pad::controller(ui, &p.pad, w);
        ui.horizontal(|ui| {
            let size = ((w - 12.0) / 2.0).min(230.0);
            let tl: Vec<_> = st.trail_l.iter().copied().collect();
            let tr: Vec<_> = st.trail_r.iter().copied().collect();
            pad::stick_plot(
                ui,
                "Left stick",
                p.pad.lx,
                p.pad.ly,
                &tl,
                st.last_t,
                self.glow,
                self.smoothed,
                size,
            );
            pad::stick_plot(
                ui,
                "Right stick",
                p.pad.rx,
                p.pad.ry,
                &tr,
                st.last_t,
                self.glow,
                self.smoothed,
                size,
            );
        });
        ui.horizontal(|ui| {
            ui.label(RichText::new("Afterglow").small().color(DIM));
            ui.add(egui::Slider::new(&mut self.glow, 0.05..=1.0).suffix(" s").fixed_decimals(2));
            ui.checkbox(&mut self.smoothed, "smoothed").on_hover_text(
                "Draw the trail as a curve (Catmull-Rom) instead of straight lines between samples",
            );
        });
        ui.label(
            RichText::new(format!(
                "Left stick range so far: x {} … {}, y {} … {}   (red = XInput dead zone, yellow = peak)",
                st.extreme[0], st.extreme[1], st.extreme[2], st.extreme[3]
            ))
            .small()
            .color(DIM),
        );
        pad::trigger_bar(ui, "LT", p.pad.lt, st.peak.0, w);
        pad::trigger_bar(ui, "RT", p.pad.rt, st.peak.1, w);

        ui.add_space(4.0);
        ui.horizontal_wrapped(|ui| {
            for (bit, n) in pad::BUTTONS {
                let on = pad::pressed(p.pad.buttons, bit);
                let t = RichText::new(format!("{n} {}", st.presses[bit as usize])).monospace();
                let t = if on { t.color(Color32::BLACK).background_color(pad::ACCENT) } else { t };
                ui.label(t).on_hover_text(format!("Bit {bit}, pressed {} times", st.presses[bit as usize]));
            }
            let g = RichText::new("Guide").monospace();
            ui.label(if p.pad.guide { g.color(Color32::BLACK).background_color(Color32::WHITE) } else { g });
            let s = RichText::new("Share").monospace();
            ui.label(if p.pad.share { s.color(Color32::BLACK).background_color(pad::ACCENT) } else { s });
        });
        ui.horizontal(|ui| {
            ui.label(
                RichText::new(format!("Button word 0x{:04x} = {:016b}", p.pad.buttons, p.pad.buttons))
                    .monospace()
                    .small()
                    .color(DIM),
            );
            if ui.small_button("Reset counters").clicked() {
                st.presses = [0; 16];
                st.peak = (0, 0);
                st.extreme = [0; 4];
                st.trail_l.clear();
                st.trail_r.clear();
            }
        });

        section(ui, "Rumble and motor test");
        self.motor.tick(ui.ctx(), &self.link, p.slot, p.linked);
        self.motor.ui(ui, p.game_rumble);
        ui.add_space(8.0);
        if ui.button("Switch controller off").clicked() {
            send(&self.link, &format!("off {}", p.id));
        }
    }
}

fn status(ui: &mut egui::Ui, p: &Pad, hist: &VecDeque<Hist>, now_t: f64, radio: &net::Radio) {
    section(ui, "Latency");
    let lc = |us: f64| {
        if us < 500.0 {
            OK
        } else if us < 2000.0 {
            WARN
        } else {
            BAD
        }
    };
    ui.columns(3, |c| {
        tile(&mut c[0], "Adapter–service avg", format!("{:.0} µs", radio.delivery_us.avg),
            "Extra USB and receive delay compared with the fastest frame of the last seconds (adapter timestamps)", lc(radio.delivery_us.avg));
        tile(&mut c[1], "Adapter–service max", format!("{:.0} µs", radio.delivery_us.max), "worst value in the window (all controllers)", lc(radio.delivery_us.max));
        tile(&mut c[2], "Total avg", format!("{:.0} µs", radio.delivery_us.avg + p.lat_us.avg), "adapter–service + processing (without the radio link)", lc(radio.delivery_us.avg + p.lat_us.avg));
    });
    ui.columns(4, |c| {
        tile(
            &mut c[0],
            "Processing avg",
            format!("{:.0} µs", p.lat_us.avg),
            "radio frame received to gamepad written (0.5 s average)",
            lc(p.lat_us.avg),
        );
        tile(
            &mut c[1],
            "Processing max",
            format!("{:.0} µs", p.lat_us.max),
            "worst value in the window",
            lc(p.lat_us.max),
        );
        tile(
            &mut c[2],
            "Input rate",
            format!("{:.0} Hz", p.inputs_hz),
            "input packets (GIP 0x20) per second",
            if p.inputs_hz > 100.0 || p.inputs_hz == 0.0 { OK } else { WARN },
        );
        tile(
            &mut c[3],
            "Largest gap",
            format!("{:.1} ms", p.gap_max_ms),
            "longest time between two input packets (expected ≈ 8 ms)",
            if p.gap_max_ms < 12.0 {
                OK
            } else if p.gap_max_ms < 30.0 {
                WARN
            } else {
                BAD
            },
        );
    });
    ui.label(RichText::new("Measured inside the service: from the arrival of the frame (including decryption) until the gamepad event is written. \
        \"Adapter–service\" compares the adapter timestamp with the arrival in the service, relative to the best case. The radio link itself is not included; the controller sends about every 8 ms.").small().color(DIM));
    let pts = |f: fn(&Hist) -> f64| hist.iter().map(|h| [h.t - now_t, f(h)]).collect::<Vec<_>>();
    time_plot("latplot", 150.0).legend(Legend::default()).include_y(0.0).y_axis_label("µs").show(ui, |pu| {
        pu.line(line("avg µs", pts(|h| h.lat_avg), OK));
        pu.line(line("max µs", pts(|h| h.lat_max), WARN));
    });
    time_plot("gapplot", 110.0).legend(Legend::default()).include_y(0.0).show(ui, |pu| {
        pu.line(line("largest gap ms", pts(|h| h.gap), BAD));
        pu.line(line("inputs/s ÷ 10", pts(|h| h.inputs_hz / 10.0), OK));
        pu.line(line("frames/s ÷ 10", pts(|h| h.frames_hz / 10.0), Color32::LIGHT_BLUE));
    });

    device(ui, p);
    section(ui, "Connection");
    egui::Grid::new("connection").num_columns(2).striped(true).spacing([16.0, 3.0]).show(ui, |ui| {
        let row = |ui: &mut egui::Ui, k: &str, v: String, c: Option<Color32>| {
            ui.label(k);
            let t = RichText::new(v).monospace();
            ui.label(if let Some(c) = c { t.color(c) } else { t });
            ui.end_row();
        };
        row(ui, "Signal (raw A/B)", format!("{} / {}", p.rssi[0], p.rssi[1]), None);
        row(ui, "SNR A/B", format!("{} / {}", p.snr[0], p.snr[1]), None);
        row(ui, "EVM A/B", format!("{} / {}", p.evm[0], p.evm[1]), None);
        row(ui, "Controller data rate", rate_name(p.rate), None);
        row(
            ui,
            "Last heard",
            format!("{:.1} ms", p.idle_ms),
            Some(if p.idle_ms < 50.0 {
                OK
            } else if p.idle_ms < 500.0 {
                WARN
            } else {
                BAD
            }),
        );
        row(ui, "Frames from controller", format!("{:.0} /s", p.frames_hz), None);
        row(ui, "Powered on (GIP)", if p.powered { "yes" } else { "no" }.into(), None);
        row(ui, "Authentication", p.auth.clone(), Some(if p.auth == "done" { OK } else { WARN }));
        row(
            ui,
            "Key / encrypted transmit",
            format!("{} / {}", if p.key { "yes" } else { "no" }, if p.enc { "yes" } else { "no" }),
            None,
        );
        row(
            ui,
            "Headset",
            if p.headset.rate > 0 {
                format!("{} · {} Hz · {} ch", p.headset.state, p.headset.rate, p.headset.ch)
            } else {
                p.headset.state.clone()
            },
            None,
        );
        row(
            ui,
            "Queue / resend",
            format!("{} / {}", p.downq, p.redo),
            Some(if p.downq + p.redo > 8 { WARN } else { DIM }),
        );
    });
    let rp = hist.iter().map(|h| [h.t - now_t, h.rssi[0] as f64]).collect::<Vec<_>>();
    let rq = hist.iter().map(|h| [h.t - now_t, h.rssi[1] as f64]).collect::<Vec<_>>();
    let sn = hist.iter().map(|h| [h.t - now_t, h.snr[0] as f64]).collect::<Vec<_>>();
    time_plot("rssiplot", 90.0).legend(Legend::default()).show(ui, |pu| {
        pu.line(line("Signal A", rp, OK));
        pu.line(line("Signal B", rq, Color32::LIGHT_BLUE));
        pu.line(line("SNR A", sn, WARN));
    });

    section(ui, "Transmissions to the controller (since start)");
    egui::Grid::new("tx").num_columns(5).striped(true).spacing([18.0, 3.0]).show(ui, |ui| {
        for h in ["Kind", "Delivered", "Lost", "Loss", "Retries"] {
            ui.label(RichText::new(h).strong());
        }
        ui.end_row();
        for (n, v) in [("Keepalive", p.tx.keepalive), ("Data", p.tx.data), ("Audio", p.tx.audio)] {
            let all = v[0] + v[1];
            let loss = if all > 0 { v[1] as f64 * 100.0 / all as f64 } else { 0.0 };
            ui.label(n);
            ui.label(RichText::new(v[0].to_string()).monospace());
            ui.label(RichText::new(v[1].to_string()).monospace());
            ui.label(RichText::new(format!("{loss:.1}%")).monospace().color(if loss < 2.0 {
                OK
            } else if loss < 10.0 {
                WARN
            } else {
                BAD
            }));
            ui.label(RichText::new(v[2].to_string()).monospace());
            ui.end_row();
        }
    });
    ui.label(
        RichText::new(format!(
            "dropped after 3 attempts: {}   ·   audio out of order: {}",
            p.tx.dropped, p.tx.out_of_order
        ))
        .small()
        .color(if p.tx.dropped + p.tx.out_of_order > 0 { WARN } else { DIM }),
    );
}

/// Realtek rate code (RX descriptor): 0-3 CCK, 4-11 OFDM, HT MCS from 0x0c, VHT from 0x2c
fn rate_name(r: i32) -> String {
    const L: [&str; 12] = ["1", "2", "5.5", "11", "6", "9", "12", "18", "24", "36", "48", "54"];
    match r {
        0..=11 => format!("{} Mbit/s", L[r as usize]),
        0x0c..=0x2b => format!("HT MCS {}", r - 0x0c),
        0x2c..=0x53 => format!("VHT {}SS MCS {}", (r - 0x2c) / 10 + 1, (r - 0x2c) % 10),
        _ => format!("Code {r}"),
    }
}

fn gip_cmd(c: u8) -> &'static str {
    match c {
        0x01 => "Acknowledge",
        0x02 => "Announce",
        0x03 => "Status",
        0x04 => "Identify",
        0x05 => "Power",
        0x06 => "Authentication",
        0x07 => "Guide button",
        0x08 => "Audio control",
        0x09 => "Rumble",
        0x0a => "LED",
        0x0b => "HID",
        0x0c => "Firmware",
        0x1e => "Extended",
        0x20 => "Inputs",
        0x60 => "Audio data",
        _ => "?",
    }
}

fn device(ui: &mut egui::Ui, p: &Pad) {
    section(ui, "Device");
    let names = ["Controller", "Headset"];
    let mut any = false;
    for (k, inf) in p.info.iter().enumerate() {
        let Some(i) = inf else { continue };
        any = true;
        egui::CollapsingHeader::new(
            RichText::new(format!("{}  {}:{}  firmware {}", names[k.min(1)], i.vid, i.pid, i.fw)).strong(),
        )
        .id_salt(("dev", k))
        .default_open(k == 0)
        .show(ui, |ui| {
            egui::Grid::new(("devgrid", k)).num_columns(2).striped(true).spacing([16.0, 3.0]).show(
                ui,
                |ui| {
                    let mut row = |a: &str, b: String| {
                        ui.label(a);
                        ui.label(RichText::new(b).monospace()).on_hover_text("Right click to copy");
                        ui.end_row();
                    };
                    row(
                        "Vendor / product",
                        format!("{}:{}{}", i.vid, i.pid, if i.vid == "045e" { "  (Microsoft)" } else { "" }),
                    );
                    row("Firmware", i.fw.clone());
                    row("Hardware", i.hw.clone());
                    if !i.serial.is_empty() {
                        row("Serial number", i.serial.clone());
                    }
                    if !i.fw_versions.is_empty() {
                        row("Versions (identify)", i.fw_versions.join(", "));
                    }
                    if !i.classes.is_empty() {
                        row("Classes", i.classes.join("\n"));
                    }
                    if !i.interfaces.is_empty() {
                        row("Interfaces", i.interfaces.join("\n"));
                    }
                    if !i.commands.is_empty() {
                        row(
                            "Device commands",
                            i.commands
                                .iter()
                                .map(|c| format!("{c:02x} {}", gip_cmd(*c)))
                                .collect::<Vec<_>>()
                                .join("\n"),
                        );
                    }
                    if !i.audio_formats.is_empty() {
                        row("Audio formats (raw)", i.audio_formats.clone());
                    }
                    if !i.caps_in.is_empty() || !i.caps_out.is_empty() {
                        row("Capabilities in / out", format!("{} / {}", i.caps_in, i.caps_out));
                    }
                    if i.hid_len > 0 {
                        row("HID descriptor", format!("{} bytes", i.hid_len));
                    }
                    for (sub, v) in &i.ext {
                        row(&format!("Extended 0x{:02x}", sub.parse::<u8>().unwrap_or(0)), v.clone());
                    }
                },
            );
        });
    }
    if !any {
        ui.label(RichText::new("No device data yet. It arrives when the controller announces itself (after switching on or reconnecting).").small().color(DIM));
    }
}

fn main() -> eframe::Result {
    let args: Vec<String> = std::env::args().collect();
    let demo = args.iter().position(|a| a == "--demo").map(|i| {
        args.get(i + 1).and_then(|n| n.parse::<u8>().ok()).map_or(2, |n| n.min(SLOTS)) // number of controllers
    });
    let overview = args.iter().any(|a| a == "--overview");
    let port = std::env::var("XWPAD_DIAG_PORT").ok().and_then(|p| p.parse::<u16>().ok()).unwrap_or(47820);
    let addr = args
        .iter()
        .position(|a| a == "--addr")
        .and_then(|i| args.get(i + 1).cloned())
        .unwrap_or(format!("127.0.0.1:{port}"));
    let opts = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([1360.0, 900.0])
            .with_min_inner_size([900.0, 600.0])
            .with_title("xwpad Dev"),
        ..Default::default()
    };
    eframe::run_native(
        "xwpad-dev",
        opts,
        Box::new(move |cc| {
            let ctx = cc.egui_ctx.clone();
            let repaint = move || ctx.request_repaint();
            let link = match demo {
                Some(n) => net::demo(n, repaint),
                None => net::start(addr, repaint),
            };
            Ok(Box::new(App::new(link, overview)))
        }),
    )
}
