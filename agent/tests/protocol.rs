use serde_json::json;
use std::io::{self, Write};
use sysboy_agent::protocol::{Control, Link, Rates, command, encode};

#[test]
fn wire_frame_keeps_unicode_and_fits_the_firmware() {
    let mut value = json!({"cpu": 15, "ram": 42, "gpu": null, "track": "Кино — 音楽"});
    let frame = encode(&value).unwrap();
    assert_eq!(frame.last(), Some(&b'\n'));
    assert_eq!(
        serde_json::from_slice::<serde_json::Value>(&frame).unwrap(),
        value
    );
    value["track"] = json!("音".repeat(1500));
    assert_eq!(
        encode(&value).unwrap_err().kind(),
        io::ErrorKind::InvalidData
    );
}

#[derive(Default)]
struct Short {
    bytes: Vec<u8>,
    stop_after: Option<usize>,
}
impl Write for Short {
    fn write(&mut self, data: &[u8]) -> io::Result<usize> {
        if self.stop_after.is_some_and(|stop| self.bytes.len() >= stop) {
            return Ok(0);
        }
        let n = data.len().min(7);
        self.bytes.extend_from_slice(&data[..n]);
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        Ok(())
    }
}

#[test]
fn interrupted_frame_resynchronizes_and_commands_keep_the_newest_value() {
    let mut link = Link::default();
    let mut state = Control::default();
    state.apply(command("brightness 40").unwrap());
    let old = state.take();
    let mut short = Short {
        stop_after: Some(7),
        ..Short::default()
    };
    assert!(link.send(&mut short, b"{\"brightness\":40}\n").is_err());
    state.apply(command("brightness 92").unwrap());
    state.restore(old);
    let pending = state.take();
    let mut frame = json!({"cpu": 10, "ram": 20});
    pending.insert(&mut frame);
    assert_eq!(frame["brightness"], 92);
    assert!(state.take().is_empty());
    let mut full = Short::default();
    link.send(&mut full, &encode(&frame).unwrap()).unwrap();
    assert!(full.bytes[..4096].iter().all(|&b| b == b' '));
    assert_eq!(full.bytes[4096], b'\n');
    assert_eq!(
        serde_json::from_slice::<serde_json::Value>(&full.bytes[4097..]).unwrap(),
        frame
    );
    let mut next = Short::default();
    link.send(&mut next, b"{}\n").unwrap();
    assert_eq!(next.bytes, b"{}\n");
}

#[test]
fn rates_drop_baselines_when_interface_changes_or_counters_reset() {
    let mut r = Rates::default();
    assert_eq!(r.observe("a", Some((0, 0)), 1.0), None);
    assert_eq!(
        r.observe("a", Some((2_000_000, 500_000)), 2.0),
        Some((2.0, 0.5))
    );
    assert_eq!(r.observe("b", Some((3_000_000, 900_000)), 3.0), None);
    assert_eq!(r.observe("b", Some((0, 0)), 4.0), None);
    assert_eq!(r.observe("b", None, 5.0), None);
    assert_eq!(r.observe("b", Some((8_000_000, 0)), 6.0), None);
}

#[test]
fn local_commands_are_validated_and_idle_state_can_be_cleared() {
    let mut state = Control::default();
    assert!(command("event invalid").is_err());
    assert!(command("brightness nope").is_err());
    state.apply(command("lock").unwrap());
    assert_eq!(state.idle_seconds(0), 300);
    state.apply(command("resume").unwrap());
    assert_eq!(state.idle_seconds(0), 0);
    let mut value = json!({});
    state.take().insert(&mut value);
    assert_eq!(value["event"], "wake");
}
