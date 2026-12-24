//! Lightweight monotonic timestamp prefixing for `wireless-daemon` stderr logs.
//!
//! Formats every line as `[+SSSS.mmm] <message>` (seconds + milliseconds since
//! daemon start) with zero external dependencies and no wall-clock jump issues
//! on QNX cold boot (where RTC starts at `1970-01-01 00:00:00`).

use std::sync::OnceLock;
use std::time::Instant;

static START: OnceLock<Instant> = OnceLock::new();

pub fn init() {
    let _ = START.get_or_init(Instant::now);
}

pub fn elapsed_ms() -> u64 {
    START.get_or_init(Instant::now).elapsed().as_millis() as u64
}

pub fn format_timestamp(ms: u64) -> String {
    format!("[+{:04}.{:03}]", ms / 1000, ms % 1000)
}

#[macro_export]
macro_rules! wlog {
    ($($arg:tt)*) => {{
        let elapsed = $crate::log::elapsed_ms();
        $crate::log::write_line(
            &mut std::io::stderr(),
            &format!(
                "[+{:04}.{:03}] {}\n",
                elapsed / 1000,
                elapsed % 1000,
                format_args!($($arg)*)
            ),
        );
    }};
}

/// Writes a line in one piece. `eprintln!` ends the daemon when the log cannot take the whole line;
/// a lost line is better than a lost session.
pub fn write_line(out: &mut impl std::io::Write, line: &str) {
    let _ = out.write_all(line.as_bytes());
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn formats_zero_padded_monotonic_timestamps() {
        assert_eq!(format_timestamp(0), "[+0000.000]");
        assert_eq!(format_timestamp(42), "[+0000.042]");
        assert_eq!(format_timestamp(28_071), "[+0028.071]");
        assert_eq!(format_timestamp(12_345_678), "[+12345.678]");
    }

    #[test]
    fn a_full_log_does_not_end_the_daemon() {
        struct Full;
        impl std::io::Write for Full {
            fn write(&mut self, _: &[u8]) -> std::io::Result<usize> {
                Ok(0)
            }
            fn flush(&mut self) -> std::io::Result<()> {
                Ok(())
            }
        }
        write_line(&mut Full, "line\n");
        let mut out = Vec::new();
        write_line(&mut out, "line\n");
        assert_eq!(out, b"line\n");
    }
}
