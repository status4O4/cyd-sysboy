use interprocess::local_socket::{ListenerOptions, Name, Stream, prelude::*};
use std::{
    io::{self, Read, Write},
    sync::{Arc, Mutex},
    time::{Duration, Instant},
};
use sysboy_agent::protocol::{Command, Control, command};

#[cfg(unix)]
fn socket_dir() -> io::Result<std::path::PathBuf> {
    use std::{
        fs,
        os::unix::fs::{DirBuilderExt, PermissionsExt},
        path::PathBuf,
    };
    let base = std::env::var_os("XDG_RUNTIME_DIR")
        .filter(|p| !p.is_empty())
        .or_else(|| std::env::var_os("HOME"))
        .map(PathBuf::from)
        .ok_or_else(|| io::Error::other("XDG_RUNTIME_DIR or HOME must be available"))?;
    if !base.is_absolute() {
        return Err(io::Error::new(
            io::ErrorKind::InvalidInput,
            "XDG_RUNTIME_DIR or HOME must be an absolute path",
        ));
    }
    let path = base.join(".sysboy-agent");
    match fs::DirBuilder::new().mode(0o700).create(&path) {
        Ok(()) => {}
        Err(e) if e.kind() == io::ErrorKind::AlreadyExists => {}
        Err(e) => return Err(e),
    }
    let meta = fs::symlink_metadata(&path)?;
    if !meta.is_dir() || meta.permissions().mode() & 0o077 != 0 {
        return Err(io::Error::new(
            io::ErrorKind::PermissionDenied,
            "SYSBOY socket directory must be private",
        ));
    }
    Ok(path)
}

#[cfg(unix)]
fn control_socket_exists(path: &std::path::Path) -> io::Result<bool> {
    use std::{fs, os::unix::fs::FileTypeExt};
    match fs::symlink_metadata(path) {
        Ok(meta) if meta.file_type().is_socket() => Ok(true),
        Ok(_) => Err(io::Error::new(
            io::ErrorKind::AlreadyExists,
            "SYSBOY control path is not a socket",
        )),
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(false),
        Err(e) => Err(e),
    }
}

#[cfg(unix)]
fn unix_endpoint(path: std::path::PathBuf) -> io::Result<Name<'static>> {
    use interprocess::local_socket::GenericFilePath;
    path.into_os_string().to_fs_name::<GenericFilePath>()
}

#[cfg(windows)]
fn endpoint() -> io::Result<Name<'static>> {
    use interprocess::local_socket::GenericNamespaced;
    let domain = std::env::var("USERDOMAIN").unwrap_or_default();
    let user = std::env::var("USERNAME").map_err(io::Error::other)?;
    let safe = |text: &str| {
        text.chars()
            .map(|c| if c.is_ascii_alphanumeric() { c } else { '_' })
            .collect::<String>()
    };
    format!("sysboy-agent-{}-{}", safe(&domain), safe(&user)).to_ns_name::<GenericNamespaced>()
}

#[cfg(unix)]
fn prepare_endpoint() -> io::Result<(Name<'static>, std::fs::File)> {
    use std::{
        fs,
        os::unix::{fs::OpenOptionsExt, net::UnixStream},
    };
    let dir = socket_dir()?;
    let lock = dir.join("agent.lock");
    let file = match fs::OpenOptions::new()
        .write(true)
        .create_new(true)
        .mode(0o600)
        .open(&lock)
    {
        Ok(file) => file,
        Err(e) if e.kind() == io::ErrorKind::AlreadyExists => {
            if !fs::symlink_metadata(&lock)?.is_file() {
                return Err(io::Error::new(
                    io::ErrorKind::AlreadyExists,
                    "SYSBOY lock path is not a regular file",
                ));
            }
            fs::OpenOptions::new().write(true).open(&lock)?
        }
        Err(e) => return Err(e),
    };
    file.try_lock()
        .map_err(|error| io::Error::other(format!("cannot lock the local agent: {error}")))?;
    let path = dir.join("control.sock");
    if control_socket_exists(&path)? {
        match UnixStream::connect(&path) {
            Ok(_) => {
                return Err(io::Error::new(
                    io::ErrorKind::AddrInUse,
                    "SYSBOY control socket is active",
                ));
            }
            Err(e) if e.kind() == io::ErrorKind::ConnectionRefused => fs::remove_file(&path)?,
            Err(e) if e.kind() == io::ErrorKind::NotFound => {}
            Err(e) => return Err(e),
        }
    }
    Ok((unix_endpoint(path)?, file))
}

