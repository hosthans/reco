/// Bytes the network device has received and sent.
#[cfg(windows)]
pub fn traffic(_device: &str) -> Option<(u64, u64)> {
    None
}

#[cfg(not(any(target_os = "macos", windows)))]
pub fn traffic(device: &str) -> Option<(u64, u64)> {
    let read = |name: &str| {
        let path = format!("/sys/class/net/{device}/statistics/{name}");
        std::fs::read_to_string(path).ok()?.trim().parse().ok()
    };
    Some((read("rx_bytes")?, read("tx_bytes")?))
}

#[cfg(target_os = "macos")]
pub fn traffic(device: &str) -> Option<(u64, u64)> {
    let name = std::ffi::CString::new(device).ok()?;
    let index = libc::c_int::try_from(unsafe { libc::if_nametoindex(name.as_ptr()) }).ok()?;
    if index == 0 {
        return None;
    }
    let mut mib = [
        libc::CTL_NET,
        libc::PF_ROUTE,
        0,
        0,
        libc::NET_RT_IFLIST2,
        index,
    ];
    let mut buffer = [0u8; 2048];
    let mut len = buffer.len();
    let result = unsafe {
        libc::sysctl(
            mib.as_mut_ptr(),
            6,
            buffer.as_mut_ptr().cast(),
            &mut len,
            std::ptr::null_mut(),
            0,
        )
    };
    if result != 0 || len < size_of::<libc::if_msghdr2>() {
        return None;
    }
    let message = unsafe { std::ptr::read_unaligned(buffer.as_ptr().cast::<libc::if_msghdr2>()) };
    if i32::from(message.ifm_type) != libc::RTM_IFINFO2 {
        return None;
    }
    let data = message.ifm_data;
    let counted = (data.ifi_ibytes, data.ifi_obytes);
    Some(if device.starts_with("utun") {
        tunnel_bytes(counted, (data.ifi_ipackets, data.ifi_opackets))
    } else {
        counted
    })
}

/// macOS counts a packet written into a utun twice, with and without its 4 byte header, and a
/// packet read from it once, with the header.
#[cfg(any(target_os = "macos", test))]
fn tunnel_bytes((received, sent): (u64, u64), packets: (u64, u64)) -> (u64, u64) {
    (
        received.saturating_sub(2 * packets.0) / 2,
        sent.saturating_sub(4 * packets.1),
    )
}

/// `reco-share` leaves this file next to the programs.
#[cfg(windows)]
pub fn forwarding_is_on() -> bool {
    std::env::current_exe().is_ok_and(|exe| exe.with_file_name("sharing").exists())
}

#[cfg(not(any(target_os = "macos", windows)))]
pub fn forwarding_is_on() -> bool {
    std::fs::read_to_string("/proc/sys/net/ipv4/ip_forward").is_ok_and(|value| value.trim() == "1")
}

#[cfg(target_os = "macos")]
pub fn forwarding_is_on() -> bool {
    let mut value: libc::c_int = 0;
    let mut len = size_of::<libc::c_int>();
    let result = unsafe {
        libc::sysctlbyname(
            c"net.inet.ip.forwarding".as_ptr(),
            (&raw mut value).cast(),
            &mut len,
            std::ptr::null_mut(),
            0,
        )
    };
    result == 0 && value == 1
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn headers_and_double_counts_are_removed() {
        assert_eq!(tunnel_bytes((5436, 2728), (10, 5)), (2708, 2708));
        assert_eq!(tunnel_bytes((0, 0), (0, 0)), (0, 0));
    }

    #[cfg(unix)]
    #[test]
    fn only_existing_devices_have_traffic() {
        let loopback = if cfg!(target_os = "macos") {
            "lo0"
        } else {
            "lo"
        };
        assert!(traffic(loopback).is_some());
        assert_eq!(traffic("reco-none"), None);
    }
}
