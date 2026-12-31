use std::sync::atomic::{AtomicBool, Ordering};

use eframe::egui::{Context, ViewportCommand};

static QUIT: AtomicBool = AtomicBool::new(false);

pub fn keep_running(context: &Context) {
    if context.input(|input| input.viewport().close_requested()) && !QUIT.load(Ordering::Relaxed) {
        context.send_viewport_cmd(ViewportCommand::CancelClose);
        minimize(context);
    }
}

pub fn open(context: &Context) {
    #[cfg(target_os = "macos")]
    if let Some(main_thread) = objc2::MainThreadMarker::new() {
        #[allow(deprecated)]
        objc2_app_kit::NSApplication::sharedApplication(main_thread)
            .activateIgnoringOtherApps(true);
    }
    context.send_viewport_cmd(ViewportCommand::Minimized(false));
    context.send_viewport_cmd(ViewportCommand::Focus);
    context.request_repaint();
}

pub fn minimize(context: &Context) {
    context.send_viewport_cmd(ViewportCommand::Minimized(true));
    context.request_repaint();
}

fn toggle(context: &Context) {
    let (minimized, focused) =
        context.input(|input| (input.viewport().minimized, input.viewport().focused));
    if minimized == Some(true) || (!cfg!(windows) && focused != Some(true)) {
        open(context);
    } else {
        minimize(context);
    }
}

fn quit(context: &Context) {
    QUIT.store(true, Ordering::Relaxed);
    context.send_viewport_cmd(ViewportCommand::Close);
    context.request_repaint();
}

#[cfg(any(windows, target_os = "macos"))]
pub use native::{Tray, start};

#[cfg(any(windows, target_os = "macos"))]
mod native {
    use std::sync::Arc;

    use eframe::egui::Context;
    use tray_icon::{
        Icon, MouseButton, MouseButtonState, TrayIconBuilder, TrayIconEvent,
        menu::{Menu, MenuEvent, MenuItem},
    };

    pub type Tray = tray_icon::TrayIcon;

    pub fn start(context: &Context) -> Option<Tray> {
        let png: &[u8] = if cfg!(target_os = "macos") {
            include_bytes!("../../../packaging/icons/tray-macos.png")
        } else {
            include_bytes!("../../../packaging/icons/tray.png")
        };
        let image = eframe::icon_data::from_png_bytes(png).ok()?;
        let icon = Icon::from_rgba(image.rgba, image.width, image.height).ok()?;
        let menu = Menu::new();
        for (id, text) in [("open", "Open"), ("minimize", "Minimize"), ("quit", "Quit")] {
            menu.append(&MenuItem::with_id(id, text, true, None)).ok()?;
        }

        let clicked = context.clone();
        TrayIconEvent::set_event_handler(Some(move |event| {
            if let TrayIconEvent::Click {
                button: MouseButton::Left,
                button_state: MouseButtonState::Up,
                ..
            } = event
            {
                super::toggle(&clicked);
            }
        }));
        let chosen = context.clone();
        MenuEvent::set_event_handler(Some(Arc::new(move |event: MenuEvent| {
            match event.id.0.as_str() {
                "open" => super::open(&chosen),
                "minimize" => super::minimize(&chosen),
                "quit" => super::quit(&chosen),
                _ => {}
            }
        })));

        let builder = TrayIconBuilder::new()
            .with_tooltip("reco")
            .with_menu(Box::new(menu))
            .with_menu_on_left_click(false);
        #[cfg(target_os = "macos")]
        let builder = builder.with_icon_templated(icon);
        #[cfg(not(target_os = "macos"))]
        let builder = builder.with_icon(icon);
        builder.build().ok()
    }
}

#[cfg(target_os = "linux")]
pub use linux::{Tray, start};

#[cfg(target_os = "linux")]
mod linux {
    use eframe::egui::Context;
    use ksni::{MenuItem, blocking::TrayMethods, menu::StandardItem};

    pub struct Item(Context);

    pub type Tray = ksni::blocking::Handle<Item>;

    impl ksni::Tray for Item {
        fn id(&self) -> String {
            "reco".into()
        }

        fn title(&self) -> String {
            "reco".into()
        }

        fn icon_pixmap(&self) -> Vec<ksni::Icon> {
            let png = include_bytes!("../../../packaging/icons/tray.png");
            let Ok(image) = eframe::icon_data::from_png_bytes(png) else {
                return Vec::new();
            };
            let mut data = image.rgba;
            for pixel in data.as_chunks_mut::<4>().0 {
                pixel.rotate_right(1);
            }
            vec![ksni::Icon {
                width: image.width as i32,
                height: image.height as i32,
                data,
            }]
        }

        fn activate(&mut self, _x: i32, _y: i32, _token: Option<String>) {
            super::toggle(&self.0);
        }

        fn menu(&self) -> Vec<MenuItem<Self>> {
            let item = |label: &str, run: fn(&Context)| {
                StandardItem {
                    label: label.into(),
                    activate: Box::new(move |this: &mut Self, _| run(&this.0)),
                    ..Default::default()
                }
                .into()
            };
            vec![
                item("Open", super::open),
                item("Minimize", super::minimize),
                item("Quit", super::quit),
            ]
        }
    }

    pub fn start(context: &Context) -> Option<Tray> {
        Item(context.clone()).spawn().ok()
    }
}
