//! Look of the window: colours, cards, buttons and the parts that show text.

use std::sync::Arc;

use crate::networks;
use crate::theme::{CARD_RADIUS, CONTROL_RADIUS, palette, semibold, strong};
use eframe::egui::{
    self, Button, Color32, ColorImage, CornerRadius, Frame, Margin, Response, RichText, Shadow,
    Stroke, StrokeKind, TextureHandle, TextureOptions, Ui,
};

/// A raised block over the whole width. A colour draws the eye to it.
pub fn card(ui: &mut Ui, highlight: Option<Color32>, content: impl FnOnce(&mut Ui)) {
    let colors = palette(ui);
    let border = match highlight {
        Some(color) => Stroke::new(1.5_f32, color.gamma_multiply(0.7)),
        None => Stroke::new(1.0_f32, colors.border),
    };
    Frame::new()
        .fill(colors.surface)
        .stroke(border)
        .shadow(Shadow {
            offset: [0, 2],
            blur: 12,
            spread: 0,
            color: Color32::from_black_alpha(14),
        })
        .corner_radius(CornerRadius::same(CARD_RADIUS))
        .inner_margin(Margin::same(20))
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
    ui.label(strong(title, 17.0));
    if !explanation.is_empty() {
        ui.label(RichText::new(explanation).color(palette(ui).muted));
    }
}

/// The one button a person most likely wants now.
pub fn primary(ui: &mut Ui, enabled: bool, text: &str) -> Response {
    let fill = palette(ui).fill;
    ui.scope(|ui| {
        let widgets = &mut ui.visuals_mut().widgets;
        for (widget, color) in [
            (&mut widgets.noninteractive, fill),
            (&mut widgets.inactive, fill),
            (
                &mut widgets.hovered,
                fill.lerp_to_gamma(Color32::WHITE, 0.12),
            ),
            (
                &mut widgets.active,
                fill.lerp_to_gamma(Color32::BLACK, 0.18),
            ),
        ] {
            widget.weak_bg_fill = color;
            widget.bg_stroke = Stroke::NONE;
        }
        let label = strong(text, 14.0).color(Color32::WHITE);
        ui.add_enabled(enabled, Button::new(label))
    })
    .inner
}

pub fn secondary(ui: &mut Ui, enabled: bool, text: &str) -> Response {
    ui.add_enabled(enabled, Button::new(text))
}

/// For what removes something.
pub fn danger(ui: &mut Ui, enabled: bool, text: &str) -> Response {
    let red = palette(ui).red;
    ui.add_enabled(enabled, Button::new(RichText::new(text).color(red)))
}

/// A switch at the right of its label.
pub fn toggle(ui: &mut Ui, on: &mut bool, label: &str, explanation: &str) -> bool {
    let colors = palette(ui);
    let mut changed = false;
    ui.horizontal(|ui| {
        ui.vertical(|ui| {
            ui.set_width((ui.available_width() - 60.0).max(100.0));
            ui.spacing_mut().item_spacing.y = 2.0;
            ui.label(strong(label, 14.0));
            ui.label(RichText::new(explanation).small().color(colors.muted));
        });
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            let (area, mut response) =
                ui.allocate_exact_size(egui::vec2(42.0, 24.0), egui::Sense::click());
            if response.clicked() {
                *on = !*on;
                changed = true;
                response.mark_changed();
            }
            response.widget_info(|| {
                egui::WidgetInfo::selected(egui::WidgetType::Checkbox, true, *on, label)
            });
            let how = ui.ctx().animate_bool(response.id, *on);
            let track = if *on { colors.fill } else { colors.border };
            let painter = ui.painter();
            painter.rect_filled(area, CornerRadius::same(12), track);
            if response.has_focus() || response.hovered() {
                painter.rect_stroke(
                    area.expand(2.0),
                    CornerRadius::same(14),
                    Stroke::new(1.0_f32, colors.accent),
                    StrokeKind::Outside,
                );
            }
            let x = egui::lerp(area.left() + 12.0..=area.right() - 12.0, how);
            painter.circle_filled(egui::pos2(x, area.center().y), 9.0, Color32::WHITE);
        });
    });
    changed
}

