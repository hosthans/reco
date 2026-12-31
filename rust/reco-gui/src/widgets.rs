//! Look of the window: colours, cards, buttons and the parts that show text.

use std::sync::Arc;

use crate::networks;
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
pub fn status_block(ui: &mut Ui, color: Color32, name: &str, state: &str, details: &str) {
    ui.spacing_mut().item_spacing.y = 3.0;
    ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = 6.0;
        let (dot, _) = ui.allocate_exact_size(egui::vec2(10.0, 14.0), egui::Sense::hover());
        ui.painter().circle_filled(dot.center(), 5.0, color);
        ui.label(RichText::new(name).small().color(GREY));
    });
    ui.label(RichText::new(state).size(16.0).strong());
    if !details.is_empty() {
        ui.label(RichText::new(details).small().color(GREY));
    }
}

pub struct Tab<'a> {
    pub name: &'a str,
    pub explanation: &'a str,
    pub running: bool,
}

pub fn tab_bar(ui: &mut Ui, tabs: &[Tab<'_>], selected: usize) -> usize {
    let mut chosen = selected;
    let width = ui.available_width() / tabs.len() as f32;
    let (bar, _) =
        ui.allocate_exact_size(egui::vec2(ui.available_width(), 56.0), egui::Sense::hover());
    for (index, tab) in tabs.iter().enumerate() {
        let left = bar.left() + width * index as f32;
        let area =
            egui::Rect::from_min_size(egui::pos2(left, bar.top()), egui::vec2(width, bar.height()));
        let response = ui
            .interact(area, ui.id().with(("tab", index)), egui::Sense::click())
            .on_hover_cursor(egui::CursorIcon::PointingHand);
        response.widget_info(|| {
            egui::WidgetInfo::selected(
                egui::WidgetType::SelectableLabel,
                true,
                index == selected,
                tab.name,
            )
        });
        if response.clicked() {
            chosen = index;
        }
        let active = index == selected;
        let painter = ui.painter();
        if response.hovered() || response.has_focus() {
            let fill = ui.visuals().widgets.hovered.weak_bg_fill;
            painter.rect_filled(area.shrink(2.0), CornerRadius::same(8), fill);
        }
        let color = if active {
            ACCENT
        } else {
            ui.visuals().text_color()
        };
        let name = painter.text(
            area.center_top() + egui::vec2(0.0, 9.0),
            egui::Align2::CENTER_TOP,
            tab.name,
            FontId::proportional(18.0),
            color,
        );
        if tab.running {
            painter.circle_filled(name.right_center() + egui::vec2(10.0, 0.0), 4.0, GREEN);
        }
        painter.text(
            area.center_top() + egui::vec2(0.0, 32.0),
            egui::Align2::CENTER_TOP,
            tab.explanation,
            FontId::proportional(12.0),
            GREY,
        );
        let (thickness, line) = if active {
            (3.0, ACCENT)
        } else {
            (1.0, GREY.gamma_multiply(0.35))
        };
        painter.rect_filled(
            egui::Rect::from_min_max(area.left_bottom() - egui::vec2(0.0, thickness), area.max),
            CornerRadius::ZERO,
            line,
        );
    }
    chosen
}

#[derive(Default)]
pub struct PasswordForm {
    first: String,
    second: String,
    pub wrong: bool,
}

pub fn password_form(ui: &mut Ui, form: &mut PasswordForm, new: bool) -> Option<String> {
    let field = |ui: &mut Ui, text: &mut String, hint: &str| {
        ui.add(
            egui::TextEdit::singleline(text)
                .password(true)
                .hint_text(hint)
                .margin(Margin::symmetric(10, 8))
                .desired_width(f32::INFINITY),
        )
    };
    let mut entered = field(ui, &mut form.first, "Password").lost_focus();
    if new {
        entered = field(ui, &mut form.second, "The same password again").lost_focus();
        ui.label(RichText::new("At least 8 characters. It cannot be recovered.").color(GREY));
    }
    if form.wrong {
        ui.colored_label(RED, "That did not work, is the password right?");
    }
    let complete = if new {
        form.first.len() >= 8 && form.first == form.second
    } else {
        !form.first.is_empty()
    };
    let enter = entered && ui.input(|input| input.key_pressed(egui::Key::Enter));
    if (primary(ui, complete, "Continue").clicked() || enter) && complete {
        form.second.clear();
        return Some(std::mem::take(&mut form.first));
    }
    None
}

const SIZES: [(u8, &str); 6] = [
    (24, "/24  the usual home network"),
    (16, "/16  very large network"),
    (25, "/25  128 addresses"),
    (26, "/26  64 addresses"),
    (28, "/28  16 addresses"),
    (30, "/30  4 addresses"),
];

pub struct NetworkForm {
    address: String,
    whole: bool,
    size: u8,
}

impl Default for NetworkForm {
    fn default() -> Self {
        Self {
            address: String::new(),
            whole: false,
            size: 24,
        }
    }
}

fn network_rows(ui: &mut Ui, shared: &mut Vec<String>, editable: bool) -> bool {
    let before = shared.len();
    shared.retain(|network| {
        let mut keep = true;
        Frame::new()
            .fill(ui.visuals().extreme_bg_color)
            .stroke(ui.visuals().widgets.noninteractive.bg_stroke)
            .corner_radius(CornerRadius::same(8))
            .inner_margin(Margin::symmetric(12, 4))
            .show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.horizontal(|ui| {
                    let device = network.ends_with("/32");
                    let kind = if device { "Device" } else { "Network" };
                    ui.allocate_ui_with_layout(
                        egui::vec2(66.0, 30.0),
                        egui::Layout::left_to_right(egui::Align::Center),
                        |ui| {
                            ui.set_min_width(66.0);
                            ui.label(RichText::new(kind).color(ACCENT).strong());
                        },
                    );
                    ui.monospace(network.trim_end_matches("/32"));
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        keep = !(editable && ui.small_button("Remove").clicked());
                        if !device {
                            let text = RichText::new(networks::describe(network));
                            ui.add(egui::Label::new(text.small().color(GREY)).truncate());
                        }
                    });
                });
            });
        keep
    });
    shared.len() != before
}

