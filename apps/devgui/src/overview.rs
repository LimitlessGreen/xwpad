// SPDX-License-Identifier: GPL-2.0-or-later
//! Overview: all controllers side by side, one card per used slot. The cards are as large as the window allows.
use crate::net::Pad;
use crate::{BAD, DIM, LEVELS, OK, WARN, pad};
use eframe::egui::{self, Align2, CornerRadius, FontId, Rect, Sense, Stroke, StrokeKind, Vec2, pos2, vec2};

const GAP: f32 = 10.0;
const MARGIN: f32 = 10.0;
const HEAD: f32 = 24.0;
const FOOT: f32 = 36.0;
const MIN_W: f32 = 250.0;
const MAX_W: f32 = 640.0;

fn card_height(w: f32) -> f32 {
    2.0 * MARGIN + HEAD + (w - 2.0 * MARGIN) * pad::ASPECT + FOOT
}

/// Columns and card width for `n` cards: the largest cards that fit without scrolling. If even the smallest do not fit,
/// as many columns as possible, and the view scrolls.
fn layout(n: usize, area: Vec2) -> (usize, f32) {
    let width = |cols: usize| ((area.x - GAP * (cols - 1) as f32) / cols as f32).min(MAX_W);
    let most = (((area.x + GAP) / (MIN_W + GAP)) as usize).max(1);
    let mut best = None;
    for cols in 1..=most.min(n.max(1)) {
        let rows = n.div_ceil(cols) as f32;
        let h = (area.y - GAP * (rows - 1.0)) / rows;
        let by_height = (h - HEAD - FOOT - 2.0 * MARGIN) / pad::ASPECT + 2.0 * MARGIN;
        let w = width(cols).min(by_height);
        if w >= MIN_W && best.is_none_or(|(_, b)| w > b) {
            best = Some((cols, w));
        }
    }
    best.unwrap_or_else(|| (most, width(most)))
}

/// Draws the cards and returns the slot that was clicked
pub fn show(ui: &mut egui::Ui, pads: &[Pad]) -> Option<u8> {
    let mut pads: Vec<&Pad> = pads.iter().collect();
    pads.sort_by_key(|p| p.slot);
    let mut clicked = None;
    egui::ScrollArea::vertical().auto_shrink(false).show(ui, |ui| {
        let area = vec2(ui.available_width(), ui.clip_rect().height().min(ui.available_height()));
        let (cols, w) = layout(pads.len(), area);
        ui.spacing_mut().item_spacing = Vec2::splat(GAP);
        for row in pads.chunks(cols) {
            ui.horizontal(|ui| {
                for p in row {
                    if card(ui, p, w) {
                        clicked = Some(p.slot);
                    }
                }
            });
        }
    });
    clicked
}

fn card(ui: &mut egui::Ui, p: &Pad, w: f32) -> bool {
    let (r, resp) = ui.allocate_exact_size(vec2(w, card_height(w)), Sense::click());
    if !ui.is_rect_visible(r) {
        return false;
    }
    let resp = resp.on_hover_cursor(egui::CursorIcon::PointingHand);
    let painter = ui.painter_at(r);
    let active = p.linked && pad::active(&p.pad);
    let v = ui.visuals();
    let text = v.strong_text_color();
    let lit = resp.hovered() || resp.has_focus();
    let fill = v.panel_fill.lerp_to_gamma(text, if lit { 0.07 } else { 0.03 });
    // The border lights up on any input, to see which controller is in whose hands
    let edge = if active { Stroke::new(2.0, OK) } else { v.widgets.noninteractive.bg_stroke };
    painter.rect(r, CornerRadius::same(8), fill, edge, StrokeKind::Inside);

    let inner = r.shrink(MARGIN);
    let small = FontId::proportional(11.0);

    // Head: state, slot and name on the left, battery on the right
    let y = inner.top() + 9.0;
    painter.circle_filled(pos2(inner.left() + 5.0, y), 4.5, if p.linked { OK } else { WARN });
    let (state, color) = match &p.battery {
        _ if !p.linked => ("disconnected", WARN),
        Some(b) => (LEVELS[b.level.min(3) as usize], if b.level <= 1 { BAD } else { OK }),
        None => ("", DIM),
    };
    let state = painter.text(pos2(inner.right(), y), Align2::RIGHT_CENTER, state, small.clone(), color);
    let name = Rect::from_min_max(r.min, pos2(state.left() - 8.0, r.max.y)); // long names end before the battery
    painter.with_clip_rect(name.intersect(painter.clip_rect())).text(
        pos2(inner.left() + 16.0, y),
        Align2::LEFT_CENTER,
        format!("{} · {}", p.slot, p.name),
        FontId::proportional(15.0),
        text,
    );

    let body =
        Rect::from_min_size(inner.min + vec2(0.0, HEAD), vec2(inner.width(), inner.width() * pad::ASPECT));
    // new_child does not move the cursor of the row, so the gap to the next card stays
    let mut child = ui.new_child(egui::UiBuilder::new().max_rect(body));
    let input = if p.linked { p.pad } else { Default::default() }; // no stale buttons after a disconnect
    pad::controller(&mut child, &input, body.width());
    if !p.linked {
        painter.rect_filled(body, CornerRadius::ZERO, fill.gamma_multiply(0.65));
    }

    // Foot: four values in equal columns
    let gap = if p.gap_max_ms < 12.0 {
        OK
    } else if p.gap_max_ms < 30.0 {
        WARN
    } else {
        BAD
    };
    let audio = if p.headset.state == "streaming" { ("on", OK) } else { ("–", DIM) };
    let values = [
        ("Inputs", format!("{:.0} Hz", p.inputs_hz), text),
        ("Gap", format!("{:.1} ms", p.gap_max_ms), gap),
        ("SNR A/B", format!("{} / {}", p.snr[0], p.snr[1]), text),
        ("Audio", audio.0.to_string(), audio.1),
    ];
    let col = inner.width() / values.len() as f32;
    for (i, (label, value, color)) in values.into_iter().enumerate() {
        let x = inner.left() + col * (i as f32 + 0.5);
        let (value, color) = if p.linked { (value, color) } else { ("–".into(), DIM) };
        painter.text(pos2(x, body.bottom() + 11.0), Align2::CENTER_CENTER, label, small.clone(), DIM);
        painter.text(
            pos2(x, body.bottom() + 27.0),
            Align2::CENTER_CENTER,
            value,
            FontId::monospace(12.0),
            color,
        );
    }
    resp.clicked()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cards_fit_the_window() {
        for area in [vec2(650.0, 370.0), vec2(1110.0, 670.0), vec2(2300.0, 1200.0)] {
            for n in 1..=16 {
                let (cols, w) = layout(n, area);
                assert!(cols >= 1 && w <= MAX_W);
                assert!(cols as f32 * (w + GAP) - GAP <= area.x + 0.1, "{n} cards in {area:?}: too wide");
            }
        }
    }

    #[test]
    fn no_scrolling_when_there_is_room() {
        for n in 1..=8 {
            let area = vec2(1650.0, 900.0);
            let (cols, w) = layout(n, area);
            let rows = n.div_ceil(cols) as f32;
            assert!(rows * (card_height(w) + GAP) - GAP <= area.y + 0.1, "{n} cards do not fit");
        }
    }
}
