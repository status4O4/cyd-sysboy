use chrono::Local;
use serde_json::{Value, json};
use std::{path::PathBuf, time::Instant};
use sysboy_agent::protocol::Rates;
use sysinfo::{
    Components, CpuRefreshKind, Disks, MemoryRefreshKind, Networks, ProcessRefreshKind,
    ProcessesToUpdate, System,
};

const APPS: [&str; 2] = ["steam", "pacman"];

pub struct Collector {
    since: Instant,
    system: System,
    components: Option<Components>,
    disks: Disks,
    networks: Networks,
    target_disk: PathBuf,
    iface: Option<String>,
    disk_rates: Rates,
    net_rates: Rates,
    apps: [bool; APPS.len()],
    last_inventory: Option<Instant>,
    #[cfg(target_os = "linux")]
    energy: Option<(u64, f64)>,
}

impl Collector {
    pub fn new(iface: Option<String>) -> std::io::Result<Self> {
        #[cfg(windows)]
        let target_disk = PathBuf::from(format!(
            "{}\\",
            std::env::var("SystemDrive").unwrap_or_else(|_| "C:".into())
        ));
        #[cfg(target_os = "linux")]
        let target_disk = PathBuf::from("/");
        let mut system = System::new().map_err(std::io::Error::other)?;
        system.refresh_cpu_list(CpuRefreshKind::nothing().with_usage().with_frequency());
        Ok(Self {
            since: Instant::now(),
            system,
            target_disk,
            iface,
            components: Components::new().ok(),
            disks: Disks::new().map_err(std::io::Error::other)?,
            networks: Networks::new().map_err(std::io::Error::other)?,
            disk_rates: Rates::default(),
            net_rates: Rates::default(),
            apps: [false; APPS.len()],
            last_inventory: None,
            #[cfg(target_os = "linux")]
            energy: None,
        })
    }