pub fn network_editor(
    ui: &mut Ui,
    form: &mut NetworkForm,
    shared: &mut Vec<String>,
    editable: bool,
) -> bool {
    let mut changed = network_rows(ui, shared, editable);
    if shared.is_empty() {
        ui.label(RichText::new("Nothing yet.").color(GREY));
    }
    if !editable {
        ui.label(RichText::new("Close the connection to change this.").color(GREY));
        return changed;
    }
    ui.add_space(4.0);
    ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = 4.0;
        ui.selectable_value(&mut form.whole, false, "One device");
        ui.selectable_value(&mut form.whole, true, "Whole network");
    });
    let hint = if form.whole {
        "192.168.1.0"
    } else {
        "192.168.1.50"
    };
    let count = format!("{} of {}", shared.len(), networks::MAX);
    let (field, clicked) = ui
        .horizontal(|ui| {
            let field = ui.add(
                egui::TextEdit::singleline(&mut form.address)
                    .hint_text(hint)
                    .char_limit(18)
                    .font(egui::TextStyle::Monospace)
                    .margin(Margin::symmetric(10, 8))
                    .desired_width(150.0),
            );
            if form.whole && !form.address.contains('/') {
                let selected = SIZES.iter().find(|size| size.0 == form.size);
                egui::ComboBox::from_id_salt("size")
                    .width(70.0)
                    .selected_text(selected.map_or(String::new(), |size| format!("/{}", size.0)))
                    .show_ui(ui, |ui| {
                        for (size, text) in SIZES {
                            ui.selectable_value(&mut form.size, size, text);
                        }
                    });
            }
            let ready = accept(form, shared).is_ok();
            let clicked = primary(ui, ready, "Add").clicked();
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                ui.label(RichText::new(count).small().color(GREY));
            });
            (field, clicked)
        })
        .inner;
    if field.changed() {
        form.address = form
            .address
            .chars()
            .map(|c| if c == ',' { '.' } else { c })
            .filter(|c| c.is_ascii_digit() || *c == '.' || *c == '/')
            .collect();
    }

    let accepted = match accept(form, shared) {
        Ok((entry, replaced)) => {
            let shown = entry.trim_end_matches("/32");
            let mut text = format!("Adds {shown}: {}", networks::describe(&entry));
            if replaced > 0 {
                let entries = if replaced == 1 { "entry" } else { "entries" };
                text.push_str(&format!(", replaces {replaced} {entries} inside it"));
            }
            ui.colored_label(GREEN, text);
            Some(entry)
        }
        Err(_) if form.address.is_empty() => {
            ui.label(
                RichText::new("Only addresses of private networks.")
                    .small()
                    .color(GREY),
            );
            None
        }
        Err(problem) => {
            let typing = field.has_focus() && form.address.matches('.').count() < 3;
            ui.colored_label(if typing { GREY } else { RED }, problem);
            None
        }
    };
    let enter = field.lost_focus() && ui.input(|input| input.key_pressed(egui::Key::Enter));
    if (clicked || enter)
        && let Some(entry) = accepted
    {
        shared.retain(|old| networks::replaced_by(std::slice::from_ref(old), &entry).is_empty());
        shared.push(entry);
        form.address.clear();
        changed = true;
    }
    changed
}

fn accept(form: &NetworkForm, shared: &[String]) -> Result<(String, usize), String> {
    let entry = networks::check(&form.address, form.whole.then_some(form.size))?;
    let replaced = networks::replaced_by(shared, &entry).len();
    if let Some(old) = networks::covered_by(shared, &entry) {
        let old = old.trim_end_matches("/32");
        return Err(format!("Already included in {old}."));
    }
    if shared.len() - replaced >= networks::MAX {
        return Err("The list is full, remove an entry first.".to_string());
    }
    Ok((entry, replaced))
}

/// A QR code, dark on white in both themes, so that a phone can read it.
pub fn qr_code(ui: &mut Ui, text: &str) {
    let Ok(code) = qrcodegen::QrCode::encode_text(text, qrcodegen::QrCodeEcc::Medium) else {
        return;
    };
    let dot = 4.0;
    let border = 4;
    let side = (code.size() + 2 * border) as f32 * dot;
    let (area, _) = ui.allocate_exact_size(egui::vec2(side, side), egui::Sense::hover());
    ui.painter().rect_filled(area, 0.0, Color32::WHITE);
    for y in 0..code.size() {
        for x in 0..code.size() {
            if code.get_module(x, y) {
                let at = egui::vec2((x + border) as f32, (y + border) as f32) * dot;
                let square = egui::Rect::from_min_size(area.min + at, egui::vec2(dot, dot));
                ui.painter().rect_filled(square, 0.0, Color32::BLACK);
            }
        }
    }
}
