//! Colours, fonts and sizes of the window, for a light and a dark system.

use std::sync::Arc;

use eframe::egui::{
    self, Color32, CornerRadius, FontData, FontDefinitions, FontFamily, FontId, FontTweak,
    RichText, Stroke, TextStyle, Theme, Ui, epaint::text::VariationCoords,
};

#[derive(Clone, Copy)]
pub struct Palette {
    pub background: Color32,
    pub surface: Color32,
    pub sunken: Color32,
    pub border: Color32,
    pub text: Color32,
    pub muted: Color32,
    /// Accent as text on a surface, and as the fill behind white text.
    pub accent: Color32,
    pub fill: Color32,
    pub green: Color32,
    pub yellow: Color32,
    pub red: Color32,
}

const fn rgb(value: u32) -> Color32 {
    Color32::from_rgb((value >> 16) as u8, (value >> 8) as u8, value as u8)
}

const LIGHT: Palette = Palette {
    background: rgb(0xf4f5f8),
    surface: rgb(0xffffff),
    sunken: rgb(0xeceef2),
    border: rgb(0xdfe2e8),
    text: rgb(0x16181d),
    muted: rgb(0x585e6b),
    accent: rgb(0x2f4fc4),
    fill: rgb(0x3557d6),
    green: rgb(0x1c7a45),
    yellow: rgb(0x8a5a00),
    red: rgb(0xb3352a),
};

const DARK: Palette = Palette {
    background: rgb(0x111318),
    surface: rgb(0x1a1d24),
    sunken: rgb(0x242832),
    border: rgb(0x31353f),
    text: rgb(0xeceef3),
    muted: rgb(0xa3a9b6),
    accent: rgb(0x93aaff),
    fill: rgb(0x4264dd),
    green: rgb(0x55c583),
    yellow: rgb(0xe2b24c),
    red: rgb(0xf27d70),
};

pub const CONTROL_RADIUS: u8 = 9;
pub const CARD_RADIUS: u8 = 14;

const SEMIBOLD: &str = "semibold";

pub fn palette_of(dark: bool) -> Palette {
    if dark { DARK } else { LIGHT }
}

pub fn palette(ui: &Ui) -> Palette {
    palette_of(ui.visuals().dark_mode)
}

pub fn semibold(size: f32) -> FontId {
    FontId::new(size, FontFamily::Name(SEMIBOLD.into()))
}

pub fn strong(text: impl Into<String>, size: f32) -> RichText {
    RichText::new(text).font(semibold(size))
}

/// Regular and semibold of the font of the system. Nothing is shipped with reco.
fn system_fonts() -> Option<(FontData, FontData)> {
    let weighted = |bytes: Vec<u8>, weight: f32| FontData {
        tweak: FontTweak {
            coords: VariationCoords::new([(b"wght", weight)]),
            ..Default::default()
        },
        ..FontData::from_owned(bytes)
    };
    if cfg!(target_os = "macos") {
        let font = std::fs::read("/System/Library/Fonts/SFNS.ttf").ok()?;
        return Some((weighted(font.clone(), 400.0), weighted(font, 600.0)));
    }
    let pairs: &[(&str, &str)] = if cfg!(windows) {
        &[(
            r"C:\Windows\Fonts\segoeui.ttf",
            r"C:\Windows\Fonts\seguisb.ttf",
        )]
    } else {
        &[
            (
                "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
                "/usr/share/fonts/truetype/noto/NotoSans-SemiBold.ttf",
            ),
            (
                "/usr/share/fonts/noto/NotoSans-Regular.ttf",
                "/usr/share/fonts/noto/NotoSans-SemiBold.ttf",
            ),
            (
                "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
            ),
        ]
    };
    pairs.iter().find_map(|(regular, bold)| {
        Some((
            FontData::from_owned(std::fs::read(regular).ok()?),
            FontData::from_owned(std::fs::read(bold).ok()?),
        ))
    })
}

fn fonts() -> FontDefinitions {
    let mut fonts = FontDefinitions::default();
    let mut heavy = fonts.families[&FontFamily::Proportional].clone();
    if let Some((regular, bold)) = system_fonts() {
        fonts.font_data.insert("system".into(), Arc::new(regular));
        fonts
            .font_data
            .insert("system-semibold".into(), Arc::new(bold));
        if let Some(list) = fonts.families.get_mut(&FontFamily::Proportional) {
            list.insert(0, "system".into());
        }
        heavy.insert(0, "system-semibold".into());
    }
    // Bound also without a system font, an unknown family would end the program.
    fonts
        .families
        .insert(FontFamily::Name(SEMIBOLD.into()), heavy);
    fonts
}

fn style_for(context: &egui::Context, theme: Theme, colors: Palette) {
    context.style_mut_of(theme, |style| {
        for (text, font) in [
            (TextStyle::Heading, semibold(19.0)),
            (TextStyle::Body, FontId::proportional(14.0)),
            (TextStyle::Button, FontId::proportional(14.0)),
            (TextStyle::Small, FontId::proportional(12.0)),
            (TextStyle::Monospace, FontId::monospace(12.5)),
        ] {
            style.text_styles.insert(text, font);
        }
        style.spacing.item_spacing = egui::vec2(8.0, 8.0);
        style.spacing.button_padding = egui::vec2(16.0, 8.0);
        style.spacing.interact_size.y = 34.0;
        style.spacing.scroll.floating = false;
        style.spacing.scroll.bar_width = 6.0;
        style.spacing.scroll.foreground_color = false;

        let visuals = &mut style.visuals;
        visuals.panel_fill = colors.background;
        visuals.window_fill = colors.surface;
        visuals.window_stroke = Stroke::new(1.0_f32, colors.border);
        visuals.window_corner_radius = CornerRadius::same(CARD_RADIUS + 2);
        visuals.extreme_bg_color = colors.surface;
        visuals.faint_bg_color = colors.sunken;
        visuals.weak_text_color = Some(colors.muted);
        visuals.selection.bg_fill = colors.fill;
        visuals.selection.stroke = Stroke::new(1.0_f32, Color32::WHITE);
        visuals.hyperlink_color = colors.accent;

        let widgets = &mut visuals.widgets;
        widgets.noninteractive.bg_stroke = Stroke::new(1.0_f32, colors.border);
        widgets.noninteractive.fg_stroke = Stroke::new(1.0_f32, colors.text);
        for (widget, fill, line) in [
            (&mut widgets.inactive, colors.surface, colors.border),
            (&mut widgets.hovered, colors.sunken, colors.muted),
            (&mut widgets.active, colors.sunken, colors.accent),
            (&mut widgets.open, colors.sunken, colors.border),
        ] {
            widget.weak_bg_fill = fill;
            // The handle of a scroll bar and the box of a check box.
            widget.bg_fill = colors.border;
            widget.bg_stroke = Stroke::new(1.0_f32, line);
            widget.fg_stroke = Stroke::new(1.0_f32, colors.text);
            widget.expansion = 0.0;
        }
        for widget in [
            &mut widgets.noninteractive,
            &mut widgets.inactive,
            &mut widgets.hovered,
            &mut widgets.active,
            &mut widgets.open,
        ] {
            widget.corner_radius = CornerRadius::same(CONTROL_RADIUS);
        }
    });
}

pub fn apply_theme(context: &egui::Context) {
    context.set_fonts(fonts());
    style_for(context, Theme::Light, LIGHT);
    style_for(context, Theme::Dark, DARK);
}
