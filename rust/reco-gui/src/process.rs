use crate::{networks, toasts::Kind};
use std::{
    collections::VecDeque,
    ffi::OsString,
    io::{self, BufRead, BufReader, Read, Write},
    path::PathBuf,
    process::{Child, Command, ExitStatus, Stdio},
    sync::{
        Arc, Mutex,
        mpsc::{self, Receiver, Sender},
    },
    thread,
    time::{Duration, Instant},
};

const LOG_LINES: usize = 500;

pub type Wake = Arc<dyn Fn() + Send + Sync>;

/// A command for one of our programs. On Windows without a console window of its own.
fn command(path: &std::path::Path) -> Command {
    #[allow(unused_mut)]
    let mut command = Command::new(path);
    #[cfg(windows)]
    std::os::windows::process::CommandExt::creation_flags(&mut command, 0x0800_0000);
    #[cfg(target_os = "linux")]
    if path.file_stem().is_some_and(|name| name == "reco") {
        let held = PASSWORD.lock().ok().and_then(|held| held.clone());
        if let Some(password) = held {
            command.env("RECO_PASSWORD", password);
        } else if std::env::var_os("RECO_PASSWORD").is_none() {
            command.env("RECO_PASSWORD", "");
        }
    }
    command
}

pub fn program_exists(dir: &std::path::Path, program: &str) -> bool {
    dir.join(format!("{program}{}", std::env::consts::EXE_SUFFIX))
        .is_file()
}

pub fn bin_dir() -> PathBuf {
    if let Some(dir) = std::env::var_os("RECO_BIN_DIR") {
        return dir.into();
    }
    let installed = std::env::current_exe()
        .ok()
        .and_then(|exe| exe.parent().map(PathBuf::from))
        .filter(|dir| program_exists(dir, "reco"));
    installed.unwrap_or_else(|| concat!(env!("CARGO_MANIFEST_DIR"), "/../../build/debug").into())
}

#[derive(Default, Clone, Copy, PartialEq, Eq, Debug)]
pub enum RelayState {
    #[default]
    Connecting,
    Online,
    Offline,
}

#[derive(Default)]
pub struct State {
    pub pair_code: Option<String>,
    pub connection_code: Option<String>,
    pub approve: Option<String>,
    pub fingerprint: Option<String>,
    pub code_needed: bool,
    pub connected_since: Option<Instant>,
    /// Fingerprint of the other computer while connected.
    pub peer: Option<String>,
    pub relay: RelayState,
    pub no_network_device: bool,
    pub device: Option<String>,
    /// Bytes received and sent, where the system does not count them for us.
    pub traffic: Option<(u64, u64)>,
    /// Round trip to the relay in milliseconds.
    pub latency: Option<u64>,
    /// What keeps the connection from working, until it works again.
    pub problem: Option<&'static str>,
    /// Messages not shown yet: kind, title and text.
    pub news: Vec<(Kind, &'static str, &'static str)>,
}

/// Title and advice for the problems that reco reports.
fn problem_text(key: &str) -> Option<(&'static str, &'static str)> {
    Some(match key {
        "relay-silent" => (
            "Relay not reachable",
            "Check your internet connection, and on the server that reco-relay runs and its UDP port is open.",
        ),
        "relay-key" => (
            "Wrong relay",
            "The server has another key than expected. Pair again with a new link.",
        ),
        "not-allowed" => (
            "Refused by the relay",
            "This pairing was removed on the server. Pair again with a new link.",
        ),
        "host-offline" => (
            "Host not online",
            "Open the connection on the host. reco keeps trying.",
        ),
        "host-silent" => (
            "Host does not answer",
            "Check that both computers run the same version of reco, else pair again.",
        ),
        "closed-by-host" => ("Closed by the host", "The host ended the connection."),
        "code-refused" => (
            "Code not accepted",
            "Connect again and type the code of the host or of your authenticator app.",
        ),
        "wrong-code" => (
            "Pairing failed",
            "A wrong code was used. Send the client the new link.",
        ),
        "code-expired" => ("Link expired", "Send the client the new link."),
        "no-network-device" => (
            "No network device",
            "Install reco with its installer, or switch on test mode in Settings.",
        ),
        _ => return None,
    })
}

