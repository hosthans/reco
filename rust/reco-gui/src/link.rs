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
    if !shared.is_empty() {
        link.push_str("?net=");
        link.push_str(&shared.join(","));
    }
    link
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
