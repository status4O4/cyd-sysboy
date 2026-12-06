use serde_json::{Value, json};
use std::io::{self, Write};

pub const BAUD: u32 = 115_200;
const MAX_PAYLOAD: usize = 4095;
const RESYNC: [u8; MAX_PAYLOAD + 1] = [b' '; MAX_PAYLOAD + 1];

pub fn encode(frame: &Value) -> io::Result<Vec<u8>> {
    let mut bytes = serde_json::to_vec(frame).map_err(io::Error::other)?;
    if bytes.len() > MAX_PAYLOAD {
        return Err(io::Error::new(
            io::ErrorKind::InvalidData,
            "firmware frame exceeds 4095 bytes",
        ));
    }
    bytes.push(b'\n');
    Ok(bytes)
}

#[derive(Default)]
pub struct Link {
    incomplete: bool,
}
impl Link {
    pub fn send(&mut self, port: &mut impl Write, frame: &[u8]) -> io::Result<()> {
        if self.incomplete {
            port.write_all(&RESYNC)?;
            port.write_all(b"\n")?;
        }
        self.incomplete = true;
        port.write_all(frame)?;
        self.incomplete = false;
        Ok(())
    }
}

const EVENTS: &[&str] = &[
    "build-success",
    "build-failed",
    "coffee",
    "sleep",
    "touch",
    "wake",
];
#[derive(Clone, Copy)]
pub enum Command {
    Idle,
    Lock,
    Resume,
    Brightness(u8),
    Event(&'static str),
}

pub fn command(text: &str) -> Result<Command, &'static str> {
    let text = text.trim();
    match text {
        "idle" => Ok(Command::Idle),
        "lock" => Ok(Command::Lock),
        "resume" => Ok(Command::Resume),
        _ => {
            if let Some(value) = text.strip_prefix("brightness ") {
                return value
                    .trim()
                    .parse::<i32>()
                    .map(|v| Command::Brightness(v.clamp(10, 100) as u8))
                    .map_err(|_| "brightness requires an integer in 10..100");
            }
            let event = text
                .strip_prefix("event ")
                .or_else(|| text.strip_prefix("state "))
                .unwrap_or(text);
            if event == "resume" || event == "wake" {
                return Ok(Command::Resume);
            }
            EVENTS
                .iter()
                .copied()
                .find(|name| *name == event)
                .map(Command::Event)
                .ok_or("unknown SYSBOY command")
        }
    }
}

#[derive(Default)]
pub struct Pending {
    event: Option<&'static str>,
    brightness: Option<u8>,
}
impl Pending {
    pub fn insert(&self, frame: &mut Value) {
        if let Some(event) = self.event {
            frame["event"] = json!(event);
        }
        if let Some(value) = self.brightness {
            frame["brightness"] = json!(value);
        }
    }
    pub fn is_empty(&self) -> bool {
        self.event.is_none() && self.brightness.is_none()
    }
}
#[derive(Default)]
pub struct Control {
    pending: Pending,
    manual_idle: bool,
}
impl Control {
    pub fn apply(&mut self, command: Command) {
        match command {
            Command::Idle | Command::Lock => self.manual_idle = true,
            Command::Resume => {
                self.manual_idle = false;
                self.pending.event = Some("wake");
            }
            Command::Brightness(v) => self.pending.brightness = Some(v),
            Command::Event(event) => self.pending.event = Some(event),
        }
    }
    pub fn idle_seconds(&self, native: u32) -> u32 {
        if self.manual_idle {
            native.max(300)
        } else {
            native
        }
    }
    pub fn take(&mut self) -> Pending {
        std::mem::take(&mut self.pending)
    }
    pub fn restore(&mut self, old: Pending) {
        self.pending.event = self.pending.event.or(old.event);
        self.pending.brightness = self.pending.brightness.or(old.brightness);
    }
}

#[derive(Default)]
pub struct Rates {
    previous: Option<(String, (u64, u64), f64)>,
}
impl Rates {
    pub fn observe(
        &mut self,
        name: &str,
        counts: Option<(u64, u64)>,
        now: f64,
    ) -> Option<(f64, f64)> {
        let old = self.previous.take();
        let current = counts?;
        self.previous = Some((name.into(), current, now));
        let (key, prev, then) = old?;
        if key != name || now <= then {
            return None;
        }
        let scale = (now - then) * 1_000_000.0;
        Some((
            current.0.checked_sub(prev.0)? as f64 / scale,
            current.1.checked_sub(prev.1)? as f64 / scale,
        ))
    }
}
