//! Installation assistant: asks what this computer is for and runs `install.sh` with the rights
//! it needs. It does not install anything itself.

use std::{ffi::OsString, path::PathBuf, sync::Arc};

use eframe::egui::{self, RichText};
use reco_gui::{
    process::{Process, Unlock, Wake, set_password, unlock},
    theme::{apply_theme, palette},
    widgets::{PasswordForm, app_icon, card, password_form, primary, secondary, title},
};

#[derive(Clone, Copy, PartialEq, Eq)]
enum Page {
    Choose,
    Confirm,
    Run,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Action {
    Install,
    Remove,
}

struct Setup {
    page: Page,
    action: Action,
    share: bool,
    /// Where `install.sh` is: next to the directory `bin` of this program.
    files: PathBuf,
    process: Process,
    keys: Option<Unlock>,
    password: PasswordForm,
}

impl Setup {
    fn new() -> Self {
        let files = std::env::current_exe()
            .ok()
            .and_then(|exe| Some(exe.parent()?.parent()?.to_path_buf()))
            .unwrap_or_else(|| ".".into());
        Self {
            page: Page::Choose,
            action: Action::Install,
            share: false,
            files,
            process: Process::default(),
            keys: None,
            password: PasswordForm::default(),
        }
    }

    fn arguments(&self) -> Vec<OsString> {
        let mut args: Vec<OsString> = vec!["/bin/sh".into(), self.files.join("install.sh").into()];
        match self.action {
            Action::Install => {
                args.push("endpoint".into());
                if self.share {
                    args.push("--share".into());
                }
            }
            Action::Remove => args.push("uninstall".into()),
        }
        args
    }

    fn steps(&self) -> Vec<&'static str> {
        if self.action == Action::Remove {
            return vec![
                "Remove the programs and services of reco",
                "Delete all keys, settings and pairings, also those of a server",
            ];
        }
        let mut steps = vec![
            "Install reco and its entry in the application menu",
            "Install missing packages from your distribution",
            "Allow your user to create the encrypted tunnel",
        ];
        if self.share {
            steps.push("Let the other side reach the devices you choose in your network");
            steps.push("This turns on forwarding, like in a router");
        }
        steps
    }

    fn choose(&mut self, ui: &mut egui::Ui) {
        card(ui, None, |ui| {
            title(ui, "What do you want to do?", "");
            ui.radio_value(
                &mut self.action,
                Action::Install,
                "Install reco on this computer",
            );
            ui.add_enabled_ui(self.action == Action::Install, |ui| {
                ui.indent("share", |ui| {
                    ui.checkbox(
                        &mut self.share,
                        "Give access to other devices in the network of this computer",
                    );
                    ui.label(
                        RichText::new("For Remote Desktop or file shares there. Only on a host.")
                            .color(palette(ui).muted),
                    );
                });
            });
            ui.radio_value(&mut self.action, Action::Remove, "Remove reco");
        });
        ui.label(
            RichText::new("The server has no window: run this file there in its terminal.")
                .color(palette(ui).muted),
        );
        if primary(ui, true, "Next").clicked() {
            self.page = Page::Confirm;
        }
    }

    fn confirm(&mut self, ui: &mut egui::Ui, wake: &Wake) {
        card(ui, None, |ui| {
            title(
                ui,
                "This will happen",
                "You are asked for your password once.",
            );
            for step in self.steps() {
                ui.label(format!("•  {step}"));
            }
        });
        if self.action == Action::Install {
            card(ui, None, |ui| {
                title(ui, "No warranty, no liability", "");
                ui.label(
                    "You use reco at your own risk. The authors accept no liability, as far as the \
                     law permits. The cryptography has not been independently reviewed.",
                );
                ui.label(
                    RichText::new(
                        "Apache License 2.0. Built with libsodium and Rust libraries, all license \
                         texts are installed to /usr/local/share/reco.",
                    )
                    .small()
                    .color(palette(ui).muted),
                );
            });
        }
        ui.horizontal(|ui| {
            let label = match self.action {
                Action::Install => "Install",
                Action::Remove => "Remove",
            };
            if primary(ui, true, label).clicked() {
                self.page = Page::Run;
                self.process
                    .start("/usr/bin/pkexec", &self.arguments(), Arc::clone(wake));
            }
            if secondary(ui, true, "Back").clicked() {
                self.page = Page::Choose;
            }
        });
    }

