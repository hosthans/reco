#![cfg_attr(all(windows, not(debug_assertions)), windows_subsystem = "windows")]

use std::{
    ffi::OsString,
    fs::File,
    path::Path,
    path::PathBuf,
    sync::Arc,
    time::{Duration, Instant},
};

use eframe::egui::{self, RichText};
use reco_gui::theme::{CARD_RADIUS, apply_theme, palette, strong};
use reco_gui::widgets::{
    NetworkForm, PasswordForm, app_icon, card, chip, choice, copy_box, danger, hero, input,
    load_mark, mark, network_editor, password_form, primary, qr_code, secondary, stat, title,
    toggle,
};
use reco_gui::{
    autostart, link, networks,
    process::{
        self, Process, RelayState, Stored, Unlock, Wake, bin_dir, load_label, load_networks,
        program_exists, stored, unlock,
    },
    system::{forwarding_is_on, traffic},
    toasts::{Kind, Toasts},
    tray,
    widgets::{self, tab_bar},
};

const CONTENT_WIDTH: f32 = 700.0;

/// Hosts a client can keep, each with its own keys.
const MAX_HOSTS: usize = 8;

/// The first keeps the directory of the versions with one host.
fn host_dir(data: &Path, slot: usize) -> PathBuf {
    match slot {
        0 => data.join("client"),
        _ => data.join(format!("client-{}", slot + 1)),
    }
}

/// The paired hosts and their names.
fn saved_hosts(data: &Path) -> Vec<(usize, String)> {
    (0..MAX_HOSTS)
        .filter(|slot| *slot == 0 || host_dir(data, *slot).is_dir())
        .filter(|slot| stored(&host_dir(data, *slot)).paired)
        .map(|slot| {
            let name = load_label(&host_dir(data, slot));
            let name = if name.is_empty() {
                format!("Host {}", slot + 1)
            } else {
                name
            };
            (slot, name)
        })
        .collect()
}

/// The first directory without a paired host.
fn free_slot(hosts: &[(usize, String)]) -> Option<usize> {
    (0..MAX_HOSTS).find(|slot| hosts.iter().all(|host| host.0 != *slot))
}

fn make_private_dir(dir: &Path) -> std::io::Result<()> {
    let mut builder = std::fs::DirBuilder::new();
    builder.recursive(true);
    #[cfg(unix)]
    std::os::unix::fs::DirBuilderExt::mode(&mut builder, 0o700);
    builder.create(dir)
}

/// The host used last, else the first one, else the first directory.
fn chosen_slot(data: &Path, hosts: &[(usize, String)]) -> usize {
    let last = std::fs::read_to_string(data.join("last-host"))
        .ok()
        .and_then(|text| text.trim().parse().ok());
    last.filter(|last| hosts.iter().any(|host| host.0 == *last))
        .or_else(|| hosts.first().map(|host| host.0))
        .unwrap_or(0)
}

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
    network_form: NetworkForm,
    host_stored: Stored,
    client_stored: Stored,
    /// Paired hosts, and the directory the client tab works on.
    hosts: Vec<(usize, String)>,
    slot: usize,
    /// The name typed for a new host, or for the chosen one.
    host_name: String,
    locked: Option<bool>,
    password: PasswordForm,
    was_running: (bool, bool),
    toasts: Toasts,
    /// The secret of an authenticator app while it is being set up.
    new_secret: Option<String>,
    app_code: String,
    app_failure: Option<String>,
    autostart: bool,
    /// Started at sign in: open the host, and again if it ends.
    keep_open: bool,
    retry_at: Instant,
    retry_after: Duration,
    start_minimized: bool,
    settings_open: bool,
}

const FIRST_RETRY: Duration = Duration::from_secs(10);
const LAST_RETRY: Duration = Duration::from_secs(300);

fn data_dir() -> PathBuf {
    let home = std::env::var_os("HOME")
        .or_else(|| std::env::var_os("USERPROFILE"))
        .unwrap_or_else(|| "/tmp".into());
    PathBuf::from(home).join(".config/reco-gui")
}

