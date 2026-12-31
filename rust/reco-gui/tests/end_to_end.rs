use std::{
    ffi::OsString,
    path::Path,
    sync::Arc,
    thread,
    time::{Duration, Instant},
};

use reco_gui::{
    link,
    process::{Process, RelayState, Stored, Wake, stored},
};

fn args(words: &[&str], state: &Path) -> Vec<OsString> {
    let mut args: Vec<OsString> = words.iter().map(OsString::from).collect();
    args.push("--state".into());
    args.push(state.into());
    args
}

fn wait_until(process: &mut Process, what: &str, done: impl Fn(&Process) -> bool) {
    let deadline = Instant::now() + Duration::from_secs(90);
    loop {
        process.poll();
        if done(process) {
            return;
        }
        assert!(Instant::now() < deadline, "no {what}: {:#?}", process.log);
        thread::sleep(Duration::from_millis(20));
    }
}

/// Both sides are connected and still are a while later, then the client leaves.
fn stays_connected(client: &mut Process, host: &mut Process) {
    wait_until(client, "connection", |p| p.state.connected());
    wait_until(host, "connection", |p| p.state.connected());
    std::thread::sleep(Duration::from_secs(12));
    client.poll();
    host.poll();
    assert!(
        client.running() && client.state.connected(),
        "{:#?}",
        client.log
    );
    assert!(host.state.connected(), "{:#?}", host.log);
    client.stop();
    wait_until(client, "end of the client", |p| !p.running());
    assert_eq!(client.status, "finished", "{:#?}", client.log);
    wait_until(host, "disconnect", |p| !p.state.connected());
}

#[test]
#[ignore = "needs `make` and UDP port 51820"]
fn relay_host_and_client_connect() {
    let dir = std::env::temp_dir().join(format!("reco-gui-test-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    let wake: Wake = Arc::new(|| {});
    let address = "localhost:51820";
    let (host_dir, client_dir) = (dir.join("host"), dir.join("client"));

    let mut relay = Process::default();
    relay.start("reco-relay", &args(&[], &dir.join("relay")), wake.clone());
    wait_until(&mut relay, "listening relay", |p| {
        p.log.iter().any(|line| line.contains("relay listening"))
    });

    let mut invite = Process::default();
    invite.start(
        "reco-relay",
        &args(&["invite"], &dir.join("relay")),
        wake.clone(),
    );
    wait_until(&mut invite, "end of invite", |p| {
        !p.running() && p.log.len() > 4
    });
    let join = invite
        .log
        .iter()
        .find_map(|line| {
            line.split_whitespace()
                .find(|word| word.len() == 14 && word.matches('-').count() == 2)
        })
        .expect("join code")
        .to_string();

    let mut host = Process::default();
    let words = ["join", address, join.as_str(), "--events"];
    host.start("reco", &args(&words, &host_dir), wake.clone());
    wait_until(&mut host, "join", |p| !p.running());
    assert_eq!(host.status, "finished");
    let joined = Stored {
        relay: Some(address.into()),
        paired: false,
        authenticator: false,
    };
    assert_eq!(stored(&host_dir), joined);

    let run = ["--events", "--listen", "0", "--test"];
    let words: Vec<&str> = ["host"].into_iter().chain(run).collect();
    host.start("reco", &args(&words, &host_dir), wake.clone());
    wait_until(&mut host, "pair code", |p| p.state.pair_code.is_some());
    assert_eq!(host.state.relay, RelayState::Online);
    let shared = link::make(address, host.state.pair_code.as_deref().unwrap(), &[]);
    let (relay_of_link, pair, _) = link::parse(&shared).unwrap();

    let mut client = Process::default();
    let words: Vec<&str> = ["connect", relay_of_link, pair]
        .into_iter()
        .chain(run)
        .collect();
    client.start("reco", &args(&words, &client_dir), wake.clone());
    wait_until(&mut host, "question to allow", |p| {
        p.state.approve.is_some()
    });
    client.poll();
    assert_eq!(host.state.approve, client.state.fingerprint);
    host.send_line("y");
    stays_connected(&mut client, &mut host);
    assert!(stored(&client_dir).paired);

    let words: Vec<&str> = ["connect"].into_iter().chain(run).collect();
    client.start("reco", &args(&words, &client_dir), wake);
    wait_until(&mut host, "connection code", |p| {
        p.state.connection_code.is_some()
    });
    let code = host.state.connection_code.clone().unwrap();
    wait_until(&mut client, "question for the code", |p| {
        p.state.code_needed
    });
    client.send_line(&code);
    stays_connected(&mut client, &mut host);

    host.stop();
    wait_until(&mut host, "end of the host", |p| !p.running());
    relay.stop();
    wait_until(&mut relay, "end of the relay", |p| !p.running());
    let _ = std::fs::remove_dir_all(&dir);
}