    fn password(&mut self, ui: &mut egui::Ui) {
        card(ui, None, |ui| {
            let new = self.keys == Some(Unlock::New);
            let heading = if new {
                "Set a password"
            } else {
                "Enter your password"
            };
            title(
                ui,
                heading,
                "This computer has no keyring. reco asks for this password at every start.",
            );
            if let Some(password) = password_form(ui, &mut self.password, new) {
                set_password(Some(password));
                self.keys = Some(unlock_all());
                self.password.wrong = self.keys != Some(Unlock::Open);
            }
        });
    }

    fn run(&mut self, ui: &mut egui::Ui) {
        let done = self.process.status == "finished";
        let failed = !done && !self.process.running();
        if done && self.action == Action::Install && cfg!(target_os = "linux") {
            let keys = *self.keys.get_or_insert_with(unlock_all);
            if matches!(keys, Unlock::New | Unlock::Needed) || self.password.wrong {
                self.password(ui);
                return;
            }
        }
        let (color, heading) = match (done, failed) {
            (true, _) => (Some(palette(ui).green), "Done"),
            (_, true) => (Some(palette(ui).red), "That did not work"),
            _ => (None, "Working ..."),
        };
        card(ui, color, |ui| {
            title(ui, heading, "");
            if done && self.action == Action::Install {
                ui.label("Start reco from the application menu, or with the button below.");
            }
            if failed {
                ui.label("See the lines below. You can also run it in a terminal:");
                ui.monospace(format!("sudo {}/install.sh", self.files.display()));
            }
        });
        card(ui, None, |ui| {
            egui::ScrollArea::vertical()
                .max_height(240.0)
                .stick_to_bottom(true)
                .show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    for line in &self.process.log {
                        ui.monospace(line);
                    }
                });
        });
        ui.horizontal(|ui| {
            if done && self.action == Action::Install && primary(ui, true, "Start reco").clicked() {
                match std::process::Command::new("/usr/local/bin/reco-gui").spawn() {
                    Ok(_) => ui.ctx().send_viewport_cmd(egui::ViewportCommand::Close),
                    Err(error) => eprintln!("reco-setup: cannot start reco: {error}"),
                }
            }
            if failed && secondary(ui, true, "Back").clicked() {
                self.page = Page::Choose;
            }
            if !self.process.running() && secondary(ui, true, "Close").clicked() {
                ui.ctx().send_viewport_cmd(egui::ViewportCommand::Close);
            }
        });
    }

    fn draw(&mut self, ui: &mut egui::Ui) {
        let context = ui.ctx().clone();
        let wake: Wake = Arc::new(move || context.request_repaint());
        self.process.poll();
        if self.process.running() {
            ui.ctx()
                .request_repaint_after(std::time::Duration::from_millis(300));
        }
        egui::Frame::central_panel(ui.style())
            .inner_margin(egui::Margin::same(20))
            .show(ui, |ui| {
                ui.set_min_size(ui.available_size());
                ui.label(RichText::new("reco setup").size(26.0).strong());
                ui.separator();
                match self.page {
                    Page::Choose => self.choose(ui),
                    Page::Confirm => self.confirm(ui, &wake),
                    Page::Run => self.run(ui),
                }
            });
    }
}

fn unlock_all() -> Unlock {
    let reco = std::path::Path::new("/usr/local/bin/reco");
    let home = PathBuf::from(std::env::var_os("HOME").unwrap_or_default());
    let data = home.join(".config/reco-gui");
    [None, Some(data.join("host")), Some(data.join("client"))]
        .iter()
        .map(|dir| unlock(reco, dir.as_deref()))
        .find(|state| *state != Unlock::Open)
        .unwrap_or(Unlock::Open)
}

impl eframe::App for Setup {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        self.draw(ui);
    }
}

fn main() -> eframe::Result {
    // tells the installer that the window can run on this system
    if std::env::args().any(|arg| arg == "--check") {
        return Ok(());
    }
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_icon(app_icon())
            .with_inner_size([640.0, 560.0]),
        wgpu_options: eframe::egui_wgpu::WgpuConfiguration {
            present_mode: eframe::wgpu::PresentMode::AutoNoVsync,
            ..Default::default()
        },
        ..Default::default()
    };
    eframe::run_native(
        "reco setup",
        options,
        Box::new(|context| {
            apply_theme(&context.egui_ctx);
            Ok(Box::new(Setup::new()))
        }),
    )
}
