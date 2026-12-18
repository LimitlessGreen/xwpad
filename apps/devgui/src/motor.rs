// SPDX-License-Identifier: GPL-2.0-or-later
//! Detailed motor test for one controller: manual sliders, single motor test, ramp with a marker for the perception threshold,
//! pulses and a full sequence. Sends "motors <slot> <lt> <rt> <left> <right>" (0-100) to xwpad.
//! The controller holds a command for about 2.5 s (duration byte 0xff), so a constant value is repeated every second.
// Loops over the four motors index several arrays at once.
#![allow(clippy::needless_range_loop)]
use crate::net::{Link, send};
use eframe::egui::{self, Color32, RichText};
use std::time::{Duration, Instant};

pub const NAMES: [&str; 4] = ["Left trigger", "Right trigger", "Left (strong)", "Right (weak)"];
const SHORT: [&str; 4] = ["LT", "RT", "Left", "Right"];

#[derive(PartialEq, Clone, Copy)]
enum Mode {
    Manual,
    Single,
    Ramp,
    Pulse,
    Sequence,
}

struct Seq {
    name: String,
    start: Instant,
    steps: Vec<(f64, [u8; 4])>,
    idx: usize,
    ramp: Option<usize>,
}

pub struct MotorTest {
    mode: Mode,
    hand: [u8; 4],
    hold: bool,
    sel: [bool; 4],
    level: u8,
    dur_ms: u32,
    ramp_from: u8,
    ramp_to: u8,
    ramp_step: u8,
    ramp_ms: u32,
    pulse_on: u32,
    pulse_off: u32,
    pulse_n: u32,
    seq: Option<Seq>,
    cur: [u8; 4],
    sent: [u8; 4],
    sent_at: Option<Instant>,
    results: Vec<String>,
}

impl Default for MotorTest {
    fn default() -> Self {
        Self {
            mode: Mode::Single,
            hand: [0; 4],
            hold: true,
            sel: [true, false, false, false],
            level: 60,
            dur_ms: 1000,
            ramp_from: 0,
            ramp_to: 100,
            ramp_step: 5,
            ramp_ms: 600,
            pulse_on: 60,
            pulse_off: 200,
            pulse_n: 8,
            seq: None,
            cur: [0; 4],
            sent: [0; 4],
            sent_at: None,
            results: vec![],
        }
    }
}

fn pick(sel: [bool; 4], v: u8) -> [u8; 4] {
    sel.map(|s| if s { v } else { 0 })
}

impl MotorTest {
    fn run(&mut self, name: String, steps: Vec<(f64, [u8; 4])>, ramp: Option<usize>) {
        let mut steps = steps;
        let end = steps.last().map(|s| s.0).unwrap_or(0.0);
        steps.push((end + 0.001, [0; 4])); // always end with all motors off
        self.seq = Some(Seq { name, start: Instant::now(), steps, idx: 0, ramp });
    }
    pub fn stop(&mut self) {
        self.seq = None;
        self.hand = [0; 4];
        self.cur = [0; 4];
    }
    pub fn busy(&self) -> bool {
        self.seq.is_some()
    }

    /// Call every frame: runs due steps and sends them
    pub fn tick(&mut self, ctx: &egui::Context, link: &Link, slot: u8, linked: bool) {
        if let Some(s) = &mut self.seq {
            let t = s.start.elapsed().as_secs_f64();
            while s.idx < s.steps.len() && s.steps[s.idx].0 <= t {
                self.cur = s.steps[s.idx].1;
                s.idx += 1;
            }
            if s.idx >= s.steps.len() {
                self.seq = None;
            }
            ctx.request_repaint_after(Duration::from_millis(5));
        } else if self.mode == Mode::Manual {
            self.cur = self.hand;
        }
        let changed = self.cur != self.sent;
        let refresh = (self.seq.is_some() || self.hold)
            && self.cur.iter().any(|&v| v > 0)
            && self.sent_at.is_none_or(|t| t.elapsed() > Duration::from_secs(1));
        if linked && (changed || refresh) {
            let [a, b, c, d] = self.cur;
            send(link, &format!("motors {slot} {a} {b} {c} {d}"));
            self.sent = self.cur;
            self.sent_at = Some(Instant::now());
        }
    }

    fn motor_choice(&mut self, ui: &mut egui::Ui) {
        ui.horizontal(|ui| {
            ui.label("Motors:");
            for i in 0..4 {
                ui.checkbox(&mut self.sel[i], SHORT[i]);
            }
        });
    }

