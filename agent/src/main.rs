mod extras;
mod ipc;
mod telemetry;

use serde_json::json;
use std::{
    io::{self, Write},
    sync::{Arc, Mutex},
    thread,
    time::{Duration, Instant},
};
use sysboy_agent::protocol::{BAUD, Control, Link, encode};

const HELP: &str = "Usage: sysboy-agent [PORT|auto] [--gpu INDEX] [--iface NAME] [--no-gpu] [--no-media]\n       sysboy-agent --once [--iface NAME] [--no-gpu]\n       sysboy-agent ports\n       sysboy-agent ctl <idle|lock|resume|brightness N|event NAME>\n\nExamples: sysboy-agent COM3\n          sysboy-agent /dev/ttyUSB0\n          sysboy-agent ctl event coffee";

#[derive(Default)]
struct Options {
    port: Option<String>,
    iface: Option<String>,
    gpu: u32,
    no_gpu: bool,
    no_media: bool,
    once: bool,
}

fn parse(args: Vec<String>) -> io::Result<Options> {
    let mut options = Options::default();
    let mut args = args.into_iter();
    let invalid = |e| io::Error::new(io::ErrorKind::InvalidInput, e);
    while let Some(arg) = args.next() {
        match arg.as_str() {
            "--gpu" => {
                options.gpu = args
                    .next()
                    .and_then(|s| s.parse().ok())
                    .ok_or_else(|| invalid("--gpu requires an unsigned index"))?
            }
            "--iface" => {
                options.iface = Some(
                    args.next()
                        .ok_or_else(|| invalid("--iface requires a name"))?,
                )
            }
            "--no-gpu" => options.no_gpu = true,
            "--no-media" => options.no_media = true,
            "--once" => options.once = true,
            arg if !arg.starts_with('-') && options.port.is_none() => {
                options.port = Some(arg.into())
            }
            _ => {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidInput,
                    format!("unknown argument: {arg}"),
                ));
            }
        }
    }
    Ok(options)
}

fn ports() -> io::Result<Vec<String>> {
    #[cfg(target_os = "linux")]
    {
        let mut aliases: Vec<_> = std::fs::read_dir("/dev/serial/by-id")
            .ok()
            .into_iter()
            .flatten()
            .flatten()
            .filter(|entry| entry.path().exists())
            .map(|e| e.path().to_string_lossy().into_owned())
            .collect();
        if !aliases.is_empty() {
            aliases.sort();
            return Ok(aliases);
        }
    }
    let mut names: Vec<_> = serialport::available_ports()?
        .into_iter()
        .filter(|p| {
            #[cfg(target_os = "linux")]
            {
                matches!(p.port_type, serialport::SerialPortType::UsbPort(_))
                    || p.port_name.starts_with("/dev/ttyUSB")
                    || p.port_name.starts_with("/dev/ttyACM")
            }
            #[cfg(windows)]
            {
                !matches!(p.port_type, serialport::SerialPortType::BluetoothPort)
            }
        })
        .map(|p| p.port_name)
        .collect();
    names.sort();
    names.dedup();
    Ok(names)
}

fn open(port: Option<&str>) -> io::Result<Box<dyn serialport::SerialPort>> {
    let name = match port {
        Some(name) if name != "auto" => name.to_owned(),
        _ => match ports()?.as_slice() {
            [entry] => entry.clone(),
            [] => {
                return Err(io::Error::new(
                    io::ErrorKind::NotFound,
                    "no serial port found; specify one explicitly",
                ));
            }
            _ => {
                return Err(io::Error::other(
                    "several serial ports found; use `sysboy-agent ports` and choose one",
                ));
            }
        },
    };
    let port = serialport::new(&name, BAUD)
        .timeout(Duration::from_secs(1))
        .open()?;
    eprintln!("Connected: {name} at {BAUD} baud");
    Ok(port)
}

fn run(args: Vec<String>) -> io::Result<()> {
    match args.first().map(String::as_str) {
        Some("-h" | "--help" | "help") => {
            println!("{HELP}");
            return Ok(());
        }
        Some("-V" | "--version") => {
            println!("sysboy-agent {}", env!("CARGO_PKG_VERSION"));
            return Ok(());
        }
        Some("ports") if args.len() == 1 => {
            for p in ports()? {
                println!("{p}");
            }
            return Ok(());
        }
        Some("ctl") => {
            ipc::send(&args[1..].join(" "))?;
            println!("Queued by agent (not acknowledged by the device)");
            return Ok(());
        }
        _ => {}
    }
    let options = parse(args)?;
    let mut collector = telemetry::Collector::new(options.iface)?;
    let mut gpu = extras::Gpu::default();
    let period = Duration::from_secs(1);
    if options.once {
        collector.sample("", gpu);
        thread::sleep(period);
        if !options.no_gpu {
            gpu = extras::nvidia(options.gpu);
        }
        let mut frame = collector.sample("", gpu);
        frame["idle_sec"] = json!(extras::native_idle());
        return io::stdout().lock().write_all(&encode(&frame)?);
    }
    let control = Arc::new(Mutex::new(Control::default()));
    ipc::start(control.clone())?;
    #[cfg(target_os = "linux")]
    ipc::hyprland_resume(control.clone());
    let gpu_samples = if options.no_gpu {
        None
    } else {
        match extras::start_gpu(options.gpu) {
            Ok(samples) => Some(samples),
            Err(error) => {
                eprintln!("SYSBOY: GPU polling unavailable: {error}");
                None
            }
        }
    };
    let title = Arc::new(Mutex::new(String::new()));
    if !options.no_media {
        let title = title.clone();
        thread::spawn(move || extras::media_loop(|value| *title.lock().unwrap() = value));
    }
    // Prime CPU and I/O deltas before sending the first frame.
    collector.sample("", gpu);
    let mut serial = None;
    let mut link = Link::default();
    let mut last_error = String::new();
    loop {
        let tick = Instant::now();
        if serial.is_none() {
            match open(options.port.as_deref()) {
                Ok(port) => {
                    serial = Some(port);
                    thread::sleep(Duration::from_secs(2));
                }
                Err(error) => {
                    report(&mut last_error, &error);
                    thread::sleep(period);
                    continue;
                }
            }
        }
        if let Some(sample) = gpu_samples
            .as_ref()
            .and_then(|samples| samples.try_lock().ok())
        {
            gpu = *sample;
        }
        let track = title.lock().unwrap().clone();
        let mut frame = collector.sample(&track, gpu);
        let native_idle = extras::native_idle();
        let (idle, pending) = {
            let mut ctl = control.lock().unwrap();
            (ctl.idle_seconds(native_idle), ctl.take())
        };
        frame["idle_sec"] = json!(idle);
        pending.insert(&mut frame);
        match encode(&frame).and_then(|bytes| link.send(serial.as_mut().unwrap(), &bytes)) {
            Ok(()) => last_error.clear(),
            Err(error) => {
                control.lock().unwrap().restore(pending);
                report(&mut last_error, &error);
                if error.kind() != io::ErrorKind::InvalidData {
                    serial = None;
                }
            }
        }
        thread::sleep(period.saturating_sub(tick.elapsed()));
    }
}

fn report(last: &mut String, error: &io::Error) {
    let text = error.to_string();
    if *last != text {
        eprintln!("SYSBOY: {text}");
        *last = text;
    }
}

fn main() -> std::process::ExitCode {
    match run(std::env::args().skip(1).collect()) {
        Ok(()) => std::process::ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("SYSBOY: {error}");
            std::process::ExitCode::FAILURE
        }
    }
}