    pub fn sample(&mut self, track: &str, gpu: super::extras::Gpu) -> Value {
        self.system.refresh_cpu_usage();
        self.system
            .refresh_memory_specifics(MemoryRefreshKind::nothing().with_ram());
        self.system.refresh_processes_specifics(
            ProcessesToUpdate::All,
            true,
            ProcessRefreshKind::nothing().with_cpu().with_memory(),
        );
        if self
            .last_inventory
            .is_none_or(|t| t.elapsed().as_secs() >= 5)
        {
            self.system.refresh_cpu_frequency();
            if let Some(components) = &mut self.components {
                components.refresh(true);
            }
            self.last_inventory = Some(Instant::now());
        }
        self.disks.refresh(true);
        self.networks.refresh(true);
        let total = self.system.total_memory();
        let cores = self.system.cpus().len().max(1) as f32;
        let mut apps = [false; APPS.len()];
        let mut top = Vec::with_capacity(7);
        for (&pid, p) in self.system.processes() {
            let name = p.name().to_string_lossy();
            let app_name = name
                .split_at_checked(name.len().saturating_sub(4))
                .filter(|(_, suffix)| suffix.eq_ignore_ascii_case(".exe"))
                .map_or(name.as_ref(), |(stem, _)| stem);
            for (slot, word) in apps.iter_mut().zip(APPS) {
                *slot |= app_name.eq_ignore_ascii_case(word);
            }
            let usage = p.cpu_usage() / cores;
            if !usage.is_finite() {
                continue;
            }
            let usage = (usage.clamp(0.0, 100.0) * 10.0).round() / 10.0;
            let pos = top.partition_point(|(other, other_pid, _)| {
                *other > usage || (*other == usage && *other_pid < pid)
            });
            if pos < 6 {
                top.insert(pos, (usage, pid, p));
                top.truncate(6);
            }
        }
        let rows: Vec<_> = top.iter().map(|(cpu, pid, p)| {
            let name: String = p.name().to_string_lossy().chars().take(18)
                .map(|c| if c.is_ascii_graphic() || c == ' ' { c } else { '?' }).collect();
            json!({"pid": pid.as_u32(), "name": name, "cpu": cpu, "mem": percent(p.memory(), total).unwrap_or(0.0)})
        }).collect();
        let app_event = APPS
            .into_iter()
            .zip(apps.into_iter().zip(self.apps))
            .filter_map(|(name, (new, old))| (new && !old).then_some(name))
            .min()
            .unwrap_or("");
        self.apps = apps;
        let ct = self
            .components
            .iter()
            .flat_map(|components| components.iter())
            .filter(|c| {
                let label = c.label().to_ascii_lowercase();
                [
                    "cpu", "coretemp", "k10temp", "zenpower", "tctl", "tdie", "package",
                ]
                .iter()
                .any(|term| label.contains(term))
            })
            .filter_map(|c| c.temperature())
            .filter(|v| v.is_finite() && (0.0..=150.0).contains(v))
            .max_by(f32::total_cmp);
        let temperature = ct.into_iter().chain(gpu.temp).max_by(f32::total_cmp);
        let now = self.since.elapsed().as_secs_f64();
        let disk = self.disks.iter().find(|d| {
            #[cfg(windows)]
            {
                d.mount_point()
                    .to_string_lossy()
                    .eq_ignore_ascii_case(&self.target_disk.to_string_lossy())
            }
            #[cfg(target_os = "linux")]
            {
                d.mount_point() == self.target_disk
            }
        });
        let used = disk.and_then(|d| {
            percent(
                d.total_space().saturating_sub(d.available_space()),
                d.total_space(),
            )
        });
        #[cfg(windows)]
        let used = used.or_else(|| windows_disk_used(&self.target_disk));
        let disk_key = disk.map(|d| d.name().to_string_lossy()).unwrap_or_default();
        let io = disk
            .map(|d| d.usage())
            .map(|d| (d.total_read_bytes, d.total_written_bytes));
        let (dr, dw) = split(self.disk_rates.observe(&disk_key, io, now));
        let find_interface = |name: &str| self.networks.get_key_value(std::ffi::OsStr::new(name));
        let selected = if let Some(name) = self.iface.as_deref() {
            find_interface(name)
        } else {
            default_interface()
                .as_deref()
                .and_then(find_interface)
                .or_else(|| {
                    self.networks
                        .iter()
                        .filter(|(name, data)| {
                            *name != "lo"
                                && data
                                    .ip_networks()
                                    .iter()
                                    .any(|ip| !ip.addr.is_loopback() && !ip.addr.is_unspecified())
                        })
                        .max_by_key(|(_, n)| {
                            n.total_received().saturating_add(n.total_transmitted())
                        })
                })
        };
        let (name, counts) = selected
            .map(|(name, n)| {
                (
                    name.to_string_lossy(),
                    Some((n.total_received(), n.total_transmitted())),
                )
            })
            .unwrap_or(("--".into(), None));
        let (rx, tx) = split(self.net_rates.observe(&name, counts, now));
        let iface: String = name
            .chars()
            .take(18)
            .map(|c| if c.is_ascii_graphic() { c } else { '?' })
            .collect();
        let mhz = self
            .system
            .cpus()
            .first()
            .map(|cpu| cpu.frequency())
            .filter(|&v| v > 0);
        #[cfg(target_os = "linux")]
        let (cpu_w, cpu_fan) = linux_power(&mut self.energy, now);
        #[cfg(windows)]
        let (cpu_w, cpu_fan) = (None::<f64>, None::<u64>);
        json!({
            "os": std::env::consts::OS,
            "cpu": self.system.global_cpu_usage().clamp(0.0, 100.0),
            "ram": percent(self.system.used_memory(), total).unwrap_or(0.0),
            "gpu": gpu.util, "temp": temperature, "cpu_temp": ct, "gpu_temp": gpu.temp,
            "disk": used, "disk_read": dr, "disk_write": dw, "iface": iface, "rx_mbps": rx, "tx_mbps": tx,
            "cpu_w": cpu_w, "cpu_fan": cpu_fan, "gpu_w": gpu.watts, "gpu_fan": gpu.fan,
            "vram": gpu.vram, "cpu_mhz": mhz, "gpu_mhz": gpu.mhz, "uptime": System::uptime().ok(),
            "clock": Local::now().format("%H:%M").to_string(), "track": track, "app_event": app_event,
            "top": rows
        })
    }
}

