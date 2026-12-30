#![cfg_attr(all(windows, not(debug_assertions)), windows_subsystem = "windows")]

use std::{ffi::OsString, path::Path, path::PathBuf, sync::Arc};

use eframe::egui::{self, RichText};
use reco_gui::widgets::{
    ACCENT, GREEN, GREY, RED, YELLOW, app_icon, apply_theme, card, copy_box, input, load_mark,
    mark, primary, secondary, status_row, title,
};
use reco_gui::{
    link, networks,
    process::{Process, RelayState, Stored, Wake, bin_dir, program_exists, stored},
    system::{forwarding_is_on, traffic},
    tray,
};

#[derive(Clone, Copy, PartialEq, Eq)]
enum Tab {
    Host,
    Client,
}

struct App {
    mark: egui::TextureHandle,
    tray: Option<tray::Tray>,
    tab: Tab,
    data: PathBuf,
    host: Process,
    client: Process,
    invite: String,
    link: String,
    agreed_link: String,
    connection_code: String,
    open_after_unpair: bool,
    test_mode: bool,
    host_networks: Vec<String>,
    client_networks: Vec<String>,
    new_network: String,
    host_stored: Stored,
    client_stored: Stored,
    was_running: (bool, bool),
}

fn data_dir() -> PathBuf {
    let home = std::env::var_os("HOME")
        .or_else(|| std::env::var_os("USERPROFILE"))
        .unwrap_or_else(|| "/tmp".into());
    PathBuf::from(home).join(".config/reco-gui")
}

fn args(words: &[&str], state: &Path) -> Vec<OsString> {
    let mut args: Vec<OsString> = words.iter().map(OsString::from).collect();
    args.push("--state".into());
    args.push(state.into());
    args
}

fn log_view(ui: &mut egui::Ui, process: &mut Process) {
    egui::CollapsingHeader::new("Details").show(ui, |ui| {
        card(ui, None, |ui| {
            egui::ScrollArea::vertical()
                .max_height(220.0)
                .stick_to_bottom(true)
                .show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    if process.log.is_empty() {
                        ui.label(RichText::new("Nothing yet.").color(GREY));
                    }
                    for line in &process.log {
                        ui.monospace(line);
                    }
                });
            if !process.log.is_empty() && secondary(ui, true, "Clear").clicked() {
                process.log.clear();
            }
        });
    });
}

fn megabytes(bytes: u64) -> String {
    format!("{}.{} MB", bytes / 1_000_000, bytes % 1_000_000 / 100_000)
}

/// Where we are connected to: the relay and the other computer.
fn status_panel(
    ui: &mut egui::Ui,
    process: &Process,
    relay: Option<&str>,
    other: (&str, &str),
    test_mode: bool,
) {
    let (other_name, other_address) = other;
    let running = process.running();
    let state = &process.state;
    card(ui, state.connected().then_some(GREEN), |ui| {
        egui::Grid::new(("status", other_name))
            .num_columns(3)
            .min_col_width(0.0)
            .spacing([12.0, 12.0])
            .show(ui, |ui| {
                let (color, text) = match state.relay {
                    _ if !running => (GREY, "Not in use"),
                    RelayState::Online => (GREEN, "Online"),
                    RelayState::Connecting => (YELLOW, "Connecting ..."),
                    RelayState::Offline => (RED, "Not reachable, still trying"),
                };
                let name = relay.unwrap_or("The address comes with the link");
                status_row(ui, color, "Relay", text, name);

                let Some(since) = state.connected_since else {
                    let (color, text) = if running {
                        (YELLOW, format!("Waiting for the {other_name}"))
                    } else if process.status.starts_with("failed") {
                        (RED, "Ended with an error, see Details".to_string())
                    } else {
                        (GREY, "Not connected".to_string())
                    };
                    status_row(ui, color, "Connection", &text, "");
                    return;
                };
                let seconds = since.elapsed().as_secs();
                let mut details = format!(
                    "{} {}  |  {}:{:02}:{:02}",
                    other_name,
                    state.peer.as_deref().unwrap_or("?"),
                    seconds / 3600,
                    seconds / 60 % 60,
                    seconds % 60
                );
                if test_mode {
                    details.push_str("  |  test mode");
                } else {
                    details.push_str(&format!("  |  address {other_address}"));
                    let device = state.device.as_deref().unwrap_or("reco0");
                    if let Some((received, sent)) = state.traffic.or_else(|| traffic(device)) {
                        details.push_str(&format!(
                            "  |  received {}, sent {}",
                            megabytes(received),
                            megabytes(sent)
                        ));
                    }
                }
                status_row(ui, GREEN, "Connection", "Connected", &details);
            });
    });
}