impl State {
    pub fn connected(&self) -> bool {
        self.connected_since.is_some()
    }

    fn tell(&mut self, kind: Kind, title: &'static str, text: &'static str) {
        self.news.push((kind, title, text));
    }

    fn report(&mut self, key: &str, kind: Kind) {
        if let Some((title, text)) = problem_text(key) {
            self.problem = Some(title);
            self.tell(kind, title, text);
        }
    }

    fn apply(&mut self, name: &str, value: &str) {
        let value_of = || Some(value.to_string());
        match name {
            "pair-code" => {
                self.pair_code = value_of();
                self.problem = None;
            }
            "connection-code" => {
                self.connection_code = value_of();
                self.problem = None;
                self.tell(
                    Kind::Info,
                    "A client is connecting",
                    "Type the code shown here, or that of your app, on the client.",
                );
            }
            "latency" => self.latency = value.parse().ok(),
            "problem" => self.report(value, Kind::Warning),
            "approve" => {
                self.approve = value_of();
                self.pair_code = None;
                self.problem = None;
                self.tell(
                    Kind::Warning,
                    "A client wants to pair",
                    "Compare the number, then allow or reject.",
                );
            }
            "paired" => {
                self.approve = None;
                self.problem = None;
                self.tell(
                    Kind::Success,
                    "Paired",
                    "Both computers now know each other.",
                );
            }
            "rejected" => {
                self.approve = None;
                self.tell(Kind::Warning, "Pairing rejected", "");
            }
            "fingerprint" => self.fingerprint = value_of(),
            "device" => self.device = value_of(),
            "traffic" => {
                self.traffic = value
                    .split_once(' ')
                    .and_then(|(received, sent)| Some((received.parse().ok()?, sent.parse().ok()?)))
            }
            "code-needed" => {
                self.code_needed = true;
                self.problem = None;
                self.tell(
                    Kind::Info,
                    "Enter the code",
                    "Shown by the host, or in your authenticator app.",
                );
            }
            "relay-state" => {
                let before = self.relay;
                self.relay = match value {
                    "online" => RelayState::Online,
                    "offline" => RelayState::Offline,
                    _ => RelayState::Connecting,
                };
                if self.relay == RelayState::Offline {
                    self.report("relay-silent", Kind::Error);
                } else if self.relay == RelayState::Online && before == RelayState::Offline {
                    self.problem = None;
                    self.tell(Kind::Success, "Relay reachable again", "");
                }
            }
            "connected" => {
                self.connected_since = Some(Instant::now());
                self.peer = value_of();
                self.code_needed = false;
                self.connection_code = None;
                self.problem = None;
                self.tell(
                    Kind::Success,
                    "Connected",
                    "The tunnel is open and encrypted.",
                );
            }
            "disconnected" => {
                if self.problem.is_none() {
                    self.tell(Kind::Info, "Disconnected", "");
                }
                self.connected_since = None;
                self.peer = None;
                self.connection_code = None;
            }
            "error" if value == "no-network-device" => {
                self.no_network_device = true;
                self.report(value, Kind::Error);
            }
            _ => {}
        }
    }
}

/// The newest warning or error of a program, without its time.
fn last_complaint(log: &VecDeque<String>) -> Option<String> {
    let this_run = log
        .iter()
        .rev()
        .take_while(|line| !line.starts_with("--- "));
    this_run.into_iter().find_map(|line| {
        [" ERROR ", " WARN  "]
            .iter()
            .find_map(|level| line.split_once(level))
            .map(|(_, message)| message.to_string())
    })
}

pub fn parse_event(line: &str) -> Option<(&str, &str)> {
    line.strip_prefix("@event ")?.split_once(' ')
}

pub struct Process {
    child: Option<Child>,
    sender: Sender<String>,
    lines: Receiver<String>,
    pub log: VecDeque<String>,
    pub status: String,
    /// Why the program ended, if it failed.
    pub failure: Option<String>,
    pub state: State,
}

