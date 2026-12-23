// SPDX-License-Identifier: GPL-2.0-or-later
//! Drawing code: front view of the controller with all buttons, sticks with trail and dead zone, triggers as bars.
use crate::net::Input;
use eframe::egui::{Align2, Color32, CornerRadius, FontId, Pos2, Rect, Sense, Stroke, Ui, Vec2, pos2, vec2};

// GIP packet 0x20, bit numbers in the button word (as in src/linux/gamepad.cpp)
pub const BUTTONS: [(u16, &str); 15] = [
    (4, "A"),
    (5, "B"),
    (6, "X"),
    (7, "Y"),
    (12, "LB"),
    (13, "RB"),
    (14, "LS"),
    (15, "RS"),
    (8, "↑"),
    (9, "↓"),
    (10, "←"),
    (11, "→"),
    (3, "View"),
    (2, "Menu"),
    (0, "Sync"),
];
/// Any button, or a trigger or stick clearly away from rest
pub fn active(s: &Input) -> bool {
    let out = |x: i32, y: i32| (x as f32).hypot(y as f32) / 32767.0 > DEADZONE;
    s.buttons != 0 || s.guide || s.share || s.lt.max(s.rt) > 100 || out(s.lx, s.ly) || out(s.rx, s.ry)
}
pub fn pressed(b: u16, bit: u16) -> bool {
    b >> bit & 1 != 0
}

pub const ACCENT: Color32 = Color32::from_rgb(16, 124, 16); // green
const BODY: Color32 = Color32::from_rgb(44, 47, 54);
const EDGE: Color32 = Color32::from_rgb(70, 74, 84);
const OFF: Color32 = Color32::from_rgb(64, 68, 78);
const LABEL: Color32 = Color32::from_rgb(200, 204, 212);
/// XInput stick dead zone (XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE), for orientation only
pub const DEADZONE: f32 = 7849.0 / 32767.0;

/// Height of the controller drawing relative to its width
pub const ASPECT: f32 = 0.66;

