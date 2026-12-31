//! Short messages that float in the corner of the window and leave on their own.

use std::time::{Duration, Instant};

use eframe::egui::{
    self, Align2, Color32, CornerRadius, Frame, Margin, RichText, Sense, Stroke, vec2,
};

use crate::theme::{Palette, palette, strong};

const MOST: usize = 4;
const WIDTH: f32 = 290.0;
const FADE: f32 = 0.25;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    Info,
    Success,
    Warning,
    Error,
}

impl Kind {
    fn color(self, colors: Palette) -> Color32 {
        match self {
            Self::Info => colors.accent,
            Self::Success => colors.green,
            Self::Warning => colors.yellow,
            Self::Error => colors.red,
        }
    }

    fn lasts(self) -> Duration {
        Duration::from_secs(match self {
            Self::Info | Self::Success => 4,
            Self::Warning => 7,
            Self::Error => 10,
        })
    }
}

struct Toast {
    number: u64,
    kind: Kind,
    title: String,
    text: String,
    shown: Instant,
    until: Instant,
}

#[derive(Default)]
pub struct Toasts {
    list: Vec<Toast>,
    count: u64,
}

impl Toasts {
    /// The same message again only stays longer.
    pub fn add(&mut self, kind: Kind, title: &str, text: &str) {
        let now = Instant::now();
        let until = now + kind.lasts();
        if let Some(toast) = self
            .list
            .iter_mut()
            .find(|toast| toast.title == title && toast.text == text)
        {
            toast.until = until;
            return;
        }
        if self.list.len() == MOST {
            self.list.remove(0);
        }
        self.count += 1;
        self.list.push(Toast {
            number: self.count,
            kind,
            title: title.into(),
            text: text.into(),
            shown: now,
            until,
        });
    }

    pub fn show(&mut self, context: &egui::Context) {
        let now = Instant::now();
        self.list.retain(|toast| toast.until > now);
        if self.list.is_empty() {
            return;
        }
        let mut gone = None;
        let mut held = None;
        egui::Area::new(egui::Id::new("toasts"))
            .anchor(Align2::RIGHT_BOTTOM, vec2(-16.0, -16.0))
            .order(egui::Order::Tooltip)
            .show(context, |ui| {
                for toast in &self.list {
                    let age = now.duration_since(toast.shown).as_secs_f32();
                    let left = toast.until.duration_since(now).as_secs_f32();
                    ui.set_opacity((age.min(left) / FADE).clamp(0.05, 1.0));
                    let color = toast.kind.color(palette(ui));
                    let response = Frame::new()
                        .fill(ui.visuals().window_fill)
                        .stroke(Stroke::new(1.0_f32, ui.visuals().window_stroke.color))
                        .corner_radius(CornerRadius::same(12))
                        .shadow(ui.visuals().popup_shadow)
                        .inner_margin(Margin {
                            left: 18,
                            right: 14,
                            top: 11,
                            bottom: 11,
                        })
                        .show(ui, |ui| {
                            ui.set_width(WIDTH);
                            ui.spacing_mut().item_spacing.y = 3.0;
                            ui.label(strong(&toast.title, 14.0));
                            if !toast.text.is_empty() {
                                ui.label(RichText::new(&toast.text).small());
                            }
                        })
                        .response;
                    // A bar in the colour of the kind at the left edge.
                    let edge = response.rect.shrink2(vec2(8.0, 10.0));
                    let bar = egui::Rect::from_min_size(edge.min, vec2(3.0, edge.height()));
                    ui.painter().rect_filled(bar, CornerRadius::same(2), color);
                    let response = response
                        .interact(Sense::click())
                        .on_hover_text("Click to close");
                    if response.clicked() {
                        gone = Some(toast.number);
                    } else if response.hovered() {
                        held = Some(toast.number);
                    }
                }
            });
        for toast in &mut self.list {
            if held == Some(toast.number) {
                toast.until = toast.until.max(now + Duration::from_secs(2));
            }
        }
        self.list.retain(|toast| gone != Some(toast.number));
        context.request_repaint_after(Duration::from_millis(50));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn messages_do_not_pile_up() {
        let mut toasts = Toasts::default();
        toasts.add(Kind::Info, "a", "");
        toasts.add(Kind::Info, "a", "");
        assert_eq!(toasts.list.len(), 1);
        for title in ["b", "c", "d", "e"] {
            toasts.add(Kind::Error, title, "");
        }
        assert_eq!(toasts.list.len(), MOST);
        assert_eq!(toasts.list[0].title, "b");
    }
}