    pub fn ui(&mut self, ui: &mut egui::Ui, game: [u16; 2]) {
        let dim = Color32::from_rgb(120, 124, 132);
        // Live view of what is being sent to the controller
        ui.horizontal(|ui| {
            for i in 0..4 {
                let v = self.cur[i] as f32 / 100.0;
                ui.vertical(|ui| {
                    ui.label(RichText::new(SHORT[i]).small().color(dim));
                    ui.add(
                        egui::ProgressBar::new(v)
                            .desired_width(80.0)
                            .text(format!("{}%", self.cur[i]))
                            .fill(crate::pad::ACCENT),
                    );
                });
            }
        });
        ui.label(
            RichText::new(format!("last request from a game: strong {} weak {} (0-65535)", game[0], game[1]))
                .small()
                .color(dim),
        );
        ui.add_space(4.0);
        ui.add_enabled_ui(!self.busy(), |ui| {
            ui.horizontal(|ui| {
                for (m, n) in [
                    (Mode::Single, "Single"),
                    (Mode::Ramp, "Ramp"),
                    (Mode::Pulse, "Pulses"),
                    (Mode::Sequence, "Sequence"),
                    (Mode::Manual, "Manual"),
                ] {
                    if ui.selectable_label(self.mode == m, n).clicked() {
                        if self.mode == Mode::Manual {
                            self.hand = [0; 4];
                        }
                        self.mode = m;
                    }
                }
            });
        });
        ui.separator();
        let busy = self.busy();
        match self.mode {
            Mode::Manual => {
                egui::Grid::new("hand").num_columns(2).show(ui, |ui| {
                    for i in 0..4 {
                        ui.label(NAMES[i]);
                        ui.add(egui::Slider::new(&mut self.hand[i], 0..=100).suffix("%"));
                        ui.end_row();
                    }
                });
                ui.checkbox(&mut self.hold, "hold (repeat every second, otherwise it stops after ≈ 2.5 s)");
            }
            Mode::Single => {
                ui.add_enabled_ui(!busy, |ui| {
                    ui.add(egui::Slider::new(&mut self.level, 1..=100).text("Strength").suffix("%"));
                    ui.add(
                        egui::Slider::new(&mut self.dur_ms, 50..=5000)
                            .text("Duration")
                            .suffix(" ms")
                            .logarithmic(true),
                    );
                    ui.horizontal(|ui| {
                        for i in 0..4 {
                            if ui.button(SHORT[i]).clicked() {
                                let mut v = [0; 4];
                                v[i] = self.level;
                                self.run(
                                    format!("{} {}% {} ms", NAMES[i], self.level, self.dur_ms),
                                    vec![(0.0, v), (self.dur_ms as f64 / 1000.0, [0; 4])],
                                    None,
                                );
                            }
                        }
                        if ui.button("All").clicked() {
                            self.run(
                                format!("All {}% {} ms", self.level, self.dur_ms),
                                vec![(0.0, [self.level; 4]), (self.dur_ms as f64 / 1000.0, [0; 4])],
                                None,
                            );
                        }
                    });
                });
                ui.label(RichText::new("Check: does exactly the selected motor run, as strong as expected, and does it stop after the duration?").small().color(dim));
            }
            Mode::Ramp => {
                ui.add_enabled_ui(!busy, |ui| {
                    self.motor_choice(ui);
                    ui.add(egui::Slider::new(&mut self.ramp_from, 0..=100).text("From").suffix("%"));
                    ui.add(egui::Slider::new(&mut self.ramp_to, 0..=100).text("To").suffix("%"));
                    ui.add(egui::Slider::new(&mut self.ramp_step, 1..=25).text("Step").suffix("%"));
                    ui.add(egui::Slider::new(&mut self.ramp_ms, 100..=3000).text("Per step").suffix(" ms"));
                    let (up, down) =
                        ui.horizontal(|ui| (ui.button("Up").clicked(), ui.button("Down").clicked())).inner;
                    if (up || down) && self.sel.iter().any(|&s| s) {
                        let (a, b) = (self.ramp_from.min(self.ramp_to), self.ramp_from.max(self.ramp_to));
                        let mut lv: Vec<u8> = (a..=b).step_by(self.ramp_step.max(1) as usize).collect();
                        if down {
                            lv.reverse();
                        }
                        let st = self.ramp_ms as f64 / 1000.0;
                        let steps = lv
                            .iter()
                            .enumerate()
                            .map(|(k, &v)| (k as f64 * st, pick(self.sel, v)))
                            .chain([(lv.len() as f64 * st, [0; 4])])
                            .collect();
                        let names: Vec<_> = (0..4).filter(|&i| self.sel[i]).map(|i| SHORT[i]).collect();
                        let which = (0..4).find(|&i| self.sel[i]);
                        self.run(
                            format!("Ramp {} {}", names.join("+"), if down { "down" } else { "up" }),
                            steps,
                            which,
                        );
                    }
                });
                if let Some(s) = &self.seq
                    && let Some(i) = s.ramp
                    && ui
                        .add(
                            egui::Button::new(
                                RichText::new(format!("I can feel it / it changed ({}%)", self.cur[i]))
                                    .strong(),
                            )
                            .min_size(egui::vec2(260.0, 32.0)),
                        )
                        .clicked()
                {
                    self.results.push(format!(
                        "{}: marker at {}% after {:.1} s",
                        s.name,
                        self.cur[i],
                        s.start.elapsed().as_secs_f64()
                    ));
                }
                ui.label(
                    RichText::new(
                        "Up: press as soon as the motor starts (threshold). Down: as soon as it stops.",
                    )
                    .small()
                    .color(dim),
                );
            }
            Mode::Pulse => {
                ui.add_enabled_ui(!busy, |ui| {
                    self.motor_choice(ui);
                    ui.add(egui::Slider::new(&mut self.level, 1..=100).text("Strength").suffix("%"));
                    ui.add(
                        egui::Slider::new(&mut self.pulse_on, 10..=1000)
                            .text("On")
                            .suffix(" ms")
                            .logarithmic(true),
                    );
                    ui.add(
                        egui::Slider::new(&mut self.pulse_off, 10..=1000)
                            .text("Off")
                            .suffix(" ms")
                            .logarithmic(true),
                    );
                    ui.add(egui::Slider::new(&mut self.pulse_n, 1..=50).text("Count"));
                    if ui.button("Start pulses").clicked() && self.sel.iter().any(|&s| s) {
                        let (on, off) = (self.pulse_on as f64 / 1000.0, self.pulse_off as f64 / 1000.0);
                        let steps = (0..self.pulse_n)
                            .flat_map(|k| {
                                let t = k as f64 * (on + off);
                                [(t, pick(self.sel, self.level)), (t + on, [0; 4])]
                            })
                            .collect();
                        self.run(
                            format!(
                                "{} pulses {} ms on / {} ms off",
                                self.pulse_n, self.pulse_on, self.pulse_off
                            ),
                            steps,
                            None,
                        );
                    }
                });
                ui.label(
                    RichText::new(
                        "Short pulses reveal lost or late commands: every single pulse must be noticeable.",
                    )
                    .small()
                    .color(dim),
                );
            }
            Mode::Sequence => {
                ui.add_enabled_ui(!busy, |ui| {
                    ui.add(egui::Slider::new(&mut self.level, 1..=100).text("Strength").suffix("%"));
                    if ui.button("All motors in turn, then together").clicked() {
                        let mut steps = vec![];
                        let mut t = 0.0;
                        for i in 0..4 {
                            let mut v = [0; 4];
                            v[i] = self.level;
                            steps.push((t, v));
                            steps.push((t + 1.0, [0; 4]));
                            t += 1.6;
                        }
                        steps.push((t, [self.level; 4]));
                        steps.push((t + 1.0, [0; 4]));
                        self.run("Sequence LT, RT, left, right, all".into(), steps, None);
                    }
                });
                ui.label(RichText::new("Like the motor test in the header, but for this controller only and with adjustable strength.").small().color(dim));
            }
        }
        if let Some(s) = &self.seq {
            let total = s.steps.last().map(|x| x.0).unwrap_or(1.0).max(0.001);
            let t = s.start.elapsed().as_secs_f64();
            ui.horizontal(|ui| {
                ui.add(egui::ProgressBar::new((t / total) as f32).desired_width(240.0).text(format!(
                    "{} · {:.1}/{:.1} s",
                    s.name,
                    t.min(total),
                    total
                )));
            });
        }
        ui.horizontal(|ui| {
            if ui
                .add(egui::Button::new(RichText::new("Stop").strong()).fill(Color32::from_rgb(120, 40, 40)))
                .clicked()
            {
                self.stop();
            }
            if !self.results.is_empty() && ui.small_button("Clear markers").clicked() {
                self.results.clear();
            }
        });
        for r in &self.results {
            ui.label(RichText::new(r).monospace().small());
        }
    }
}