impl Default for Process {
    fn default() -> Self {
        let (sender, lines) = mpsc::channel();
        Self {
            child: None,
            sender,
            lines,
            log: VecDeque::new(),
            status: "stopped".into(),
            failure: None,
            state: State::default(),
        }
    }
}

fn forward(source: impl Read + Send + 'static, sender: Sender<String>, wake: Wake) {
    thread::spawn(move || {
        for line in BufReader::new(source).lines() {
            let Ok(line) = line else { break };
            if sender.send(line).is_err() {
                break;
            }
            wake();
        }
        wake();
    });
}

pub fn find_code(line: &str) -> Option<&str> {
    line.split_whitespace().find(|word| {
        let parts: Vec<&str> = word.split('-').collect();
        parts.len() == 3
            && parts
                .iter()
                .all(|part| part.len() == 4 && part.chars().all(|c| c.is_ascii_alphanumeric()))
    })
}

pub fn find_connection_code(line: &str) -> Option<String> {
    let (_, code) = line.split_once("code for this connection: ")?;
    Some(code.trim().to_string())
}

impl Process {
    pub fn running(&self) -> bool {
        self.child.is_some()
    }

    pub fn start(&mut self, program: &str, args: &[OsString], wake: Wake) {
        if self.running() {
            return;
        }
        self.state = State::default();
        self.failure = None;
        let path = bin_dir().join(program);
        let spawned = command(&path)
            .args(args)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .spawn();
        match spawned {
            Ok(mut child) => {
                if let Some(out) = child.stdout.take() {
                    forward(out, self.sender.clone(), Arc::clone(&wake));
                }
                if let Some(err) = child.stderr.take() {
                    forward(err, self.sender.clone(), wake);
                }
                let mode = if args.iter().any(|arg| arg == "--test") {
                    " (test mode)"
                } else {
                    ""
                };
                self.push(format!("--- {program} started{mode}"));
                self.status = "running".into();
                self.child = Some(child);
            }
            Err(error) => {
                self.status = "not started".into();
                self.push(format!(
                    "--- cannot start {}: {error}. Run `make` first.",
                    path.display()
                ));
            }
        }
    }

    fn push(&mut self, line: String) {
        if let Some((name, value)) = parse_event(&line) {
            self.state.apply(name, value);
            return;
        }
        if self.log.len() == LOG_LINES {
            self.log.pop_front();
        }
        self.log.push_back(line);
    }

    pub fn poll(&mut self) {
        while let Ok(line) = self.lines.try_recv() {
            self.push(line);
        }
        let ended: Option<io::Result<ExitStatus>> = self
            .child
            .as_mut()
            .and_then(|child| child.try_wait().transpose());
        if let Some(result) = ended {
            self.child = None;
            // The last lines of a program may arrive after it has ended.
            thread::sleep(Duration::from_millis(30));
            while let Ok(line) = self.lines.try_recv() {
                self.push(line);
            }
            self.state.connected_since = None;
            self.state.peer = None;
            self.state.code_needed = false;
            self.state.connection_code = None;
            self.state.pair_code = None;
            self.state.approve = None;
            if self.state.problem.is_none() && !matches!(&result, Ok(status) if status.success()) {
                self.state.tell(Kind::Error, "Ended with an error", "");
                self.failure = last_complaint(&self.log);
            }
            self.status = match result {
                Ok(status) if status.success() => "finished".into(),
                Ok(status) => format!("failed ({status})"),
                Err(error) => format!("unknown ({error})"),
            };
        }
    }

    pub fn send_line(&mut self, text: &str) {
        let Some(stdin) = self.child.as_mut().and_then(|child| child.stdin.as_mut()) else {
            return;
        };
        if let Err(error) = writeln!(stdin, "{text}") {
            self.push(format!("--- cannot send input: {error}"));
        }
    }

    #[cfg(windows)]
    pub fn stop(&mut self) {
        if self.running() {
            self.send_line("stop");
        }
    }