pub fn controller(ui: &mut Ui, s: &Input, width: f32) {
    let (resp, p) = ui.allocate_painter(vec2(width, width * ASPECT), Sense::hover());
    let r = resp.rect;
    let c = pos2(r.center().x, r.top() + width * 0.36);
    let k = width / 2.0;
    let font = |size: f32| (size * (width / 480.0).min(1.0)).max(7.5); // smaller text in small drawings
    let at = |x: f32, y: f32| c + vec2(x * k, y * k);
    let on = |bit| pressed(s.buttons, bit);

    // Triggers at the top: bars with fill level (0-1023)
    for (x, v, n) in [(-0.62, s.lt, "LT"), (0.62, s.rt, "RT")] {
        let rr = Rect::from_center_size(at(x, -0.60), vec2(0.34 * k, 0.09 * k));
        p.rect_filled(rr, CornerRadius::same(4), OFF);
        let f = (v as f32 / 1023.0).clamp(0.0, 1.0);
        p.rect_filled(
            Rect::from_min_size(rr.min, vec2(rr.width() * f, rr.height())),
            CornerRadius::same(4),
            ACCENT,
        );
        p.text(
            rr.center(),
            Align2::CENTER_CENTER,
            format!("{n} {v}"),
            FontId::monospace(font(11.0)),
            Color32::WHITE,
        );
    }
    // Shoulder buttons
    for (x, bit, n) in [(-0.6, 12, "LB"), (0.6, 13, "RB")] {
        let rr = Rect::from_center_size(at(x, -0.46), vec2(0.40 * k, 0.08 * k));
        p.rect_filled(rr, CornerRadius::same(8), if on(bit) { ACCENT } else { OFF });
        p.text(rr.center(), Align2::CENTER_CENTER, n, FontId::proportional(font(11.0)), LABEL);
    }
    // Body: centre part and two grips
    for (x, y, rad) in [(-0.55, 0.0, 0.40), (0.55, 0.0, 0.40), (-0.62, 0.30, 0.26), (0.62, 0.30, 0.26)] {
        p.circle_filled(at(x, y), rad * k, BODY);
    }
    p.rect_filled(
        Rect::from_min_max(at(-0.58, -0.38), at(0.58, 0.28)),
        CornerRadius::same((0.12 * k) as u8),
        BODY,
    );
    p.circle_stroke(at(0.0, -0.26), 0.075 * k, Stroke::new(1.0, EDGE));

    // Sticks: well, cap moved by deflection, green when clicked
    let stick = |x: f32, y: f32, sx: i32, sy: i32, click: bool| {
        let base = at(x, y);
        let rad = 0.13 * k;
        p.circle_filled(base, rad, Color32::from_rgb(28, 30, 35));
        let off = vec2(sx as f32 / 32767.0, -(sy as f32) / 32767.0) * rad * 0.55;
        p.circle_filled(base + off, rad * 0.68, if click { ACCENT } else { OFF });
        p.circle_stroke(base + off, rad * 0.68, Stroke::new(1.5, EDGE));
    };
    stick(-0.55, -0.12, s.lx, s.ly, on(14));
    stick(0.27, 0.14, s.rx, s.ry, on(15));

    // D-pad
    let d = at(-0.27, 0.14);
    let a = 0.045 * k;
    let len = 0.075 * k;
    p.rect_filled(Rect::from_center_size(d, vec2(a, a)), CornerRadius::ZERO, OFF);
    for (bit, dir) in [(8, vec2(0.0, -1.0)), (9, vec2(0.0, 1.0)), (10, vec2(-1.0, 0.0)), (11, vec2(1.0, 0.0))]
    {
        let ctr = d + dir * (a * 0.5 + len * 0.5);
        let size = if dir.x == 0.0 { vec2(a, len) } else { vec2(len, a) };
        p.rect_filled(
            Rect::from_center_size(ctr, size),
            CornerRadius::same(3),
            if on(bit) { ACCENT } else { OFF },
        );
    }

    // A B X Y in their colours
    let f = at(0.55, -0.12);
    let o = 0.09 * k;
    let br = 0.045 * k;
    for (bit, n, dv, col) in [
        (4, "A", vec2(0.0, 1.0), Color32::from_rgb(96, 186, 70)),
        (5, "B", vec2(1.0, 0.0), Color32::from_rgb(222, 60, 60)),
        (6, "X", vec2(-1.0, 0.0), Color32::from_rgb(48, 130, 230)),
        (7, "Y", vec2(0.0, -1.0), Color32::from_rgb(240, 190, 40)),
    ] {
        let ctr = f + dv * o;
        if on(bit) {
            p.circle_filled(ctr, br, col);
            p.text(ctr, Align2::CENTER_CENTER, n, FontId::proportional(font(13.0)), Color32::BLACK);
        } else {
            p.circle_filled(ctr, br, OFF);
            p.text(ctr, Align2::CENTER_CENTER, n, FontId::proportional(font(13.0)), col);
        }
    }

    // View, Share, Menu, Guide
    let small = |x: f32, y: f32, lit: bool, n: &str| {
        let ctr = at(x, y);
        p.circle_filled(ctr, 0.03 * k, if lit { ACCENT } else { OFF });
        if width >= 380.0 {
            // no room for these labels in small drawings
            p.text(ctr + vec2(0.0, 0.055 * k), Align2::CENTER_CENTER, n, FontId::proportional(9.0), LABEL);
        }
    };
    small(-0.13, -0.12, on(3), "View");
    small(0.13, -0.12, on(2), "Menu");
    small(0.0, -0.05, s.share, "Share");
    p.circle_filled(at(0.0, -0.26), 0.06 * k, if s.guide { Color32::WHITE } else { OFF });
    p.text(
        at(0.0, -0.26),
        Align2::CENTER_CENTER,
        "X",
        FontId::proportional(font(14.0)),
        if s.guide { ACCENT } else { LABEL },
    );
}

/// Phosphor colour (P31 green) with opacity 0-1
fn phosphor(a: f32) -> Color32 {
    Color32::from_rgba_unmultiplied(80, 255, 120, (a.clamp(0.0, 1.0) * 255.0) as u8)
}

/// Catmull-Rom spline through the points with `sub` intermediate points per segment; time is interpolated linearly
fn smooth(pts: &[(f64, f32, f32)], sub: usize) -> Vec<(f64, f32, f32)> {
    if pts.len() < 3 {
        return pts.to_vec();
    }
    let mut out = Vec::with_capacity(pts.len() * sub);
    for i in 0..pts.len() - 1 {
        let p0 = pts[i.saturating_sub(1)];
        let p1 = pts[i];
        let p2 = pts[i + 1];
        let p3 = pts[(i + 2).min(pts.len() - 1)];
        for s in 0..sub {
            let t = s as f32 / sub as f32;
            let (t2, t3) = (t * t, t * t * t);
            let cr = |a: f32, b: f32, c: f32, d: f32| {
                0.5 * (2.0 * b
                    + (c - a) * t
                    + (2.0 * a - 5.0 * b + 4.0 * c - d) * t2
                    + (3.0 * b - a - 3.0 * c + d) * t3)
            };
            out.push((
                p1.0 + (p2.0 - p1.0) * t as f64,
                cr(p0.1, p1.1, p2.1, p3.1),
                cr(p0.2, p1.2, p2.2, p3.2),
            ));
        }
    }
    out.push(*pts.last().unwrap());
    out
}

