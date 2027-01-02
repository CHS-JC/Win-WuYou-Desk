//! Which of the PC's addresses a phone in the same Wi-Fi can reach.
use std::net::{IpAddr, Ipv4Addr, TcpListener, UdpSocket};

const PORT: u16 = 47_811; // always the same if it is free, so the page a phone has open finds its way back

pub fn listen(ip: Ipv4Addr) -> Option<TcpListener> { (PORT..PORT + 10).find_map(|p| TcpListener::bind((ip, p)).ok()) }

/// The address of the adapter that leads to the router.
pub fn address() -> Option<Ipv4Addr> {
    if let Some(a) = std::env::var("WUYOU_LINK_ADDRESS").ok().and_then(|a| a.parse().ok()) { return Some(a); } // tests
    adapters().or_else(|| {
        // sends nothing: it only asks which address would be used
        let s = UdpSocket::bind("0.0.0.0:0").ok()?;
        s.connect("192.0.2.1:9").ok()?;
        match s.local_addr().ok()?.ip() { IpAddr::V4(a) if private(a) => Some(a), _ => None }
    })
}

/// A home's or office's own network. A public address is never served on.
pub fn private(a: Ipv4Addr) -> bool { a.is_private() || (a.octets()[0] == 100 && a.octets()[1] & 0xC0 == 64) }

/// A VPN's or a virtual machine's adapter calls itself Ethernet, too.
#[cfg_attr(not(windows), allow(dead_code))]
fn is_virtual(description: &str) -> bool {
    let d = description.to_lowercase();
    ["virtual", "vmware", "hyper-v", "vethernet", "vpn", "tap-", "wintun", "wireguard", "tailscale", "zerotier", "loopback", "bluetooth"].iter().any(|v| d.contains(v))
}

#[cfg(not(windows))]
fn adapters() -> Option<Ipv4Addr> { None }

#[cfg(windows)]
fn adapters() -> Option<Ipv4Addr> {
    use windows_sys::Win32::{NetworkManagement::{IpHelper::*, Ndis::IfOperStatusUp}, Networking::WinSock::{AF_INET, SOCKADDR_IN}};
    const ETHERNET: u32 = 6;
    const WIFI: u32 = 71;
    let mut size = 32 << 10;
    let mut buffer: Vec<u64> = Vec::new();
    unsafe {
        let mut r = 111;
        for _ in 0..4 {
            buffer.resize(size as usize / 8 + 1, 0);
            r = GetAdaptersAddresses(AF_INET as u32, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, std::ptr::null(),
                                     buffer.as_mut_ptr().cast(), &mut size);
            if r != 111 { break; } // ERROR_BUFFER_OVERFLOW: once more with what it needs
        }
        if r != 0 { return None; }
        let (mut best, mut at) = (None, buffer.as_ptr().cast::<IP_ADAPTER_ADDRESSES_LH>());
        while let Some(a) = at.as_ref() {
            at = a.Next;
            if a.OperStatus != IfOperStatusUp || !matches!(a.IfType, ETHERNET | WIFI) { continue; }
            let text = |p: *const u16| if p.is_null() { String::new() } else { String::from_utf16_lossy(std::slice::from_raw_parts(p, (0..512).take_while(|i| *p.add(*i) != 0).count())) };
            let made_up = is_virtual(&text(a.Description)) || is_virtual(&text(a.FriendlyName));
            let rank = (made_up, a.FirstGatewayAddress.is_null(), a.Ipv4Metric);
            let mut u = a.FirstUnicastAddress;
            while let Some(unicast) = u.as_ref() {
                u = unicast.Next;
                let sa = unicast.Address.lpSockaddr.cast::<SOCKADDR_IN>();
                if sa.is_null() || (*sa).sin_family != AF_INET { continue; }
                let ip = Ipv4Addr::from((*sa).sin_addr.S_un.S_addr.to_ne_bytes());
                if private(ip) && best.as_ref().is_none_or(|(r, _)| rank < *r) { best = Some((rank, ip)); }
            }
        }
        best.map(|b| b.1)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_networks_of_ones_own() {
        for a in ["192.168.1.5", "10.0.0.2", "172.16.3.4", "100.64.1.1"] { assert!(private(a.parse().unwrap()), "{a}"); }
        for a in ["8.8.8.8", "169.254.3.4", "127.0.0.1", "172.32.0.1", "100.128.0.1"] { assert!(!private(a.parse().unwrap()), "{a}"); }
        assert!(is_virtual("Hyper-V Virtual Ethernet Adapter") && is_virtual("TAP-Windows Adapter V9") && !is_virtual("Intel(R) Wi-Fi 6E AX211 160MHz"));
    }
}