/// A small rounded label: what it is about and how it is.
pub fn chip(ui: &mut Ui, name: &str, value: &str) {
    let colors = palette(ui);
    Frame::new()
        .fill(colors.sunken)
        .corner_radius(CornerRadius::same(12))
        .inner_margin(Margin::symmetric(10, 4))
        .show(ui, |ui| {
            ui.spacing_mut().interact_size.y = 0.0;
            ui.horizontal(|ui| {
                ui.spacing_mut().item_spacing.x = 6.0;
                ui.label(RichText::new(name).small().color(colors.muted));
                ui.label(strong(value, 12.0));
            });
        });
}

/// One saved host in the list: its name, and whether it is the one in use.
pub fn choice(ui: &mut Ui, enabled: bool, selected: bool, name: &str) -> Response {
    let colors = palette(ui);
    let (area, response) = ui.allocate_exact_size(
        egui::vec2(ui.available_width(), 40.0),
        if enabled {
            egui::Sense::click()
        } else {
            egui::Sense::hover()
        },
    );
    response.widget_info(|| {
        egui::WidgetInfo::selected(egui::WidgetType::RadioButton, enabled, selected, name)
    });
    let painter = ui.painter();
    let radius = CornerRadius::same(CONTROL_RADIUS);
    let fill = if selected || response.hovered() && enabled {
        colors.sunken
    } else {
        colors.surface
    };
    let line = if selected || response.has_focus() {
        colors.accent
    } else {
        colors.border
    };
    painter.rect(
        area,
        radius,
        fill,
        Stroke::new(1.0_f32, line),
        StrokeKind::Inside,
    );
    let dot = egui::pos2(area.left() + 18.0, area.center().y);
    painter.circle_stroke(dot, 7.0, Stroke::new(1.5_f32, line));
    if selected {
        painter.circle_filled(dot, 4.0, colors.accent);
    }
    let text = if enabled || selected {
        colors.text
    } else {
        colors.muted
    };
    painter.text(
        egui::pos2(area.left() + 34.0, area.center().y),
        egui::Align2::LEFT_CENTER,
        name,
        semibold(14.0),
        text,
    );
    response
}

/// The state of the connection in large letters, with a ring of its colour.
pub fn hero(ui: &mut Ui, color: Color32, state: &str, details: &str) {
    ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = 14.0;
        let (ring, _) = ui.allocate_exact_size(egui::vec2(44.0, 44.0), egui::Sense::hover());
        let painter = ui.painter();
        painter.circle_filled(ring.center(), 22.0, color.gamma_multiply(0.16));
        painter.circle_filled(ring.center(), 8.0, color);
        ui.vertical(|ui| {
            ui.spacing_mut().item_spacing.y = 1.0;
            if details.is_empty() {
                ui.add_space(9.0);
            }
            ui.label(strong(state, 21.0));
            if !details.is_empty() {
                let text = RichText::new(details).color(palette(ui).muted);
                ui.add(egui::Label::new(text).wrap());
            }
        });
    });
}

/// One number or word below its name.
pub fn stat(ui: &mut Ui, name: &str, value: &str) {
    ui.vertical(|ui| {
        ui.spacing_mut().item_spacing.y = 1.0;
        ui.label(RichText::new(name).small().color(palette(ui).muted));
        ui.label(strong(value, 14.0));
    });
}

pub fn input(ui: &mut Ui, text: &mut String, hint: &str) -> Response {
    ui.add(
        egui::TextEdit::singleline(text)
            .hint_text(hint)
            .margin(Margin::symmetric(12, 10))
            .desired_width(f32::INFINITY),
    )
}

/// A link or code on a dark field, with a button that copies it.
pub fn copy_box(ui: &mut Ui, text: &str, size: f32, button: &str) {
    Frame::new()
        .fill(palette(ui).sunken)
        .corner_radius(CornerRadius::same(CONTROL_RADIUS))
        .inner_margin(Margin::symmetric(14, 12))
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            ui.add(egui::Label::new(RichText::new(text).monospace().size(size).strong()).wrap());
        });
    if primary(ui, true, button).clicked() {
        ui.ctx().copy_text(text.to_string());
    }
}

pub struct Tab<'a> {
    pub name: &'a str,
    pub explanation: &'a str,
    pub running: bool,
}