fn lock_state(data: &Path) -> Option<bool> {
    if !cfg!(target_os = "linux") {
        return None;
    }
    let reco = bin_dir().join("reco");
    let states: Vec<Unlock> = std::iter::once(data.join("host"))
        .chain((0..MAX_HOSTS).map(|slot| host_dir(data, slot)))
        .enumerate()
        .filter(|(index, dir)| *index < 2 || dir.is_dir())
        .map(|(_, dir)| unlock(&reco, Some(&dir)))
        .collect();
    if states.contains(&Unlock::Needed) {
        Some(false)
    } else {
        states.contains(&Unlock::New).then_some(true)
    }
}

fn args(words: &[&str], state: &Path) -> Vec<OsString> {
    let mut args: Vec<OsString> = words.iter().map(OsString::from).collect();
    args.push("--state".into());
    args.push(state.into());
    args
}

fn on_off(on: bool) -> &'static str {
    if on { "on" } else { "off" }
}

/// What is set up, at a glance. It is changed in the settings.
fn summary(ui: &mut egui::Ui, parts: &[(&str, String)]) {
    ui.horizontal_wrapped(|ui| {
        for (name, value) in parts {
            chip(ui, name, value);
        }
    });
}

/// Any app for time based codes works (TOTP with SHA-1, 6 digits, 30 seconds).
fn compatible_apps(ui: &mut egui::Ui) {
    let apps = "For example: Aegis, 2FAS, Ente Auth, FreeOTP, Google Authenticator, Microsoft \
                Authenticator, 1Password, Bitwarden, Apple Passwords.";
    ui.label(strong("Compatible apps", 13.0));
    ui.label(RichText::new(apps).small().color(palette(ui).muted));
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
                        ui.label(RichText::new("Nothing yet.").color(palette(ui).muted));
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

/// Where we are connected to: the other computer in large, the relay and numbers below.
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
    let colors = palette(ui);
    let (relay_color, relay_text) = match state.relay {
        _ if !running => (colors.muted, "Not in use"),
        RelayState::Online => (colors.green, "Online"),
        RelayState::Connecting => (colors.yellow, "Connecting ..."),
        RelayState::Offline => (colors.red, "Not reachable, still trying"),
    };
    let relay_is_fine = state.relay == RelayState::Online;
    let healthy = state.connected() && relay_is_fine;
    card(ui, healthy.then_some(colors.green), |ui| {
        let since = state.connected_since;
        if since.is_some() {
            let details = format!("With the {other_name}, encrypted end to end");
            hero(ui, colors.green, "Connected", &details);
        } else {
            let (color, text) = if running {
                (colors.yellow, format!("Waiting for the {other_name}"))
            } else if process.status.starts_with("failed") {
                (colors.red, "Ended with an error".to_string())
            } else {
                (colors.muted, "Not connected".to_string())
            };
            let failed = !running && process.status.starts_with("failed");
            let advice = state
                .problem
                .or(process.failure.as_deref())
                .unwrap_or(if failed {
                    "See Details in Settings."
                } else {
                    ""
                });
            hero(ui, color, &text, advice);
        }
        ui.add_space(6.0);
        ui.separator();
        ui.add_space(2.0);
        ui.horizontal(|ui| {
            let (dot, _) = ui.allocate_exact_size(egui::vec2(8.0, 16.0), egui::Sense::hover());
            ui.painter().circle_filled(dot.center(), 4.0, relay_color);
            ui.label(strong(format!("Relay: {relay_text}"), 13.0));
            let mut address = relay
                .unwrap_or("The address comes with the link")
                .to_string();
            if let Some(latency) = state.latency.filter(|_| running && relay_is_fine) {
                address.push_str(&format!("  ·  {latency} ms"));
            }
            let text = RichText::new(address).small().color(colors.muted);
            ui.add(egui::Label::new(text).truncate());
        });
        let Some(since) = since else {
            return;
        };
        let seconds = since.elapsed().as_secs();
        ui.add_space(4.0);
        ui.horizontal_wrapped(|ui| {
            ui.spacing_mut().item_spacing.x = 28.0;
            let time = format!(
                "{}:{:02}:{:02}",
                seconds / 3600,
                seconds / 60 % 60,
                seconds % 60
            );
            stat(ui, "Since", &time);
            if test_mode {
                stat(ui, "Mode", "Test mode");
                return;
            }
            stat(ui, "Address", other_address);
            let device = state.device.as_deref().unwrap_or("reco0");
            if let Some((received, sent)) = state.traffic.or_else(|| traffic(device)) {
                stat(ui, "Received", &megabytes(received));
                stat(ui, "Sent", &megabytes(sent));
            }
        });
    });
}