    #[cfg(unix)]
    pub fn stop(&mut self) {
        if let Some(child) = self.child.as_mut()
            && matches!(child.try_wait(), Ok(None))
            && let Ok(id) = libc::pid_t::try_from(child.id())
        {
            unsafe { libc::kill(id, libc::SIGTERM) };
        }
    }
}

impl Drop for Process {
    fn drop(&mut self) {
        self.stop();
        let Some(child) = self.child.as_mut() else {
            return;
        };
        let deadline = Instant::now() + Duration::from_millis(1500);
        while matches!(child.try_wait(), Ok(None)) {
            if Instant::now() >= deadline {
                let _ = child.kill();
                let _ = child.wait();
                break;
            }
            thread::sleep(Duration::from_millis(20));
        }
    }
}

#[derive(Default, PartialEq, Eq, Debug)]
pub struct Stored {
    pub relay: Option<String>,
    pub paired: bool,
    /// The host also takes codes of an authenticator app.
    pub authenticator: bool,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Unlock {
    Open,
    New,
    Needed,
    Failed,
}

static PASSWORD: Mutex<Option<String>> = Mutex::new(None);

pub fn set_password(password: Option<String>) {
    if let Ok(mut held) = PASSWORD.lock() {
        *held = password;
    }
}

pub fn unlock(reco: &std::path::Path, state_dir: Option<&std::path::Path>) -> Unlock {
    let mut command = command(reco);
    command.args(["password", "--events"]);
    if let Some(dir) = state_dir {
        command.arg("--state").arg(dir);
    }
    let Ok(output) = command.output() else {
        return Unlock::Failed;
    };
    if output.status.success() {
        return Unlock::Open;
    }
    let text = String::from_utf8_lossy(&output.stdout);
    match text
        .lines()
        .filter_map(parse_event)
        .find(|e| e.0 == "password")
    {
        Some((_, "new")) => Unlock::New,
        Some(_) => Unlock::Needed,
        None => Unlock::Failed,
    }
}

pub fn stored(state_dir: &std::path::Path) -> Stored {
    let mut stored = Stored::default();
    let output = command(&bin_dir().join("reco"))
        .args(["status", "--events", "--state"])
        .arg(state_dir)
        .output();
    let Ok(output) = output else {
        return stored;
    };
    for line in String::from_utf8_lossy(&output.stdout).lines() {
        match parse_event(line) {
            Some(("relay", value)) if value != "-" => stored.relay = Some(value.to_string()),
            Some(("peer", value)) => stored.paired = value != "none",
            Some(("authenticator", value)) => stored.authenticator = value == "on",
            _ => {}
        }
    }
    stored
}

/// Runs `reco authenticator`. A new secret comes back as the address for the app.
pub fn authenticator(
    state_dir: &std::path::Path,
    words: &[&str],
) -> std::io::Result<Option<String>> {
    let output = command(&bin_dir().join("reco"))
        .arg("authenticator")
        .args(words)
        .args(["--events", "--state"])
        .arg(state_dir)
        .output()?;
    if !output.status.success() {
        return Err(std::io::Error::other(
            String::from_utf8_lossy(&output.stderr).trim().to_string(),
        ));
    }
    Ok(String::from_utf8_lossy(&output.stdout)
        .lines()
        .filter_map(parse_event)
        .find(|(name, _)| *name == "authenticator-uri")
        .map(|(_, uri)| uri.to_string()))
}

fn networks_command(state_dir: &std::path::Path, list: Option<&str>) -> std::io::Result<String> {
    let mut command = command(&bin_dir().join("reco"));
    command.arg("networks");
    command.args(list);
    let output = command
        .args(["--events", "--state"])
        .arg(state_dir)
        .output()?;
    if !output.status.success() {
        return Err(std::io::Error::other(
            String::from_utf8_lossy(&output.stderr).trim().to_string(),
        ));
    }
    Ok(String::from_utf8_lossy(&output.stdout).into_owned())
}

pub fn save_networks(state_dir: &std::path::Path, shared: &[String]) -> std::io::Result<()> {
    let list = if shared.is_empty() {
        "none".to_string()
    } else {
        shared.join(",")
    };
    networks_command(state_dir, Some(&list)).map(drop)
}

/// The name of a paired host, stored encrypted by `reco` as hex.
pub fn save_label(state_dir: &std::path::Path, name: &str) -> std::io::Result<()> {
    let hex = label_hex(name);
    let word = if hex.is_empty() { "none" } else { &hex };
    let output = command(&bin_dir().join("reco"))
        .args(["label", word, "--events", "--state"])
        .arg(state_dir)
        .output()?;
    if output.status.success() {
        return Ok(());
    }
    Err(std::io::Error::other(
        String::from_utf8_lossy(&output.stderr).trim().to_string(),
    ))
}

pub fn load_label(state_dir: &std::path::Path) -> String {
    let output = command(&bin_dir().join("reco"))
        .args(["label", "--events", "--state"])
        .arg(state_dir)
        .output();
    let Ok(output) = output else {
        return String::new();
    };
    String::from_utf8_lossy(&output.stdout)
        .lines()
        .filter_map(parse_event)
        .find(|(name, _)| *name == "label")
        .map(|(_, value)| label_text(value))
        .unwrap_or_default()
}

/// At most 64 bytes, cut between two characters.
fn label_hex(name: &str) -> String {
    let mut name = name.trim().to_string();
    while name.len() > 64 {
        name.pop();
    }
    name.bytes().map(|byte| format!("{byte:02x}")).collect()
}

fn label_text(hex: &str) -> String {
    let bytes = hex
        .as_bytes()
        .chunks(2)
        .map(|pair| {
            std::str::from_utf8(pair)
                .ok()
                .and_then(|pair| u8::from_str_radix(pair, 16).ok())
        })
        .collect::<Option<Vec<u8>>>();
    bytes
        .and_then(|bytes| String::from_utf8(bytes).ok())
        .unwrap_or_default()
}

pub fn load_networks(state_dir: &std::path::Path) -> Vec<String> {
    let file = state_dir.join("networks");
    if let Ok(content) = std::fs::read_to_string(&file)
        && !content.starts_with("reco1 ")
    {
        let shared = networks::list(&content);
        if save_networks(state_dir, &shared).is_ok()
            && std::fs::read_to_string(&file).is_ok_and(|now| now == content)
        {
            let _ = std::fs::remove_file(&file);
        }
        return shared;
    }
    let output = networks_command(state_dir, None).unwrap_or_default();
    output
        .lines()
        .filter_map(parse_event)
        .find(|(name, _)| *name == "networks")
        .map(|(_, value)| networks::list(value))
        .unwrap_or_default()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names_survive_the_command_line() {
        for name in ["", "NAS", "Büro \"oben\""] {
            assert_eq!(label_text(&label_hex(name)), name);
        }
        assert!(label_hex(&"ü".repeat(40)).len() <= 128);
        assert_eq!(label_text("none"), "");
    }

    #[test]
    fn events_change_the_state() {
        let mut state = State::default();
        for line in [
            "@event pair-code R8F2-K7QM-4TXR",
            "@event approve 0011223344556677",
        ] {
            let (name, value) = parse_event(line).unwrap();
            state.apply(name, value);
        }
        assert_eq!(state.approve.as_deref(), Some("0011223344556677"));
        assert_eq!(state.pair_code, None);
        state.apply("connected", "-");
        assert!(state.connected());
        assert_eq!(state.peer.as_deref(), Some("-"));
        state.apply("relay-state", "online");
        assert_eq!(state.relay, RelayState::Online);
        state.apply("disconnected", "-");
        assert!(!state.connected() && state.peer.is_none());
        state.news.clear();
        state.apply("problem", "host-offline");
        state.apply("latency", "23");
        assert_eq!(state.problem, Some("Host not online"));
        assert_eq!(state.latency, Some(23));
        assert_eq!(state.news.len(), 1);
        state.apply("code-needed", "-");
        assert_eq!(state.problem, None);
        let log = ["1 ERROR old", "--- reco started", "2 INFO  fine"];
        let log: VecDeque<String> = log.map(String::from).into();
        assert_eq!(last_complaint(&log), None);
        assert_eq!(parse_event("12:00:00.000 INFO  registered"), None);
    }
}