impl App {
    fn new(context: &egui::Context) -> Self {
        let data = data_dir();
        let host_stored = stored(&data.join("host"));
        let client_stored = stored(&data.join("client"));
        let tab = if client_stored.paired {
            Tab::Client
        } else {
            Tab::Host
        };
        let host_networks = networks::load(&data.join("host/networks"));
        let client_networks = networks::load(&data.join("client/networks"));
        Self {
            mark: load_mark(context),
            tray: tray::start(context),
            tab,
            data,
            host: Process::default(),
            client: Process::default(),
            invite: String::new(),
            link: String::new(),
            agreed_link: String::new(),
            connection_code: String::new(),
            open_after_unpair: false,
            test_mode: bin_dir().ends_with("build/debug"),
            host_networks,
            client_networks,
            new_network: String::new(),
            host_stored,
            client_stored,
            was_running: (false, false),
        }
    }

    /// Arguments of `reco host` and `reco connect`.
    fn run_words<'a>(&self, mut words: Vec<&'a str>, shared: &'a [String]) -> Vec<&'a str> {
        words.extend(["--events", "--listen", "0"]);
        for network in shared {
            words.extend(["--route", network]);
        }
        if self.test_mode {
            words.push("--test");
        }
        words
    }

    fn open_connection(&mut self, wake: &Wake) {
        let state = self.data.join("host");
        let words = self.run_words(vec!["host"], &self.host_networks);
        self.host
            .start("reco", &args(&words, &state), Arc::clone(wake));
    }

    fn refresh(&mut self) {
        let running = (self.host.running(), self.client.running());
        if running != self.was_running {
            self.was_running = running;
            self.host_stored = stored(&self.data.join("host"));
            self.client_stored = stored(&self.data.join("client"));
        }
    }

    fn setup_form(&mut self, ui: &mut egui::Ui, wake: &Wake) {
        ui.label("1. On the server, run  sudo reco-relay invite");
        ui.label("2. Paste the line it prints here.");
        input(ui, &mut self.invite, "reco-join://...");
        let target = link::parse_invite(&self.invite)
            .map(|(relay, code)| (relay.to_string(), code.to_string()));
        if !self.invite.trim().is_empty() && target.is_none() {
            ui.colored_label(RED, "This is not an invite.");
        }
        let ready = !self.host.running() && target.is_some();
        if primary(ui, ready, "Set up this host").clicked()
            && let Some((relay, code)) = &target
        {
            let words = ["join", relay, code, "--events"];
            self.host.start(
                "reco",
                &args(&words, &self.data.join("host")),
                Arc::clone(wake),
            );
            self.invite.clear();
        }
    }

