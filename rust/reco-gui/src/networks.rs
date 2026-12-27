//! Devices and networks behind the host that the client may reach, kept in a small file.

use std::{fs, io, net::Ipv4Addr, path::Path};

pub const MAX: usize = 8;

/// `192.168.1.50` is one device, `192.168.1.0/24` a network. Returns `address/prefix` of a private
/// network, the same rules as `reco --route`.
pub fn parse(text: &str) -> Option<String> {
    let text = text.trim();
    let (address, prefix) = text.split_once('/').unwrap_or((text, "32"));
    let address: Ipv4Addr = address.parse().ok()?;
    let prefix: u8 = prefix.parse().ok()?;
    let [first, second, ..] = address.octets();
    let shared = first == 100 && (64..128).contains(&second);
    if !(16..=32).contains(&prefix) || !(address.is_private() || shared) {
        return None;
    }
    let mask = u32::MAX << (32 - u32::from(prefix));
    Some(format!(
        "{}/{prefix}",
        Ipv4Addr::from(u32::from(address) & mask)
    ))
}

pub fn load(path: &Path) -> Vec<String> {
    let content = fs::read_to_string(path).unwrap_or_default();
    content.lines().filter_map(parse).take(MAX).collect()
}

pub fn save(path: &Path, networks: &[String]) -> io::Result<()> {
    if let Some(dir) = path.parent() {
        fs::create_dir_all(dir)?;
    }
    fs::write(path, networks.join("\n"))
}

#[cfg(test)]
mod tests {
    use super::*;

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
