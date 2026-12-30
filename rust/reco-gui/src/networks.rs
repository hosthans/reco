//! Devices and networks behind the host that the client may reach, `reco` stores them encrypted.

use std::net::Ipv4Addr;

pub const MAX: usize = 8;

/// The tunnel itself lives here, nothing behind the host can.
const TUNNEL: (u32, u8) = (u32::from_be_bytes([10, 77, 0, 0]), 24);

fn mask(prefix: u8) -> u32 {
    u32::MAX << (32 - u32::from(prefix))
}

fn split(entry: &str) -> Option<(u32, u8)> {
    let (address, prefix) = entry.split_once('/')?;
    let address: Ipv4Addr = address.parse().ok()?;
    Some((u32::from(address), prefix.parse().ok()?))
}

fn contains(outer: (u32, u8), inner: (u32, u8)) -> bool {
    outer.1 <= inner.1 && inner.0 & mask(outer.1) == outer.0
}

/// The address as typed and the size, `default` if the text names none.
fn read(text: &str, default: u8) -> Result<(Ipv4Addr, u8), &'static str> {
    let text = text.trim();
    let (address, prefix) = match text.split_once('/') {
        Some((address, prefix)) => (address, prefix.parse().ok()),
        None => (text, Some(default)),
    };
    let address: Ipv4Addr = address
        .parse()
        .map_err(|_| "Four numbers from 0 to 255, for example 192.168.1.50")?;
    let prefix = prefix
        .filter(|prefix| (16..=32).contains(prefix))
        .ok_or("The size after / has to be between 16 and 32")?;
    let [first, second, ..] = address.octets();
    if !(address.is_private() || first == 100 && (64..128).contains(&second)) {
        return Err("Only private addresses: 10.x, 172.16 to 172.31, 192.168.x, 100.64 to 100.127");
    }
    let network = (u32::from(address) & mask(prefix), prefix);
    if contains(network, TUNNEL) || contains(TUNNEL, network) {
        return Err("10.77.0.x is used by the tunnel itself");
    }
    Ok((address, prefix))
}

fn entry(address: Ipv4Addr, prefix: u8) -> String {
    let network = Ipv4Addr::from(u32::from(address) & mask(prefix));
    format!("{network}/{prefix}")
}

/// `192.168.1.50` is one device, `192.168.1.0/24` a network. Returns `address/prefix` of a private
/// network, the same rules as `reco --route`.
pub fn parse(text: &str) -> Option<String> {
    read(text, 32)
        .ok()
        .map(|(address, prefix)| entry(address, prefix))
}

/// Like `parse` for what a person types: says what is wrong and catches likely mistakes.
pub fn check(text: &str, size: Option<u8>) -> Result<String, &'static str> {
    let (address, prefix) = read(text, size.unwrap_or(32))?;
    if prefix == 32 {
        match address.octets()[3] {
            0 => return Err("An address ending in 0 names a network, choose Whole network"),
            255 => return Err("An address ending in 255 reaches all devices, not one"),
            _ => {}
        }
    }
    Ok(entry(address, prefix))
}

/// The entry of `list` that already includes `new`.
pub fn covered_by<'a>(list: &'a [String], new: &str) -> Option<&'a String> {
    let new = split(new)?;
    list.iter()
        .find(|old| split(old).is_some_and(|old| contains(old, new)))
}

/// The entries of `list` that `new` makes needless.
pub fn replaced_by<'a>(list: &'a [String], new: &str) -> Vec<&'a String> {
    let Some(new) = split(new) else {
        return Vec::new();
    };
    list.iter()
        .filter(|old| split(old).is_some_and(|old| contains(new, old)))
        .collect()
}

/// What an entry stands for, in words.
pub fn describe(entry: &str) -> String {
    match split(entry) {
        Some((_, 32)) | None => "one device".to_string(),
        Some((first, prefix)) => format!(
            "{} to {}, {} addresses",
            Ipv4Addr::from(first),
            Ipv4Addr::from(first | !mask(prefix)),
            1u32 << (32 - u32::from(prefix))
        ),
    }
}

pub fn list(text: &str) -> Vec<String> {
    text.split([',', '\n'])
        .filter_map(parse)
        .take(MAX)
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn stored_lists_are_read() {
        assert_eq!(list("192.168.1.50/32,10.1.0.0/16").len(), 2);
        assert_eq!(list("192.168.1.50/32\n10.1.0.0/16").len(), 2);
        assert!(list("none").is_empty());
    }

    #[test]
    fn typed_mistakes_are_named() {
        assert_eq!(check("192.168.1.50", None).unwrap(), "192.168.1.50/32");
        assert_eq!(check("192.168.1.7", Some(24)).unwrap(), "192.168.1.0/24");
        assert_eq!(check("10.1.0.0/16", Some(24)).unwrap(), "10.1.0.0/16");
        for text in [
            "192.168.1",
            "192.168.1.256",
            "192.168.01.5",
            "192.168.1.0",
            "192.168.1.255",
            "192.168.1.0/",
            "192.168.1.0/15",
            "10.77.0.1",
            "10.77.0.0/16",
            "1.1.1.1",
        ] {
            assert!(check(text, None).is_err(), "{text}");
        }
    }

    #[test]
    fn entries_that_include_each_other_are_found() {
        let list = vec!["192.168.1.0/24".to_string(), "10.1.0.5/32".to_string()];
        assert_eq!(covered_by(&list, "192.168.1.9/32"), Some(&list[0]));
        assert_eq!(covered_by(&list, "192.168.2.9/32"), None);
        assert_eq!(replaced_by(&list, "10.1.0.0/16"), vec![&list[1]]);
        assert_eq!(describe("10.1.0.5/32"), "one device");
        assert_eq!(
            describe("192.168.1.0/24"),
            "192.168.1.0 to 192.168.1.255, 256 addresses"
        );
    }

    #[test]
    fn devices_and_private_networks_are_taken() {
        assert_eq!(parse(" 192.168.1.50 ").as_deref(), Some("192.168.1.50/32"));
        assert_eq!(parse("10.1.2.3/24").as_deref(), Some("10.1.2.0/24"));
        assert_eq!(parse("100.64.0.1").as_deref(), Some("100.64.0.1/32"));
        for text in [
            "",
            "8.8.8.8",
            "10.0.0.0/8",
            "192.168.1.0/33",
            "nas",
            "--help",
        ] {
            assert_eq!(parse(text), None, "{text}");
        }
    }
}