/// Tabs as one control with the chosen part raised.
pub fn tab_bar(ui: &mut Ui, tabs: &[Tab<'_>], selected: usize) -> usize {
    let colors = palette(ui);
    let mut chosen = selected;
    let (bar, _) =
        ui.allocate_exact_size(egui::vec2(ui.available_width(), 54.0), egui::Sense::hover());
    ui.painter()
        .rect_filled(bar, CornerRadius::same(CARD_RADIUS), colors.sunken);
    let inner = bar.shrink(4.0);
    let width = inner.width() / tabs.len() as f32;
    for (index, tab) in tabs.iter().enumerate() {
        let left = inner.left() + width * index as f32;
        let area = egui::Rect::from_min_size(
            egui::pos2(left, inner.top()),
            egui::vec2(width, inner.height()),
        );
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
        let radius = CornerRadius::same(CARD_RADIUS - 3);
        if active {
            painter.rect(
                area,
                radius,
                colors.surface,
                Stroke::new(1.0_f32, colors.border),
                StrokeKind::Inside,
            );
        } else if response.hovered() {
            painter.rect_filled(area, radius, colors.surface.gamma_multiply(0.45));
        }
        if response.has_focus() {
            let ring = Stroke::new(1.5_f32, colors.accent);
            painter.rect_stroke(area, radius, ring, StrokeKind::Inside);
        }
        let color = if active { colors.accent } else { colors.text };
        let name = painter.text(
            area.center_top() + egui::vec2(0.0, 6.0),
            egui::Align2::CENTER_TOP,
            tab.name,
            semibold(15.0),
            color,
        );
        if tab.running {
            painter.circle_filled(
                name.right_center() + egui::vec2(9.0, 0.0),
                3.5,
                colors.green,
            );
        }
        painter.text(
            area.center_top() + egui::vec2(0.0, 27.0),
            egui::Align2::CENTER_TOP,
            tab.explanation,
            egui::FontId::proportional(11.5),
            colors.muted,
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
                .margin(Margin::symmetric(12, 10))
                .desired_width(f32::INFINITY),
        )
    };
    let mut entered = field(ui, &mut form.first, "Password").lost_focus();
    if new {
        entered = field(ui, &mut form.second, "The same password again").lost_focus();
        ui.label(
            RichText::new("At least 8 characters. It cannot be recovered.")
                .color(palette(ui).muted),
        );
    }
    if form.wrong {
        ui.colored_label(palette(ui).red, "That did not work, is the password right?");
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
    /// The entry whose ports are being typed, and what is typed.
    ports: Option<(String, String)>,
}

impl Default for NetworkForm {
    fn default() -> Self {
        Self {
            address: String::new(),
            whole: false,
            size: 24,
            ports: None,
        }
    }
}

const SERVICES: [(&str, u16); 3] = [("SSH", 22), ("Remote Desktop", 3389), ("File shares", 445)];

/// One shared device or network, with a button for its ports if the host shows it.
fn network_row(
    ui: &mut Ui,
    form: &mut NetworkForm,
    entry: &str,
    editable: bool,
    ports: bool,
) -> (bool, Option<Vec<u16>>) {
    let mut removed = false;
    let mut chosen = None;
    let bare = networks::bare(entry);
    let host = networks::is_host(entry);
    let device = bare.ends_with("/32");
    Frame::new()
        .fill(palette(ui).sunken)
        .corner_radius(CornerRadius::same(CONTROL_RADIUS))
        .inner_margin(Margin::symmetric(12, 4))
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            ui.horizontal(|ui| {
                let kind = match (host, device) {
                    (true, _) => "Host",
                    (_, true) => "Device",
                    _ => "Network",
                };
                ui.allocate_ui_with_layout(
                    egui::vec2(66.0, 30.0),
                    egui::Layout::left_to_right(egui::Align::Center),
                    |ui| {
                        ui.set_min_width(66.0);
                        ui.label(RichText::new(kind).color(palette(ui).accent).strong());
                    },
                );
                if host {
                    ui.label("This computer");
                } else {
                    ui.monospace(bare.trim_end_matches("/32"));
                }
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    removed = !host && editable && ui.small_button("Remove").clicked();
                    if ports {
                        let text = networks::ports_text(entry);
                        let label = if text.is_empty() {
                            "All ports".to_string()
                        } else {
                            format!("Ports {text}")
                        };
                        let open = form.ports.as_ref().is_some_and(|open| open.0 == bare);
                        let button = Button::new(label).small().selected(open);
                        if ui.add_enabled(editable, button).clicked() {
                            form.ports = (!open).then(|| (bare.to_string(), text));
                        }
                    }
                    if !device {
                        let text = RichText::new(networks::describe(entry));
                        let muted = palette(ui).muted;
                        ui.add(egui::Label::new(text.small().color(muted)).truncate());
                    }
                });
            });
            if editable
                && let Some((open, typed)) = &mut form.ports
                && open == bare
            {
                chosen = port_editor(ui, typed);
                if chosen.is_some() {
                    form.ports = None;
                }
            }
        });
    (removed, chosen)
}