pub fn start(control: Arc<Mutex<Control>>) -> io::Result<()> {
    #[cfg(unix)]
    let (name, singleton) = prepare_endpoint()?;
    #[cfg(windows)]
    let name = endpoint()?;
    let listener = ListenerOptions::new()
        .name(name)
        .max_spin_time(Duration::from_secs(1))
        .create_sync()?;
    std::thread::spawn(move || {
        #[cfg(unix)]
        let _singleton = singleton;
        for socket in listener.incoming() {
            match socket {
                Ok(mut stream) => {
                    let Ok(text) = line(&mut stream) else {
                        continue;
                    };
                    let response = match command(&text) {
                        Ok(c) => {
                            control.lock().unwrap().apply(c);
                            "queued\n"
                        }
                        Err(e) => e,
                    };
                    let reply = format!("{}\n", response.trim_end());
                    let _ = stream.write_all(reply.as_bytes());
                    // Keep the Windows server end connected until the client consumes its reply.
                    #[cfg(windows)]
                    let _ = line(&mut stream);
                }
                Err(e) => {
                    eprintln!("Control socket: {e}");
                    std::thread::sleep(Duration::from_millis(100));
                }
            }
        }
    });
    Ok(())
}

pub fn send(text: &str) -> io::Result<()> {
    let request = match command(text).map_err(|e| io::Error::new(io::ErrorKind::InvalidInput, e))? {
        Command::Idle => "idle\n".into(),
        Command::Lock => "lock\n".into(),
        Command::Resume => "resume\n".into(),
        Command::Brightness(value) => format!("brightness {value}\n"),
        Command::Event(name) => format!("event {name}\n"),
    };
    #[cfg(unix)]
    let name = {
        let path = socket_dir()?.join("control.sock");
        control_socket_exists(&path)?;
        unix_endpoint(path)?
    };
    #[cfg(windows)]
    let name = endpoint()?;
    let mut stream = Stream::connect(name)?;
    stream.write_all(request.as_bytes())?;
    let response = line(&mut stream)?;
    #[cfg(windows)]
    let _ = stream.write_all(b"received\n");
    if response == "queued" {
        Ok(())
    } else {
        Err(io::Error::other(response))
    }
}

fn line(stream: &mut Stream) -> io::Result<String> {
    stream.set_nonblocking(true)?;
    let until = Instant::now() + Duration::from_secs(2);
    let mut message = Vec::new();
    let mut byte = [0];
    while Instant::now() < until && message.len() < 128 {
        match stream.read(&mut byte) {
            // Some named-pipe implementations report a zero-byte read when NOWAIT has no data.
            Ok(0) if cfg!(windows) => std::thread::sleep(Duration::from_millis(10)),
            Ok(0) => break,
            Ok(_) if byte[0] == b'\n' => {
                return String::from_utf8(message).map_err(io::Error::other);
            }
            Ok(_) => message.push(byte[0]),
            Err(e) if e.kind() == io::ErrorKind::WouldBlock => {
                std::thread::sleep(Duration::from_millis(10))
            }
            Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
            Err(e) => return Err(e),
        }
    }
    Err(io::Error::new(
        io::ErrorKind::InvalidData,
        "control line missing or too long",
    ))
}

#[cfg(target_os = "linux")]
pub fn hyprland_resume(control: Arc<Mutex<Control>>) {
    use std::{
        io::{BufRead, BufReader},
        os::unix::net::UnixStream,
        path::PathBuf,
    };
    let Some(runtime) = std::env::var_os("XDG_RUNTIME_DIR") else {
        return;
    };
    let Some(instance) = std::env::var_os("HYPRLAND_INSTANCE_SIGNATURE") else {
        return;
    };
    let path = PathBuf::from(runtime)
        .join("hypr")
        .join(instance)
        .join(".socket2.sock");
    std::thread::spawn(move || {
        loop {
            if let Ok(stream) = UnixStream::connect(&path) {
                for line in BufReader::new(stream).lines().map_while(Result::ok) {
                    if ["workspace>>", "workspacev2>>", "openwindow>>"]
                        .iter()
                        .any(|prefix| line.starts_with(prefix))
                    {
                        control
                            .lock()
                            .unwrap()
                            .apply(sysboy_agent::protocol::Command::Resume);
                    }
                }
            }
            std::thread::sleep(Duration::from_secs(3));
        }
    });
}