    fn host_tab(&mut self, ui: &mut egui::Ui, wake: &Wake) {
        let Some(relay) = self.host_stored.relay.clone() else {
            card(ui, None, |ui| {
                title(
                    ui,
                    "Set up this computer as a host",
                    "Needed once. Other computers can then connect to this one.",
                );
                self.setup_form(ui, wake);
            });
            log_view(ui, &mut self.host);
            return;
        };
        let state = self.data.join("host");
        let paired = self.host_stored.paired || self.host.state.connected();
        let idle = !self.host.running();

        status_panel(
            ui,
            &self.host,
            Some(&relay),
            ("client", "10.77.0.2"),
            self.test_mode,
        );

        if let Some(fingerprint) = self.host.state.approve.clone() {
            card(ui, Some(YELLOW), |ui| {
                title(
                    ui,
                    "A client wants to pair",
                    "Allow only if the client shows the same number.",
                );
                ui.label(RichText::new(&fingerprint).monospace().size(24.0).strong());
                ui.horizontal(|ui| {
                    let allow = primary(ui, true, "Allow").clicked();
                    let reject = secondary(ui, true, "Reject").clicked();
                    if allow || reject {
                        self.host.send_line(if allow { "y" } else { "n" });
                        self.host.state.approve = None;
                    }
                });
            });
        }
        if let Some(code) = self.host.state.connection_code.clone() {
            card(ui, Some(ACCENT), |ui| {
                title(ui, "Type this code on the client", "");
                let spaced = match code.split_at_checked(3) {
                    Some((first, second)) => format!("{first} {second}"),
                    None => code,
                };
                ui.label(RichText::new(spaced).monospace().size(38.0).strong());
            });
        }

        card(ui, None, |ui| {
            if let Some(code) = &self.host.state.pair_code {
                title(
                    ui,
                    "Send this link to the client",
                    "It works once and is valid for 5 minutes. Treat it like a password.",
                );
                let link = link::make(&relay, code, &self.host_networks);
                copy_box(ui, &link, 15.0, "Copy link");
            } else if idle {
                let explanation = if paired {
                    "Your client is paired and connects without a link."
                } else {
                    "You get a link to send to the client."
                };
                title(ui, "Let a client connect", explanation);
            } else {
                let explanation = if paired {
                    "The client can connect now."
                } else {
                    "Asking the relay for a link ..."
                };
                title(ui, "This host is open", explanation);
            }
            ui.horizontal(|ui| {
                if idle {
                    if primary(ui, true, "Open connection").clicked() {
                        self.open_connection(wake);
                    }
                } else if secondary(ui, true, "Close connection").clicked() {
                    self.host.stop();
                }
                if paired
                    && idle
                    && secondary(ui, true, "Pair another client")
                        .on_hover_text("Removes the current client")
                        .clicked()
                {
                    self.open_after_unpair = true;
                    self.host
                        .start("reco", &args(&["unpair"], &state), Arc::clone(wake));
                }
            });
        });

        network_hint(ui, &self.host);
        card(ui, None, |ui| {
            title(
                ui,
                "Devices the client may reach",
                "Devices or networks around this computer, for example for Remote Desktop or file shares. \
                 Nothing else is reachable.",
            );
            network_list(
                ui,
                &mut self.host_networks,
                &mut self.new_network,
                idle,
                &state,
            );
            if !self.host_networks.is_empty() && !forwarding_is_on() {
                ui.colored_label(
                    YELLOW,
                    if cfg!(windows) {
                        "Sharing is off. Run once as administrator:  reco share on"
                    } else if cfg!(target_os = "macos") {
                        "Forwarding is off. Run once:  sudo reco-share on"
                    } else {
                        "Forwarding is off. Run once:  sudo systemctl enable --now reco-share"
                    },
                );
            }
        });
        if !paired && idle {
            ui.collapsing("Use another relay", |ui| {
                card(ui, None, |ui| self.setup_form(ui, wake));
            });
        }
        log_view(ui, &mut self.host);
    }

