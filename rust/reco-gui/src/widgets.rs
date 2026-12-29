//! Look of the window: colours, cards, buttons and the parts that show text.

use std::sync::Arc;

use eframe::egui::{
    self, Button, Color32, ColorImage, CornerRadius, FontId, Frame, Margin, Response, RichText,
    Stroke, TextStyle, TextureHandle, TextureOptions, Ui,
};

pub const ACCENT: Color32 = Color32::from_rgb(64, 112, 214);
pub const GREEN: Color32 = Color32::from_rgb(52, 160, 88);
pub const YELLOW: Color32 = Color32::from_rgb(204, 148, 30);
pub const RED: Color32 = Color32::from_rgb(196, 68, 58);
pub const GREY: Color32 = Color32::from_rgb(132, 136, 144);

pub fn apply_theme(context: &egui::Context) {
    context.all_styles_mut(|style| {
        for (text, size) in [
            (TextStyle::Heading, 19.0),
            (TextStyle::Body, 14.5),
            (TextStyle::Button, 14.5),
            (TextStyle::Small, 12.0),
        ] {
            style.text_styles.insert(text, FontId::proportional(size));
        }
        style
            .text_styles
            .insert(TextStyle::Monospace, FontId::monospace(13.0));
        style.spacing.item_spacing = egui::vec2(10.0, 9.0);
        style.spacing.button_padding = egui::vec2(16.0, 7.0);
        style.spacing.interact_size.y = 30.0;
        let widgets = &mut style.visuals.widgets;
        for widget in [
            &mut widgets.noninteractive,
            &mut widgets.inactive,
            &mut widgets.hovered,
            &mut widgets.active,
            &mut widgets.open,
        ] {
            widget.corner_radius = CornerRadius::same(5);
        }
        // Without a border, input fields are invisible on the light background.
        widgets.inactive.bg_stroke = Stroke::new(1.0_f32, GREY.gamma_multiply(0.45));
        style.visuals.selection.bg_fill = ACCENT;
        style.visuals.selection.stroke = Stroke::new(1.0_f32, Color32::WHITE);
    });
}

/// A framed block over the whole width. A colour draws the eye to it.
pub fn card(ui: &mut Ui, highlight: Option<Color32>, content: impl FnOnce(&mut Ui)) {
    let border = match highlight {
        Some(color) => Stroke::new(2.0_f32, color),
        None => ui.visuals().widgets.noninteractive.bg_stroke,
    };
    Frame::new()
        .fill(ui.visuals().faint_bg_color)
        .stroke(border)
        .corner_radius(CornerRadius::same(12))
        .inner_margin(Margin::same(16))
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            content(ui);
        });
}

pub fn app_icon() -> Arc<egui::IconData> {
    let png: &[u8] = if cfg!(target_os = "macos") {
        include_bytes!("../../../packaging/icons/reco-macos.png")
    } else {
        include_bytes!("../../../packaging/icons/reco.png")
    };
    Arc::new(eframe::icon_data::from_png_bytes(png).unwrap_or_default())
}

pub fn load_mark(context: &egui::Context) -> TextureHandle {
    let png = include_bytes!("../../../packaging/icons/mark.png");
    let icon = eframe::icon_data::from_png_bytes(png).unwrap_or_default();
    let size = [icon.width as usize, icon.height as usize];
    let image = ColorImage::from_rgba_unmultiplied(size, &icon.rgba);
    context.load_texture("mark", image, TextureOptions::LINEAR)
}

pub fn mark(ui: &mut Ui, texture: &TextureHandle, height: f32) {
    let tint = ui.visuals().strong_text_color();
    ui.add(
        egui::Image::new(texture)
            .fit_to_exact_size(texture.size_vec2() * (height / texture.size_vec2().y))
            .tint(tint),
    );
}

pub fn title(ui: &mut Ui, title: &str, explanation: &str) {
    ui.label(RichText::new(title).heading().strong());
    if !explanation.is_empty() {
        ui.label(RichText::new(explanation).color(GREY));
    }
}

/// The one button a person most likely wants now.
pub fn primary(ui: &mut Ui, enabled: bool, text: &str) -> Response {
    let button = Button::new(RichText::new(text).color(Color32::WHITE).strong()).fill(ACCENT);
    ui.add_enabled(enabled, button)
}

pub fn secondary(ui: &mut Ui, enabled: bool, text: &str) -> Response {
    ui.add_enabled(enabled, Button::new(text))
}

pub fn input(ui: &mut Ui, text: &mut String, hint: &str) -> Response {
    ui.add(
        egui::TextEdit::singleline(text)
            .hint_text(hint)
            .margin(Margin::symmetric(10, 8))
            .desired_width(f32::INFINITY),
    )
}

/// A link or code on a dark field, with a button that copies it.
pub fn copy_box(ui: &mut Ui, text: &str, size: f32, button: &str) {
    Frame::new()
        .fill(ui.visuals().extreme_bg_color)
        .corner_radius(CornerRadius::same(8))
        .inner_margin(Margin::symmetric(12, 10))
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            ui.add(egui::Label::new(RichText::new(text).monospace().size(size).strong()).wrap());
        });
    if primary(ui, true, button).clicked() {
        ui.ctx().copy_text(text.to_string());
    }
}

/// One row of the status card: a coloured dot, what it is about, and how it is.
pub fn status_row(ui: &mut Ui, color: Color32, name: &str, state: &str, details: &str) {
    let (dot, _) = ui.allocate_exact_size(egui::vec2(12.0, 18.0), egui::Sense::hover());
    ui.painter().circle_filled(dot.center(), 6.0, color);
    ui.label(RichText::new(name).color(GREY));
    ui.vertical(|ui| {
        ui.spacing_mut().item_spacing.y = 2.0;
        ui.label(RichText::new(state).strong());
        if !details.is_empty() {
            ui.label(RichText::new(details).small().color(GREY));
        }
    });
    ui.end_row();
}
