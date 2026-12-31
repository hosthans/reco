use crate::networks;

const SCHEME: &str = "reco://";
const INVITE_SCHEME: &str = "reco-join://";

fn is_code(text: &str) -> bool {
    let parts: Vec<&str> = text.split('-').collect();
    parts.len() == 3
        && parts
            .iter()
            .all(|part| part.len() == 4 && part.chars().all(|c| c.is_ascii_alphanumeric()))
}

pub fn is_relay(text: &str) -> bool {
    let Some((name, port)) = text.rsplit_once(':') else {
        return false;
    };
    !name.is_empty()
        && name.len() < 254
        && !name.starts_with('-')
        && name
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '.' || c == '-')
        && port.parse::<u16>().is_ok_and(|port| port != 0)
}

pub fn make(relay: &str, code: &str, shared: &[String]) -> String {
    let mut link = format!("{SCHEME}{relay}/{code}");
    // The ports and the entry of the host stay on the host, only it checks them.
    let addresses: Vec<&str> = networks::devices(shared)
        .map(|entry| networks::bare(entry))
        .collect();
    if !addresses.is_empty() {
        link.push_str("?net=");
        link.push_str(&addresses.join(","));
    }
    link
}

/// Why `text` is not the link of a host, or the invite of a relay.
pub fn problem(text: &str, invite: bool) -> &'static str {
    let text = text.trim();
    let (wanted, other) = if invite {
        (INVITE_SCHEME, SCHEME)
    } else {
        (SCHEME, INVITE_SCHEME)
    };
    if text.starts_with(other) {
        return if invite {
            "This is the link of a host, it belongs on the tab Client."
        } else {
            "This is an invite for a new host, it belongs on the tab Host."
        };
    }
    let Some(rest) = text.strip_prefix(wanted) else {
        return if invite {
            "An invite starts with reco-join://"
        } else {
            "A link starts with reco://"
        };
    };
    let rest = rest.split_once("?net=").map_or(rest, |parts| parts.0);
    let Some((relay, code)) = rest.split_once('/') else {
        return "The code is missing, copy the whole line.";
    };
    if !is_relay(relay) {
        "The address of the server or its port is wrong."
    } else if !is_code(code) {
        "The code is incomplete or has wrong characters, copy the whole line."
    } else {
        "The addresses at the end of the link are not allowed."
    }
}

/// Relay, code and the networks behind the host.
pub fn parse(link: &str) -> Option<(&str, &str, Vec<String>)> {
    let link = link.trim();
    let (link, shared) = match link.split_once("?net=") {
        Some((link, list)) => (
            link,
            list.split(',')
                .map(networks::parse)
                .collect::<Option<Vec<String>>>()?,
        ),
        None => (link, Vec::new()),
    };
    let (relay, code) = split(link, SCHEME)?;
    (shared.len() <= networks::MAX).then_some((relay, code, shared))
}

/// A link with networks needs the consent of a person, given for exactly this link.
pub fn may_join(shared: &[String], agreed_link: &str, link: &str) -> bool {
    shared.is_empty() || agreed_link == link.trim()
}

/// The same for the invite that `reco-relay invite` prints for a new host.
pub fn parse_invite(link: &str) -> Option<(&str, &str)> {
    split(link, INVITE_SCHEME)
}

fn split<'a>(link: &'a str, scheme: &str) -> Option<(&'a str, &'a str)> {
    let rest = link.trim().strip_prefix(scheme)?;
    let (relay, code) = rest.split_once('/')?;
    (is_relay(relay) && is_code(code)).then_some((relay, code))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_made_link_is_read_back() {
        for relay in ["192.0.2.1:51820", "relay.example.org:51820"] {
            let link = make(relay, "R8F2-K7QM-4TXR", &[]);
            assert_eq!(
                parse(&format!("  {link}\n")),
                Some((relay, "R8F2-K7QM-4TXR", Vec::new()))
            );
        }
    }

    #[test]
    fn a_link_carries_the_shared_networks() {
        let shared = vec!["192.168.1.50/32".to_string(), "192.168.2.0/24".to_string()];
        let link = make("192.0.2.1:51820", "R8F2-K7QM-4TXR", &shared);
        assert_eq!(parse(&link).map(|parts| parts.2), Some(shared));
        assert_eq!(parse(&format!("{link},8.8.8.8")), None);
    }

    #[test]
    fn ports_stay_on_the_host() {
        let shared = vec![
            "192.168.1.50/32:22".to_string(),
            "10.77.0.1/32:22".to_string(),
        ];
        let link = make("192.0.2.1:51820", "R8F2-K7QM-4TXR", &shared);
        assert!(link.ends_with("?net=192.168.1.50/32"));
    }

    #[test]
    fn networks_need_consent_for_this_link() {
        let shared = vec!["192.168.1.1/32".to_string()];
        let link = make("192.0.2.1:51820", "R8F2-K7QM-4TXR", &shared);
        assert!(may_join(
            &[],
            "",
            &make("192.0.2.1:51820", "R8F2-K7QM-4TXR", &[])
        ));
        assert!(!may_join(&shared, "", &link));
        assert!(may_join(&shared, &link, &format!(" {link}\n")));
        assert!(!may_join(&shared, &link, &format!("{link},10.0.0.1")));
    }

    #[test]
    fn invites_and_links_are_not_mixed_up() {
        let invite = "reco-join://relay.example.org:51820/R8F2-K7QM-4TXR";
        assert_eq!(
            parse_invite(invite),
            Some(("relay.example.org:51820", "R8F2-K7QM-4TXR"))
        );
        assert_eq!(parse(invite), None);
        assert_eq!(parse_invite("reco://192.0.2.1:51820/R8F2-K7QM-4TXR"), None);
    }

    #[test]
    fn what_is_wrong_is_said() {
        assert!(problem("reco-join://h:1/AAAA-BBBB-CCCC", false).contains("tab Host"));
        assert!(problem("https://x", true).contains("reco-join://"));
        assert!(problem("reco://192.0.2.1:51820", false).contains("code is missing"));
        assert!(problem("reco://192.0.2.1/AAAA-BBBB-CCCC", false).contains("port"));
        assert!(problem("reco://192.0.2.1:5/AAAA", false).contains("incomplete"));
    }

    #[test]
    fn anything_else_is_refused() {
        for text in [
            "",
            "R8F2-K7QM-4TXR",
            "http://192.0.2.1:51820/R8F2-K7QM-4TXR",
            "reco://--state:1/R8F2-K7QM-4TXR",
            "reco://a b:51820/R8F2-K7QM-4TXR",
            "reco://192.0.2.1/R8F2-K7QM-4TXR",
            "reco://192.0.2.1:0/R8F2-K7QM-4TXR",
            "reco://192.0.2.1:51820/--help",
            "reco://192.0.2.1:51820/R8F2-K7QM",
            "reco://192.0.2.1:51820/R8F2-K7QM-4TXR/x",
        ] {
            assert_eq!(parse(text), None, "{text}");
        }
    }
}