impl App {
    fn new(context: &egui::Context, background: bool) -> Self {
        let data = data_dir();
        let locked = lock_state(&data);
        let host_stored = stored(&data.join("host"));
        let hosts = if locked.is_none() {
            saved_hosts(&data)
        } else {
            Vec::new()
        };
        let slot = chosen_slot(&data, &hosts);
        let client_stored = stored(&host_dir(&data, slot));
        let host_name = hosts
            .iter()
            .find(|host| host.0 == slot)
            .map_or(String::new(), |host| host.1.clone());
        let tab = if client_stored.paired {
            Tab::Client
        } else {
            Tab::Host
        };
        let host_networks = load_networks(&data.join("host"));
        let client_networks = load_networks(&host_dir(&data, slot));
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
            network_form: NetworkForm::default(),
            host_stored,
            client_stored,
            hosts,
            slot,
            host_name,
            locked,
            password: PasswordForm::default(),
            was_running: (false, false),
            toasts: Toasts::default(),
            new_secret: None,
            app_code: String::new(),
            app_failure: None,
            autostart: autostart::is_on(),
            keep_open: background,
            retry_at: Instant::now(),
            retry_after: FIRST_RETRY,
            // The password prompt has to be seen.
            start_minimized: background && locked.is_none(),
            settings_open: false,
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

    fn password_page(&mut self, ui: &mut egui::Ui, new: bool) {
        card(ui, None, |ui| {
            let heading = if new {
                "Set a password"
            } else {
                "Enter your password"
            };
            title(
                ui,
                heading,
                "It protects the keys of reco on this computer.",
            );
            let Some(password) = password_form(ui, &mut self.password, new) else {
                return;
            };
            process::set_password(Some(password));
            self.locked = lock_state(&self.data);
            self.password.wrong = self.locked.is_some();
            if self.locked.is_none() {
                self.host_stored = stored(&self.data.join("host"));
                self.host_networks = load_networks(&self.data.join("host"));
                self.hosts = saved_hosts(&self.data);
                self.select(chosen_slot(&self.data, &self.hosts));
                if self.client_stored.paired {
                    self.tab = Tab::Client;
                }
            } else {
                process::set_password(None);
            }
        });
    }

    fn refresh(&mut self) {
        let running = (self.host.running(), self.client.running());
        // A join is only complete once the tunnel is up.
        let joined = self.client.state.connected() && !self.client_stored.paired;
        if running != self.was_running || joined {
            self.was_running = running;
            self.host_stored = stored(&self.data.join("host"));
            self.hosts = saved_hosts(&self.data);
            // A forgotten host leaves the list, the next one takes its place.
            let forgotten =
                self.client_stored.paired && !stored(&host_dir(&self.data, self.slot)).paired;
            let slot = match self.hosts.first() {
                Some(first) if forgotten => first.0,
                _ => self.slot,
            };
            self.select(slot);
        }
    }

    /// Makes the host of `slot` the one the client tab works on.
    fn select(&mut self, slot: usize) {
        self.slot = slot;
        let dir = host_dir(&self.data, slot);
        self.client_stored = stored(&dir);
        self.client_networks = load_networks(&dir);
        self.host_name = self
            .hosts
            .iter()
            .find(|host| host.0 == slot)
            .map_or(String::new(), |host| host.1.clone());
    }

    /// The list of saved hosts, one of them is in use.
    fn host_list(&mut self, ui: &mut egui::Ui) {
        if self.hosts.is_empty() {
            return;
        }
        let idle = !self.client.running();
        let mut chosen = None;
        card(ui, None, |ui| {
            title(ui, "Your hosts", "");
            for (slot, name) in &self.hosts {
                if choice(ui, idle, *slot == self.slot, name).clicked() {
                    chosen = Some(*slot);
                }
            }
            let free = free_slot(&self.hosts);
            let adding = !self.client_stored.paired;
            if !idle {
                ui.label(
                    RichText::new("Disconnect to use another host.")
                        .small()
                        .color(palette(ui).muted),
                );
            } else if !adding
                && let Some(free) = free
                && secondary(ui, true, "+  Add a host").clicked()
            {
                chosen = Some(free);
            }
        });
        if let Some(slot) = chosen {
            self.select(slot);
            self.link.clear();
            if self.client_stored.paired {
                let _ = std::fs::write(self.data.join("last-host"), slot.to_string());
            }
        }
    }

    fn announce(&mut self) {
        for (side, process) in [("Host", &mut self.host), ("Client", &mut self.client)] {
            for (kind, title, text) in std::mem::take(&mut process.state.news) {
                let failure = process.failure.as_deref().filter(|_| kind == Kind::Error);
                self.toasts
                    .add(kind, &format!("{side}: {title}"), failure.unwrap_or(text));
            }
        }
    }

    /// After `--background`: opens the host, also when the network was not ready the first time.
    fn keep_host_open(&mut self, wake: &Wake) {
        if !self.keep_open || self.locked.is_some() || self.host.running() {
            return;
        }
        if Instant::now() < self.retry_at {
            return;
        }
        self.host_stored = stored(&self.data.join("host"));
        self.host_networks = load_networks(&self.data.join("host"));
        if self.host_stored.relay.is_some() {
            if !self.host_stored.paired {
                self.keep_open = false;
                return;
            }
            self.open_connection(wake);
        }
        self.retry_at = Instant::now() + self.retry_after;
        self.retry_after = (self.retry_after * 2).min(LAST_RETRY);
    }

    fn unattended_card(&mut self, ui: &mut egui::Ui) {
        let state = self.data.join("host");
        let idle = !self.host.running();
        card(ui, None, |ui| {
            title(
                ui,
                "Without someone at this computer",
                "reco can open this host by itself, and your phone can give the client its code.",
            );
            ui.add_space(8.0);
            let mut on = self.autostart;
            if toggle(
                ui,
                &mut on,
                "Open this host when I sign in",
                "After a restart, the host is open once you have signed in.",
            ) {
                if let Err(error) = autostart::set(on) {
                    self.toasts
                        .add(Kind::Error, "Autostart not changed", &error.to_string());
                }
                self.autostart = autostart::is_on();
            }
            ui.add_space(4.0);
            ui.separator();
            ui.add_space(4.0);
            ui.label(strong("Authenticator app", 14.0));
            ui.add_enabled_ui(idle, |ui| self.authenticator_form(ui, &state));
            if !idle {
                ui.label(
                    RichText::new("Close the connection to change the authenticator.")
                        .small()
                        .color(palette(ui).muted),
                );
            }
        });
    }

    fn authenticator_form(&mut self, ui: &mut egui::Ui, state: &Path) {
        if let Some(uri) = self.new_secret.clone() {
            compatible_apps(ui);
            ui.label("1. Scan this with your authenticator app, or type the key into it.");
            qr_code(ui, &uri);
            let key = uri.split_once("secret=").map_or("", |parts| parts.1);
            ui.monospace(key.split('&').next().unwrap_or(""));
            ui.label("2. Enter the code that the app shows now.");
            input(ui, &mut self.app_code, "123456");
            self.app_code.retain(|c| c.is_ascii_digit());
            self.app_code.truncate(6);
            if let Some(failure) = &self.app_failure {
                ui.colored_label(palette(ui).red, failure);
            }
            ui.horizontal(|ui| {
                if primary(ui, self.app_code.len() == 6, "Confirm").clicked() {
                    match process::authenticator(state, &["confirm", &self.app_code]) {
                        Ok(_) => {
                            self.finish_authenticator(state);
                            self.toasts.add(
                                Kind::Success,
                                "Authenticator on",
                                "The client can now use the code of your app.",
                            );
                        }
                        Err(_) => {
                            self.app_failure = Some(
                                "Wrong code. Check the time of this computer and of your phone."
                                    .into(),
                            );
                        }
                    }
                    self.app_code.clear();
                }
                if secondary(ui, true, "Cancel").clicked() {
                    self.change_authenticator(state, "off");
                }
            });
        } else if self.host_stored.authenticator {
            ui.label("Authenticator app is on: the client types its code or the one shown here.");
            if danger(ui, true, "Turn off the authenticator").clicked() {
                self.change_authenticator(state, "off");
            }
        } else {
            compatible_apps(ui);
            if secondary(ui, true, "Set up an authenticator app").clicked() {
                self.change_authenticator(state, "new");
            }
        }
    }

    fn change_authenticator(&mut self, state: &Path, word: &str) {
        match process::authenticator(state, &[word]) {
            Ok(secret) => {
                self.finish_authenticator(state);
                self.new_secret = secret;
            }
            Err(error) => {
                self.toasts
                    .add(Kind::Error, "Authenticator not changed", &error.to_string());
            }
        }
    }

    fn finish_authenticator(&mut self, state: &Path) {
        self.new_secret = None;
        self.app_code.clear();
        self.app_failure = None;
        self.host_stored = stored(state);
    }

    fn setup_form(&mut self, ui: &mut egui::Ui, wake: &Wake) {
        ui.label("1. On the server, run  sudo reco-relay invite");
        ui.label("2. Paste the line it prints here.");
        input(ui, &mut self.invite, "reco-join://...");
        let target = link::parse_invite(&self.invite)
            .map(|(relay, code)| (relay.to_string(), code.to_string()));
        if !self.invite.trim().is_empty() && target.is_none() {
            ui.colored_label(palette(ui).red, link::problem(&self.invite, true));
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
            card(ui, Some(palette(ui).yellow), |ui| {
                title(
                    ui,
                    "A client wants to pair",
                    "Allow only if the client shows the same number.",
                );
                ui.label(RichText::new(&fingerprint).monospace().size(24.0));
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
            card(ui, Some(palette(ui).fill), |ui| {
                title(ui, "Type this code on the client", "");
                let spaced = match code.split_at_checked(3) {
                    Some((first, second)) => format!("{first} {second}"),
                    None => code,
                };
                ui.label(RichText::new(spaced).monospace().size(40.0));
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
                    self.keep_open = false;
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
        if networks::devices(&self.host_networks).next().is_some() && !forwarding_is_on() {
            ui.colored_label(
                palette(ui).yellow,
                if cfg!(windows) {
                    "Sharing is off. Run once as administrator:  reco share on"
                } else if cfg!(target_os = "macos") {
                    "Forwarding is off. Run once:  sudo reco-share on"
                } else {
                    "Forwarding is off. Run once:  sudo systemctl enable --now reco-share"
                },
            );
        }
        summary(
            ui,
            &[
                (
                    "Shared devices",
                    networks::devices(&self.host_networks).count().to_string(),
                ),
                (
                    "Authenticator",
                    on_off(self.host_stored.authenticator).into(),
                ),
                ("Autostart", on_off(self.autostart).into()),
            ],
        );
    }

    fn host_settings(&mut self, ui: &mut egui::Ui, wake: &Wake) {
        let set_up = self.host_stored.relay.is_some();
        if !set_up {
            ui.colored_label(
                palette(ui).yellow,
                "This computer is not set up as a host yet. What you choose here counts once it is.",
            );
        }
        let state = self.data.join("host");
        let paired = self.host_stored.paired || self.host.state.connected();
        let idle = !self.host.running();
        card(ui, None, |ui| {
            title(
                ui,
                "Devices the client may reach",
                "This computer, and devices or networks around it that you add. Nothing else is \
                 reachable. All ports are open unless you limit them.",
            );
            let form = &mut self.network_form;
            if network_editor(ui, form, &mut self.host_networks, idle, true) {
                save_networks(&state, &self.host_networks);
            }
        });
        self.unattended_card(ui);
        if set_up && !paired && idle {
            ui.collapsing("Use another relay", |ui| {
                card(ui, None, |ui| self.setup_form(ui, wake));
            });
        }
    }

    fn client_tab(&mut self, ui: &mut egui::Ui, wake: &Wake) {
        let state = host_dir(&self.data, self.slot);
        let idle = !self.client.running();
        status_panel(
            ui,
            &self.client,
            self.client_stored.relay.as_deref(),
            ("host", "10.77.0.1"),
            self.test_mode,
        );

        if self.client.state.code_needed {
            card(ui, Some(palette(ui).fill), |ui| {
                title(
                    ui,
                    "Enter the code",
                    "6 digits, shown by the host or by your authenticator app.",
                );
                let field = ui.add(
                    egui::TextEdit::singleline(&mut self.connection_code)
                        .hint_text(RichText::new("123456").monospace().size(28.0))
                        .font(egui::FontId::monospace(28.0))
                        .margin(egui::Margin::symmetric(10, 6))
                        .char_limit(7)
                        .desired_width(150.0),
                );
                if field.changed() {
                    self.connection_code.retain(|c| c.is_ascii_digit());
                    self.connection_code.truncate(6);
                }
                let complete = self.connection_code.len() == 6;
                let enter = field.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
                if (primary(ui, complete, "Send code").clicked() || enter) && complete {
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
                let name = self.host_name.clone();
                title(ui, &name, explanation);
                ui.horizontal(|ui| {
                    if idle {
                        if primary(ui, true, "Connect").clicked() {
                            let words = self.run_words(vec!["connect"], &self.client_networks);
                            self.client
                                .start("reco", &args(&words, &state), Arc::clone(wake));
                        }
                        if danger(ui, true, "Forget this host").clicked() {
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
            input(
                ui,
                &mut self.host_name,
                "Name for this host, for example Office",
            );
            let target = link::parse(&self.link)
                .map(|(relay, code, shared)| (relay.to_string(), code.to_string(), shared));
            if !self.link.trim().is_empty() && target.is_none() {
                ui.colored_label(palette(ui).red, link::problem(&self.link, false));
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
                        if let Err(error) = make_private_dir(&state) {
                            eprintln!("reco-gui: cannot create {}: {error}", state.display());
                        }
                        save_networks(&state, shared);
                        if let Err(error) = process::save_label(&state, &self.host_name) {
                            eprintln!("reco-gui: cannot store the name: {error}");
                        }
                        let _ = std::fs::write(self.data.join("last-host"), self.slot.to_string());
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

        self.host_list(ui);
        network_hint(ui, &self.client);
        if self.client_stored.paired {
            let count = self.client_networks.len().to_string();
            summary(ui, &[("Devices behind the host", count)]);
        }
    }

    fn client_settings(&mut self, ui: &mut egui::Ui) {
        ui.label(
            RichText::new("Autostart and the authenticator app are settings of the host.")
                .color(palette(ui).muted),
        );
        if secondary(ui, true, "Show the settings of the host").clicked() {
            self.tab = Tab::Host;
        }
        if !self.client_stored.paired {
            card(ui, None, |ui| {
                title(
                    ui,
                    "Devices behind the host",
                    "You can change them after you have joined a host. Its link brings the first ones.",
                );
            });
            return;
        }
        let state = host_dir(&self.data, self.slot);
        let idle = !self.client.running();
        card(ui, None, |ui| {
            title(ui, "Name of this host", "");
            input(ui, &mut self.host_name, "Office");
            if secondary(ui, !self.host_name.trim().is_empty(), "Save name").clicked() {
                match process::save_label(&state, &self.host_name) {
                    Ok(()) => self.hosts = saved_hosts(&self.data),
                    Err(error) => {
                        self.toasts
                            .add(Kind::Error, "Name not saved", &error.to_string());
                    }
                }
            }
        });
        card(ui, None, |ui| {
            title(
                ui,
                "Devices behind the host",
                "Use their normal addresses. The host has to allow the same ones.",
            );
            let form = &mut self.network_form;
            if network_editor(ui, form, &mut self.client_networks, idle, false) {
                save_networks(&state, &self.client_networks);
            }
        });
    }

    fn settings(&mut self, context: &egui::Context, wake: &Wake) {
        if !self.settings_open {
            return;
        }
        let screen = context.content_rect().size();
        let style = context.global_style();
        let colors = reco_gui::theme::palette_of(style.visuals.dark_mode);
        let frame = egui::Frame::popup(&style)
            .fill(colors.background)
            .corner_radius(egui::CornerRadius::same(CARD_RADIUS + 4))
            .inner_margin(egui::Margin::same(20));
        let modal = egui::Modal::new(egui::Id::new("settings"))
            .frame(frame)
            .backdrop_color(egui::Color32::from_black_alpha(120));
        let response = modal.show(context, |ui| {
            ui.set_width((screen.x - 72.0).min(600.0));
            let mut close = false;
            ui.horizontal(|ui| {
                let side = match self.tab {
                    Tab::Host => "Settings of the host",
                    Tab::Client => "Settings of the client",
                };
                ui.label(strong(side, 19.0));
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    close = primary(ui, true, "Done").clicked();
                });
            });
            ui.add_space(4.0);
            egui::ScrollArea::vertical()
                .max_height(screen.y - 170.0)
                .min_scrolled_height(screen.y - 170.0)
                .show(ui, |ui| {
                    match self.tab {
                        Tab::Host => self.host_settings(ui, wake),
                        Tab::Client => self.client_settings(ui),
                    }
                    self.advanced(ui);
                    log_view(
                        ui,
                        match self.tab {
                            Tab::Host => &mut self.host,
                            Tab::Client => &mut self.client,
                        },
                    );
                });
            close
        });
        if response.inner || response.should_close() {
            self.settings_open = false;
        }
    }

    fn header(&mut self, ui: &mut egui::Ui) {
        ui.horizontal(|ui| {
            mark(ui, &self.mark, 24.0);
            ui.label(strong("reco", 22.0));
            ui.label(
                RichText::new("encrypted tunnel")
                    .small()
                    .color(palette(ui).muted),
            );
            if self.locked.is_none() {
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    if secondary(ui, true, "⚙  Settings").clicked() {
                        self.settings_open = true;
                    }
                });
            }
        });
        ui.add_space(6.0);
    }

    fn tabs(&mut self, ui: &mut egui::Ui) {
        let tabs = [
            widgets::Tab {
                name: "Host",
                explanation: "This computer is reached",
                running: self.host.running(),
            },
            widgets::Tab {
                name: "Client",
                explanation: "Connect to another computer",
                running: self.client.running(),
            },
        ];
        let selected = usize::from(self.tab == Tab::Client);
        self.tab = match tab_bar(ui, &tabs, selected) {
            0 => Tab::Host,
            _ => Tab::Client,
        };
    }

    fn advanced(&mut self, ui: &mut egui::Ui) {
        let idle = !self.host.running() && !self.client.running();
        ui.collapsing("Advanced", |ui| {
            ui.add_enabled(
                idle,
                egui::Checkbox::new(
                    &mut self.test_mode,
                    "Test mode: connect without a network device, programs cannot use it",
                ),
            );
        });
    }

    fn footer(&mut self, ui: &mut egui::Ui) {
        let notice =
            "No warranty, no liability: you use reco at your own risk. Apache License 2.0.";
        ui.add_space(8.0);
        ui.vertical_centered(|ui| {
            ui.label(RichText::new(notice).small().color(palette(ui).muted));
        });
    }

    /// One frame of the window.
    fn draw(&mut self, ui: &mut egui::Ui) {
        let context = ui.ctx().clone();
        let wake: Wake = Arc::new(move || context.request_repaint());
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
            .inner_margin(egui::Margin::same(24))
            .show(ui, |ui| {
                let width = ui.available_width().min(CONTENT_WIDTH);
                let side = (ui.available_width() - width) / 2.0;
                let column = |ui: &mut egui::Ui, content: &mut dyn FnMut(&mut egui::Ui)| {
                    ui.horizontal(|ui| {
                        ui.add_space(side);
                        ui.vertical(|ui| {
                            ui.set_width(width);
                            content(ui);
                        });
                    });
                };
                column(ui, &mut |ui| {
                    self.header(ui);
                    if self.locked.is_none() {
                        self.tabs(ui);
                    }
                });
                ui.add_space(6.0);
                if let Some(new) = self.locked {
                    column(ui, &mut |ui| self.password_page(ui, new));
                    return;
                }
                egui::ScrollArea::vertical()
                    .auto_shrink(false)
                    .show(ui, |ui| {
                        column(ui, &mut |ui| {
                            match self.tab {
                                Tab::Host => self.host_tab(ui, &wake),
                                Tab::Client => self.client_tab(ui, &wake),
                            }
                            self.footer(ui);
                        });
                    });
            });
        self.settings(ui.ctx(), &wake);
        self.toasts.show(ui.ctx());
    }
}

/// A link can name addresses whose traffic then goes to the host, so a person has to agree.
fn ask_for_networks(ui: &mut egui::Ui, shared: &[String], agreed_link: &mut String, link: &str) {
    if shared.is_empty() {
        return;
    }
    ui.colored_label(
        palette(ui).yellow,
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
        .color(palette(ui).muted),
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
    if let Err(error) = process::save_networks(state, shared) {
        eprintln!("reco-gui: cannot store the networks: {error}");
    }
}

fn network_hint(ui: &mut egui::Ui, process: &Process) {
    if process.state.no_network_device {
        card(ui, Some(palette(ui).red), |ui| {
            title(
                ui,
                "No permission for the network device",
                if cfg!(any(target_os = "macos", windows)) {
                    "Install reco with its installer, or switch on test mode in Settings."
                } else {
                    "Install reco with packaging/install.sh, or switch on test mode in Settings."
                },
            );
        });
    }
}

impl eframe::App for App {
    // Also runs while the window is minimized.
    fn logic(&mut self, context: &egui::Context, _frame: &mut eframe::Frame) {
        if self.tray.is_some() {
            tray::keep_running(context);
        }
        if std::mem::take(&mut self.start_minimized) {
            tray::minimize(context);
        }
        if std::fs::remove_file(self.data.join("show")).is_ok() {
            tray::open(context);
        }
        if std::fs::remove_file(self.data.join("open-host")).is_ok() {
            self.keep_open = true;
            self.retry_at = Instant::now();
        }
        let repaint = context.clone();
        let wake: Wake = Arc::new(move || repaint.request_repaint());
        self.host.poll();
        self.client.poll();
        self.announce();
        self.keep_host_open(&wake);
        context.request_repaint_after(Duration::from_secs(1));
    }

    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        self.draw(ui);
    }
}

/// Only one window may run: a second would open the same host again.
fn only_window(data: &Path, background: bool) -> Option<File> {
    std::fs::create_dir_all(data).ok()?;
    let lock = File::options()
        .create(true)
        .read(true)
        .append(true)
        .open(data.join("lock"))
        .ok()?;
    if let Err(std::fs::TryLockError::WouldBlock) = lock.try_lock() {
        // A start at sign in must not pop up the window that already runs.
        let wish = if background { "open-host" } else { "show" };
        let _ = std::fs::write(data.join(wish), "");
        std::process::exit(0);
    }
    Some(lock)
}

fn main() -> eframe::Result {
    let background = std::env::args_os().any(|word| word == "--background");
    let _lock = only_window(&data_dir(), background);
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
            Ok(Box::new(App::new(&context.egui_ctx, background)))
        }),
    )
}