    fn client_tab(&mut self, ui: &mut egui::Ui, wake: &Wake) {
        let state = self.data.join("client");
        let idle = !self.client.running();
        status_panel(
            ui,
            &self.client,
            self.client_stored.relay.as_deref(),
            ("host", "10.77.0.1"),
            self.test_mode,
        );

        if self.client.state.code_needed {
            card(ui, Some(ACCENT), |ui| {
                title(ui, "Enter the code", "The host shows 6 digits.");
                let field = ui.add(
                    egui::TextEdit::singleline(&mut self.connection_code)
                        .hint_text(RichText::new("123456").monospace().size(28.0))
                        .font(egui::FontId::monospace(28.0))
                        .margin(egui::Margin::symmetric(10, 6))
                        .desired_width(150.0),
                );
                let enter = field.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
                if primary(ui, true, "Send code").clicked() || enter {
                    self.client.send_line(&self.connection_code);
                    self.connection_code.clear();
                }
            });
        }

        card(ui, None, |ui| {
            if self.client_stored.paired {
                let explanation = if self.client.state.connected() && !self.test_mode {
                    "Open your remote desktop program and connect to 10.77.0.1."
                } else if self.client.state.connected() {
                    "Connected in test mode. Programs cannot use this connection."
                } else {
                    "Open the connection on the host first."
                };
                title(ui, "Your host", explanation);
                ui.horizontal(|ui| {
                    if idle {
                        if primary(ui, true, "Connect").clicked() {
                            let words = self.run_words(vec!["connect"], &self.client_networks);
                            self.client
                                .start("reco", &args(&words, &state), Arc::clone(wake));
                        }
                        if secondary(ui, true, "Forget this host").clicked() {
                            self.client
                                .start("reco", &args(&["unpair"], &state), Arc::clone(wake));
                        }
                    } else if secondary(ui, true, "Disconnect").clicked() {
                        self.client.stop();
                    }
                });
                return;
            }
            title(
                ui,
                "Connect to a host",
                "Paste the link you got from the host.",
            );
            input(ui, &mut self.link, "reco://...");
            let target = link::parse(&self.link)
                .map(|(relay, code, shared)| (relay.to_string(), code.to_string(), shared));
            if !self.link.trim().is_empty() && target.is_none() {
                ui.colored_label(RED, "This is not a reco link.");
            }
            if idle && let Some((_, _, shared)) = &target {
                ask_for_networks(ui, shared, &mut self.agreed_link, &self.link);
            }
            let agreed = target.as_ref().is_some_and(|(_, _, shared)| {
                link::may_join(shared, &self.agreed_link, &self.link)
            });
            if !idle && let Some(fingerprint) = &self.client.state.fingerprint {
                ui.label("The host asks to allow this number:");
                ui.label(RichText::new(fingerprint).monospace().size(24.0).strong());
            }
            ui.horizontal(|ui| {
                if idle {
                    if primary(ui, agreed, "Join").clicked()
                        && let Some((relay, code, shared)) = &target
                    {
                        self.client_networks.clone_from(shared);
                        save_networks(&state, shared);
                        let words = self.run_words(vec!["connect", relay, code], shared);
                        self.client
                            .start("reco", &args(&words, &state), Arc::clone(wake));
                        self.link.clear();
                        self.agreed_link.clear();
                    }
                } else if secondary(ui, true, "Cancel").clicked() {
                    self.client.stop();
                }
            });
        });

        network_hint(ui, &self.client);
        if self.client_stored.paired {
            card(ui, None, |ui| {
                title(
                    ui,
                    "Devices behind the host",
                    "Use their normal addresses. The host has to allow the same ones.",
                );
                network_list(
                    ui,
                    &mut self.client_networks,
                    &mut self.new_network,
                    idle,
                    &state,
                );
            });
        }
        log_view(ui, &mut self.client);
    }

    fn header(&mut self, ui: &mut egui::Ui) {
        ui.horizontal(|ui| {
            mark(ui, &self.mark, 26.0);
            ui.label(RichText::new("reco").size(26.0).strong());
            ui.label(RichText::new("encrypted tunnel").color(GREY));
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                // from the right, so the client comes first
                for (tab, name, running) in [
                    (Tab::Client, "Client", self.client.running()),
                    (Tab::Host, "Host", self.host.running()),
                ] {
                    let mark = if running { "  •" } else { "" };
                    let text = RichText::new(format!("{name}{mark}")).size(16.0);
                    ui.selectable_value(&mut self.tab, tab, text);
                }
            });
        });
    }

    fn footer(&mut self, ui: &mut egui::Ui) {
        let idle = !self.host.running() && !self.client.running();
        ui.add_enabled(
            idle,
            egui::Checkbox::new(
                &mut self.test_mode,
                "Test mode: connect without a network device, programs cannot use it",
            ),
        );
    }

    /// One frame of the window.
    fn draw(&mut self, ui: &mut egui::Ui) {
        let context = ui.ctx().clone();
        let wake: Wake = Arc::new(move || context.request_repaint());
        self.host.poll();
        self.client.poll();
        self.refresh();
        if self.open_after_unpair && !self.host.running() {
            self.open_after_unpair = false;
            if !self.host_stored.paired {
                self.open_connection(&wake);
            }
        }
        if self.host.running() || self.client.running() {
            ui.ctx()
                .request_repaint_after(std::time::Duration::from_millis(500));
        }

        egui::Frame::central_panel(ui.style())
            .inner_margin(egui::Margin::same(20))
            .show(ui, |ui| {
                self.header(ui);
                ui.separator();
                egui::ScrollArea::vertical()
                    .auto_shrink(false)
                    .show(ui, |ui| {
                        match self.tab {
                            Tab::Host => self.host_tab(ui, &wake),
                            Tab::Client => self.client_tab(ui, &wake),
                        }
                        self.footer(ui);
                    });
            });
    }
}

