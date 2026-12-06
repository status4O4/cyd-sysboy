use std::{
    io,
    process::{Command, Stdio},
    sync::{Arc, Mutex},
    thread,
    time::{Duration, Instant},
};

#[derive(Clone, Copy, Default)]
pub struct Gpu {
    pub util: Option<f32>,
    pub temp: Option<f32>,
    pub vram: Option<f32>,
    pub mhz: Option<f32>,
    pub watts: Option<f32>,
    pub fan: Option<f32>,
}

fn short_output(program: &str, args: &[&str]) -> Option<String> {
    let mut command = Command::new(program);
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    let mut child = command
        .args(args)
        .stdin(Stdio::null())
        .stderr(Stdio::null())
        .stdout(Stdio::piped())
        .spawn()
        .ok()?;
    let start = Instant::now();
    loop {
        match child.try_wait() {
            Ok(Some(status)) if status.success() => {
                let output = child.wait_with_output().ok()?;
                return Some(String::from_utf8_lossy(&output.stdout).into_owned());
            }
            Ok(Some(_)) => return None,
            Ok(None) if start.elapsed() < Duration::from_millis(800) => {
                std::thread::sleep(Duration::from_millis(20))
            }
            _ => {
                let _ = child.kill();
                let _ = child.wait();
                return None;
            }
        }
    }
}

pub fn nvidia(index: u32) -> Gpu {
    let index = index.to_string();
    let output = short_output(
        "nvidia-smi",
        &[
            "-i",
            &index,
            "--query-gpu=utilization.gpu,temperature.gpu,memory.used,memory.total,clocks.current.graphics,power.draw,fan.speed",
            "--format=csv,noheader,nounits",
        ],
    );
    output.as_deref().map(parse_gpu).unwrap_or_default()
}

pub fn start_gpu(index: u32) -> io::Result<Arc<Mutex<Gpu>>> {
    let latest = Arc::new(Mutex::new(Gpu::default()));
    let worker = Arc::clone(&latest);
    thread::Builder::new()
        .name("sysboy-gpu".into())
        .spawn(move || {
            loop {
                let sample = nvidia(index);
                *worker.lock().unwrap() = sample;
                thread::sleep(Duration::from_secs(3));
            }
        })?;
    Ok(latest)
}

fn parse_gpu(text: &str) -> Gpu {
    let mut fields = text.lines().next().unwrap_or_default().split(',').map(|s| {
        s.trim()
            .parse::<f32>()
            .ok()
            .filter(|v| v.is_finite() && *v >= 0.0)
    });
    let mut next = || fields.next().flatten();
    let util = next().filter(|v| *v <= 100.0);
    let temp = next().filter(|v| *v <= 150.0);
    let vram = next()
        .zip(next())
        .filter(|(_, capacity)| *capacity > 0.0)
        .map(|(used, capacity)| (100.0 * used / capacity).clamp(0.0, 100.0));
    Gpu {
        util,
        temp,
        vram,
        mhz: next(),
        watts: next(),
        fan: next().filter(|v| *v <= 100.0),
    }
}

#[cfg(target_os = "linux")]
pub fn media_loop(mut publish: impl FnMut(String)) {
    loop {
        let title = short_output("playerctl", &["status"])
            .filter(|status| status.trim() == "Playing")
            .and_then(|_| {
                short_output(
                    "playerctl",
                    &["metadata", "--format", "{{artist}} - {{title}}"],
                )
            })
            .unwrap_or_default();
        publish(title.trim().chars().take(128).collect());
        std::thread::sleep(Duration::from_secs(3));
    }
}

#[cfg(windows)]
pub fn media_loop(mut publish: impl FnMut(String)) {
    use windows::Media::Control::{
        GlobalSystemMediaTransportControlsSessionManager as Manager,
        GlobalSystemMediaTransportControlsSessionPlaybackStatus as Status,
    };
    use windows::Win32::System::WinRT::{RO_INIT_MULTITHREADED, RoInitialize};
    // This dedicated worker keeps a WinRT apartment for its lifetime.
    if unsafe { RoInitialize(RO_INIT_MULTITHREADED) }.is_err() {
        return;
    }
    let mut manager = None;
    loop {
        if manager.is_none() {
            manager = Manager::RequestAsync().and_then(|op| op.join()).ok();
        }
        let title = manager
            .as_ref()
            .and_then(|m| {
                let session = m.GetCurrentSession().ok()?;
                if session.GetPlaybackInfo().ok()?.PlaybackStatus().ok()? != Status::Playing {
                    return None;
                }
                let data = session.TryGetMediaPropertiesAsync().ok()?.join().ok()?;
                let title = data.Title().ok()?.to_string_lossy();
                let artist = data.Artist().ok()?.to_string_lossy();
                if title.trim().is_empty() {
                    return None;
                }
                Some(if artist.trim().is_empty() {
                    title
                } else {
                    format!("{artist} - {title}")
                })
            })
            .unwrap_or_default();
        publish(title.trim().chars().take(128).collect());
        std::thread::sleep(Duration::from_secs(3));
    }
}

#[cfg(windows)]
pub fn native_idle() -> u32 {
    use windows::Win32::{
        System::SystemInformation::GetTickCount,
        UI::Input::KeyboardAndMouse::{GetLastInputInfo, LASTINPUTINFO},
    };
    let mut info = LASTINPUTINFO {
        cbSize: std::mem::size_of::<LASTINPUTINFO>() as u32,
        dwTime: 0,
    };
    // LASTINPUTINFO belongs to the current desktop session; the counter wraps after ~49 days.
    if unsafe { GetLastInputInfo(&mut info) }.as_bool() {
        unsafe { GetTickCount() }.wrapping_sub(info.dwTime) / 1000
    } else {
        0
    }
}
#[cfg(target_os = "linux")]
pub fn native_idle() -> u32 {
    0
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn nvidia_fields_fail_independently() {
        let gpu = parse_gpu("[N/A], 67, 1024, 4096, 1400, 36.2, [N/A]\n");
        assert_eq!(
            (gpu.util, gpu.temp, gpu.vram, gpu.mhz, gpu.fan),
            (None, Some(67.0), Some(25.0), Some(1400.0), None)
        );
        assert!(parse_gpu("NaN, 999, 2, 0").vram.is_none());
    }
}