/// Large stick view in the style of an oscilloscope (XY mode, phosphor screen): grid, dead zone, glowing trail, values.
/// `trail`: (time in s, x, y); points older than `glow` seconds are hidden, the brightness decays exponentially in between.
#[allow(clippy::too_many_arguments)]
pub fn stick_plot(
    ui: &mut Ui,
    name: &str,
    x: i32,
    y: i32,
    trail: &[(f64, i32, i32)],
    now: f64,
    glow: f32,
    smoothed: bool,
    size: f32,
) {
    let (resp, p) = ui.allocate_painter(vec2(size, size + 18.0), Sense::hover());
    let r = Rect::from_min_size(resp.rect.min, Vec2::splat(size));
    let c = r.center();
    let rad = size * 0.46;
    let to = |x: f32, y: f32| -> Pos2 { c + vec2(x / 32767.0, -y / 32767.0) * rad };
    // Screen: almost black with a green tint, 8x8 grid with tick marks on the axes
    p.rect_filled(r, CornerRadius::same(10), Color32::from_rgb(6, 14, 9));
    let grid = Color32::from_rgba_unmultiplied(80, 255, 120, 22);
    for k in -4..=4 {
        let f = k as f32 / 4.0;
        p.line_segment(
            [c + vec2(f * rad, -rad), c + vec2(f * rad, rad)],
            Stroke::new(if k == 0 { 1.0 } else { 0.5 }, grid),
        );
        p.line_segment(
            [c + vec2(-rad, f * rad), c + vec2(rad, f * rad)],
            Stroke::new(if k == 0 { 1.0 } else { 0.5 }, grid),
        );
    }
    for k in -20..=20 {
        let f = k as f32 / 20.0 * rad;
        p.line_segment([c + vec2(f, -2.5), c + vec2(f, 2.5)], Stroke::new(0.5, grid));
        p.line_segment([c + vec2(-2.5, f), c + vec2(2.5, f)], Stroke::new(0.5, grid));
    }
    p.circle_stroke(c, rad, Stroke::new(0.8, Color32::from_rgba_unmultiplied(80, 255, 120, 40)));
    p.circle_filled(c, rad * DEADZONE, Color32::from_rgba_unmultiplied(255, 70, 50, 28));

    // Beam: wide, faint glow below a thin, bright core
    let glow = glow.max(0.02) as f64;
    let raw: Vec<(f64, f32, f32)> = trail
        .iter()
        .filter(|q| now - q.0 <= glow)
        .map(|q| (q.0, q.1 as f32, q.2 as f32))
        .chain(std::iter::once((now, x as f32, y as f32)))
        .collect();
    let pts = if smoothed { smooth(&raw, 6) } else { raw };
    let tau = glow / 3.0; // down to about 5% after `glow` seconds
    for w in pts.windows(2) {
        let a = (-((now - w[1].0).max(0.0) / tau)).exp() as f32;
        let seg = [to(w[0].1, w[0].2), to(w[1].1, w[1].2)];
        p.line_segment(seg, Stroke::new(6.0, phosphor(a * 0.10)));
        p.line_segment(seg, Stroke::new(1.6, phosphor(a * 0.9)));
    }
    let dot = to(x as f32, y as f32);
    p.circle_filled(dot, 9.0, phosphor(0.12));
    p.circle_filled(dot, 3.5, Color32::from_rgb(210, 255, 220));
    let mag = ((x as f32).hypot(y as f32) / 32767.0 * 100.0).min(141.0);
    p.text(r.left_top() + vec2(8.0, 6.0), Align2::LEFT_TOP, name, FontId::monospace(11.0), phosphor(0.7));
    p.text(
        pos2(r.center().x, r.bottom() + 9.0),
        Align2::CENTER_CENTER,
        format!("x {x:+6}  y {y:+6}  {mag:3.0}%"),
        FontId::monospace(11.0),
        LABEL,
    );
}

pub fn trigger_bar(ui: &mut Ui, name: &str, v: i32, peak: i32, width: f32) {
    let (resp, p) = ui.allocate_painter(vec2(width, 22.0), Sense::hover());
    let r = resp.rect;
    p.rect_filled(r, CornerRadius::same(4), Color32::from_rgb(24, 26, 31));
    let f = (v as f32 / 1023.0).clamp(0.0, 1.0);
    p.rect_filled(Rect::from_min_size(r.min, vec2(r.width() * f, r.height())), CornerRadius::same(4), ACCENT);
    let px = r.left() + r.width() * (peak as f32 / 1023.0).clamp(0.0, 1.0);
    p.line_segment(
        [pos2(px, r.top()), pos2(px, r.bottom())],
        Stroke::new(2.0, Color32::from_rgb(240, 190, 40)),
    );
    p.text(
        r.left_center() + vec2(6.0, 0.0),
        Align2::LEFT_CENTER,
        format!("{name}  {v:4} / 1023  ({:3.0}%)", f * 100.0),
        FontId::monospace(11.0),
        Color32::WHITE,
    );
}