fn percent(used: u64, total: u64) -> Option<f64> {
    (total > 0).then(|| (1000.0 * used.min(total) as f64 / total as f64).round() / 10.0)
}
fn split(value: Option<(f64, f64)>) -> (Option<f64>, Option<f64>) {
    value.map_or((None, None), |(a, b)| (Some(a), Some(b)))
}

#[cfg(target_os = "linux")]
fn default_interface() -> Option<String> {
    std::fs::read_to_string("/proc/net/route")
        .ok()?
        .lines()
        .skip(1)
        .filter_map(|line| {
            let f: Vec<_> = line.split_whitespace().collect();
            if f.len() < 7 || f[1] != "00000000" || u32::from_str_radix(f[3], 16).ok()? & 1 == 0 {
                return None;
            }
            Some((f[6].parse::<u64>().ok()?, f[0]))
        })
        .min_by_key(|(metric, _)| *metric)
        .map(|(_, name)| name.into())
}
#[cfg(windows)]
fn default_interface() -> Option<String> {
    None
}

#[cfg(target_os = "linux")]
fn linux_power(energy: &mut Option<(u64, f64)>, now: f64) -> (Option<f64>, Option<u64>) {
    use std::fs::{read_dir, read_to_string};
    let mut reading = None::<u64>;
    if let Ok(paths) = read_dir("/sys/class/powercap") {
        for entry in paths.flatten() {
            let name = entry.file_name();
            let name = name.to_string_lossy();
            if name
                .strip_prefix("intel-rapl:")
                .is_some_and(|n| !n.is_empty() && n.bytes().all(|b| b.is_ascii_digit()))
                && let Ok(v) = read_to_string(entry.path().join("energy_uj"))
                && let Ok(v) = v.trim().parse::<u64>()
            {
                reading = Some(reading.unwrap_or_default().saturating_add(v));
            }
        }
    }
    let previous = std::mem::replace(energy, reading.map(|v| (v, now)));
    let watts = previous.zip(reading).and_then(|((old, then), v)| {
        let delta = v.checked_sub(old)?;
        (now > then).then(|| delta as f64 / (now - then) / 1e6)
    });
    let cpu_fan = read_dir("/sys/class/hwmon")
        .ok()
        .into_iter()
        .flatten()
        .flatten()
        .find_map(|dir| {
            read_dir(dir.path()).ok()?.flatten().find_map(|entry| {
                let label = entry.file_name();
                let label = label.to_str()?;
                let index = label.strip_prefix("fan")?.strip_suffix("_label")?;
                let value = read_to_string(entry.path()).ok()?.to_ascii_lowercase();
                if !value.contains("cpu") {
                    return None;
                }
                read_to_string(dir.path().join(format!("fan{index}_input")))
                    .ok()?
                    .trim()
                    .parse()
                    .ok()
            })
        });
    (watts, cpu_fan)
}

#[cfg(windows)]
fn windows_disk_used(path: &std::path::Path) -> Option<f64> {
    use std::os::windows::ffi::OsStrExt;
    use windows::{Win32::Storage::FileSystem::GetDiskFreeSpaceExW, core::PCWSTR};
    let path: Vec<u16> = path.as_os_str().encode_wide().chain([0]).collect();
    let (mut total, mut free) = (0, 0);
    // The UTF-16 path is NUL-terminated and the output pointers refer to live u64s.
    unsafe {
        GetDiskFreeSpaceExW(
            PCWSTR(path.as_ptr()),
            None,
            Some(&mut total),
            Some(&mut free),
        )
    }
    .ok()?;
    percent(total.saturating_sub(free), total)
}
