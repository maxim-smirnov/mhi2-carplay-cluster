//! Files shared with the HMI on units without the Smartphone Integrator's wireless part (the TT).
//!
//! `CP_HMI_LINK` names the directory; without it nothing here is used.
//! - `carplay_wireless_peer`: the phone the receiver is asked for, `bt:XX:...`.
//! - `carplay_manual_peer`: `<number> <key>` of the phone the user picked in the MMI's list. A new
//!   number is a new request.
//! - `carplay_cable.pid`: the `dio_manager` of a phone on the cable, see `dio-wrapper.sh`.

use crate::recovery;
use std::path::PathBuf;
use std::time::Duration;

pub struct HmiLink {
    peer: PathBuf,
    manual: PathBuf,
    cable: PathBuf,
    manual_seen: Option<u32>,
    cable_seen: bool,
    releases: u32,
    /// How long a START waits for a receiver that is not there.
    pub restart_wait: Duration,
}

impl HmiLink {
    pub fn from_env() -> Option<Self> {
        let dir = std::env::var_os("CP_HMI_LINK").filter(|v| !v.is_empty())?;
        Some(Self::new(PathBuf::from(dir)))
    }

    pub fn new(dir: PathBuf) -> Self {
        let mut link = Self {
            peer: dir.join("carplay_wireless_peer"),
            manual: dir.join("carplay_manual_peer"),
            cable: dir.join("carplay_cable.pid"),
            manual_seen: None,
            cable_seen: false,
            releases: 0,
            restart_wait: Duration::from_secs(12),
        };
        let _ = std::fs::remove_file(&link.peer);
        // Whatever was picked before this start is over.
        link.manual_seen = link.manual_number();
        link.cable_seen = link.wired_active();
        link
    }

    /// The last phone stays: the HMI reads it only while the receiver is wanted.
    pub fn set_peer(&self, key: &str) {
        let _ = std::fs::write(&self.peer, format!("{key}\n"));
    }

    fn manual_number(&self) -> Option<u32> {
        let text = std::fs::read_to_string(&self.manual).ok()?;
        let number = text.split_whitespace().next()?.parse().ok()?;
        recovery::read_manual_connect_peer(&self.manual, number).map(|_| number)
    }

    pub fn take_manual_connect(&mut self) -> Option<u32> {
        let number = self.manual_number()?;
        (self.manual_seen.replace(number) != Some(number)).then_some(number)
    }

    pub fn wired_active(&self) -> bool {
        std::fs::read_to_string(&self.cable)
            .ok()
            .and_then(|text| text.trim().parse::<i32>().ok())
            .is_some_and(|pid| pid > 0 && process_exists(pid))
    }

    pub fn take_wired_release(&mut self) -> Option<u32> {
        let active = self.wired_active();
        if !std::mem::replace(&mut self.cable_seen, active) || active {
            return None;
        }
        self.releases = self.releases.wrapping_add(1);
        Some(self.releases)
    }
}

#[cfg(unix)]
fn process_exists(pid: i32) -> bool {
    unsafe extern "C" {
        fn kill(pid: i32, signal: i32) -> i32;
    }
    unsafe { kill(pid, 0) == 0 }
}

#[cfg(not(unix))]
fn process_exists(_: i32) -> bool {
    false
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn peer_manual_pick_and_cable() {
        let dir = std::env::temp_dir().join(format!("hmi-link-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let manual = dir.join("carplay_manual_peer");
        let cable = dir.join("carplay_cable.pid");
        std::fs::write(&manual, "7 bt:01:02:03:04:05:06\n").unwrap();
        let mut link = HmiLink::new(dir.clone());
        assert_eq!(link.take_manual_connect(), None, "picked before the start");
        std::fs::write(&manual, "8 bt:01:02").unwrap();
        assert_eq!(link.take_manual_connect(), None, "half written");
        std::fs::write(&manual, "8 bt:01:02:03:04:05:06\n").unwrap();
        assert_eq!(link.take_manual_connect(), Some(8));
        assert_eq!(link.take_manual_connect(), None);

        assert!(!link.wired_active());
        assert_eq!(link.take_wired_release(), None);
        std::fs::write(&cable, format!("{}\n", std::process::id())).unwrap();
        assert!(link.wired_active());
        assert_eq!(link.take_wired_release(), None);
        std::fs::write(&cable, "0\n").unwrap();
        assert_eq!(link.take_wired_release(), Some(1));
        assert_eq!(link.take_wired_release(), None);

        link.set_peer("bt:01:02:03:04:05:06");
        let peer = dir.join("carplay_wireless_peer");
        assert_eq!(std::fs::read_to_string(&peer).unwrap(), "bt:01:02:03:04:05:06\n");
        HmiLink::new(dir.clone());
        assert!(!peer.exists());
        std::fs::remove_dir_all(dir).unwrap();
    }
}