/// A link can name addresses whose traffic then goes to the host, so a person has to agree.
fn ask_for_networks(ui: &mut egui::Ui, shared: &[String], agreed_link: &mut String, link: &str) {
    if shared.is_empty() {
        return;
    }
    ui.colored_label(
        YELLOW,
        "This link also wants these addresses to go through the host:",
    );
    for network in shared {
        ui.monospace(network.trim_end_matches("/32"));
    }
    ui.label(
        RichText::new(
            "Your computer then reaches these addresses through the host instead of your own \
             network. Agree only if you expect them.",
        )
        .color(GREY),
    );
    let mut agreed = agreed_link == link.trim();
    if ui
        .checkbox(&mut agreed, "Send these addresses to the host")
        .changed()
    {
        *agreed_link = if agreed {
            link.trim().to_string()
        } else {
            String::new()
        };
    }
}

fn save_networks(state: &Path, shared: &[String]) {
    if let Err(error) = networks::save(&state.join("networks"), shared) {
        eprintln!("reco-gui: cannot store the networks: {error}");
    }
}

/// Entries with a button to remove them, and a field to add one. Changes need a new connection.
fn network_list(
    ui: &mut egui::Ui,
    shared: &mut Vec<String>,
    new: &mut String,
    editable: bool,
    state: &Path,
) {
    let mut changed = false;
    shared.retain(|network| {
        let mut keep = true;
        ui.horizontal(|ui| {
            ui.monospace(network.trim_end_matches("/32"));
            if editable && ui.small_button("Remove").clicked() {
                keep = false;
                changed = true;
            }
        });
        keep
    });
    if !editable {
        ui.label(RichText::new("Close the connection to change this.").color(GREY));
    } else if shared.len() < networks::MAX {
        input(ui, new, "192.168.1.50  or  192.168.1.0/24");
        let parsed = networks::parse(new);
        if !new.trim().is_empty() && parsed.is_none() {
            ui.colored_label(RED, "Not an address of a private network.");
        }
        if secondary(ui, parsed.is_some(), "Add").clicked()
            && let Some(network) = parsed
        {
            if !shared.contains(&network) {
                shared.push(network);
                changed = true;
            }
            new.clear();
        }
    }
    if changed {
        save_networks(state, shared);
    }
}

fn network_hint(ui: &mut egui::Ui, process: &Process) {
    if process.state.no_network_device {
        card(ui, Some(RED), |ui| {
            title(
                ui,
                "No permission for the network device",
                if cfg!(any(target_os = "macos", windows)) {
                    "Install reco with its installer, or switch on test mode below."
                } else {
                    "Install reco with packaging/install.sh, or switch on test mode below."
                },
            );
        });
    }
}

impl eframe::App for App {
    fn logic(&mut self, context: &egui::Context, _frame: &mut eframe::Frame) {
        if self.tray.is_some() {
            tray::keep_running(context);
        }
    }

    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        self.draw(ui);
    }
}

fn main() -> eframe::Result {
    if !program_exists(&bin_dir(), "reco") {
        eprintln!(
            "reco-gui: {} has no program `reco`, run `make` first",
            bin_dir().display()
        );
    }
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_icon(app_icon())
            .with_inner_size([720.0, 640.0])
            .with_min_inner_size([480.0, 420.0]),
        // Waiting for the screen blocks a hidden window on Wayland, which then "does not respond".
        wgpu_options: eframe::egui_wgpu::WgpuConfiguration {
            present_mode: eframe::wgpu::PresentMode::AutoNoVsync,
            ..Default::default()
        },
        // Wayland cannot bring a minimized window back, XWayland can.
        #[cfg(target_os = "linux")]
        event_loop_builder: std::env::var_os("DISPLAY").map(|_| {
            use winit::platform::x11::EventLoopBuilderExtX11;
            Box::new(
                |builder: &mut eframe::EventLoopBuilder<eframe::UserEvent>| {
                    builder.with_x11();
                },
            ) as eframe::EventLoopBuilderHook
        }),
        ..Default::default()
    };
    eframe::run_native(
        "reco",
        options,
        Box::new(|context| {
            apply_theme(&context.egui_ctx);
            Ok(Box::new(App::new(&context.egui_ctx)))
        }),
    )
}