/// The ports the person has chosen, none stands for all of them.
fn port_editor(ui: &mut Ui, typed: &mut String) -> Option<Vec<u16>> {
    let mut chosen = None;
    ui.horizontal_wrapped(|ui| {
        for (name, port) in SERVICES {
            if ui.small_button(format!("+ {name} {port}")).clicked() {
                let mut ports = networks::parse_ports(typed).unwrap_or_default();
                if !ports.contains(&port) {
                    ports.push(port);
                }
                let words: Vec<String> = ports.iter().map(u16::to_string).collect();
                *typed = words.join(", ");
            }
        }
    });
    let parsed = networks::parse_ports(typed);
    ui.horizontal(|ui| {
        let field = ui.add(
            egui::TextEdit::singleline(typed)
                .hint_text("22, 3389")
                .font(egui::TextStyle::Monospace)
                .margin(Margin::symmetric(10, 8))
                .desired_width(200.0),
        );
        let enter = field.lost_focus() && ui.input(|input| input.key_pressed(egui::Key::Enter));
        let ready = parsed.as_ref().is_ok_and(|ports| !ports.is_empty());
        if (primary(ui, ready, "Only these").clicked() || enter && ready)
            && let Ok(ports) = &parsed
        {
            chosen = Some(ports.clone());
        }
        if secondary(ui, true, "All ports").clicked() {
            chosen = Some(Vec::new());
        }
    });
    if let Err(problem) = parsed {
        ui.colored_label(palette(ui).red, problem);
    }
    ui.add_space(4.0);
    chosen
}

fn network_rows(
    ui: &mut Ui,
    form: &mut NetworkForm,
    shared: &mut Vec<String>,
    editable: bool,
    ports: bool,
) -> bool {
    let mut entries: Vec<String> = networks::devices(shared).cloned().collect();
    if ports {
        // The host itself is always reachable, so it is always listed.
        let host = shared.iter().find(|entry| networks::is_host(entry));
        entries.insert(0, host.map_or(networks::HOST.to_string(), String::clone));
    }
    let mut changed = false;
    for entry in entries {
        let (removed, chosen) = network_row(ui, form, &entry, editable, ports);
        if removed {
            shared.retain(|old| old != &entry);
            changed = true;
        } else if let Some(chosen) = chosen {
            networks::set_ports(shared, &entry, &chosen);
            changed = true;
        }
    }
    changed
}

pub fn network_editor(
    ui: &mut Ui,
    form: &mut NetworkForm,
    shared: &mut Vec<String>,
    editable: bool,
    ports: bool,
) -> bool {
    let mut changed = network_rows(ui, form, shared, editable, ports);
    if !ports && networks::devices(shared).next().is_none() {
        ui.label(RichText::new("Nothing yet.").color(palette(ui).muted));
    }
    if !editable {
        ui.label(RichText::new("Close the connection to change this.").color(palette(ui).muted));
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
    let used = networks::devices(shared).count();
    let count = format!("{used} of {}", networks::MAX);
    let (field, clicked) = ui
        .horizontal(|ui| {
            let field = ui.add(
                egui::TextEdit::singleline(&mut form.address)
                    .hint_text(hint)
                    .char_limit(18)
                    .font(egui::TextStyle::Monospace)
                    .margin(Margin::symmetric(12, 10))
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
                ui.label(RichText::new(count).small().color(palette(ui).muted));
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
            ui.colored_label(palette(ui).green, text);
            Some(entry)
        }
        Err(_) if form.address.is_empty() => {
            ui.label(
                RichText::new("Only addresses of private networks.")
                    .small()
                    .color(palette(ui).muted),
            );
            None
        }
        Err(problem) => {
            let typing = field.has_focus() && form.address.matches('.').count() < 3;
            let colors = palette(ui);
            ui.colored_label(if typing { colors.muted } else { colors.red }, problem);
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
    if networks::devices(shared).count() - replaced >= networks::MAX {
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
