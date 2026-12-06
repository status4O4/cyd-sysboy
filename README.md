# CYD SYSBOY

A USB system monitor for the ESP32-2432S028R (Cheap Yellow Display). A Rust agent sends PC telemetry over USB serial; the ESP32 draws the dashboard and animates a text-only mascot. The board does not need Wi-Fi.

## Interface

Screenshots rendered by the firmware on a host simulator, using sample telemetry (not photos of the physical screen).

| HOME | SYSTEM | SETTINGS |
| --- | --- | --- |
| ![Home dashboard with the text mascot](docs/images/home-simulator.png) | ![System utilization charts](docs/images/system-simulator.png) | ![Five settings rows](docs/images/settings-simulator.png) |

See [how to regenerate the screenshots](docs/images/README.md).

- **HOME:** clock and temperature at the top, track title below them, mascot on the left, CPU/GPU/RAM on the right, and system disk usage and rates at the bottom. Dim numbers after `/` show previous peaks. A track scrolls only when it does not fit; the ticker supports Cyrillic and many CJK glyphs.
- **SYSTEM / NETWORK:** load history, temperatures, uptime, interface and transfer rates.
- **PROCESSES / LOGS / POWER:** top processes, recent state changes, and available fan and power readings.
- **SETTINGS:** brightness, warning and high-load thresholds, night mode, and reboot. Animations and dialogue stay enabled; dialogue timing varies by state.

Swipe to change pages, hold to open Settings, or tap the mascot to interact. Tap the night screen to wake it.

## Build and run

**Hardware:** ESP32-2432S028R (ILI9341 320×240, XPT2046 resistive touch), USB data cable, and a working USB-to-serial driver. These instructions target that board revision, not every CYD variant.

**Firmware:** install [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html). Close any agent or monitor using the port before uploading.

```sh
pio run -d firmware -e cyd
pio run -d firmware -e cyd -t upload --upload-port /dev/ttyUSB0
```

On Windows substitute the actual port, for example `COM3`. The firmware image is `firmware/.pio/build/cyd/firmware.bin`; use the PlatformIO upload command for a new board so it also receives the bootloader and partition table. If the screen is upside down, change `SYSBOY_ROTATION` in `firmware/platformio.ini`.

**Agent:** install Rust 1.95 or newer to build. On native Windows, use the toolchain linker for your Rust target (e.g. MSVC Build Tools for the MSVC target).

```sh
cargo build --manifest-path agent/Cargo.toml --locked --release
./agent/target/release/sysboy-agent ports
./agent/target/release/sysboy-agent /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0
# In a second terminal:
./agent/target/release/sysboy-agent ctl event coffee
```

Linux: replace the example device with your serial port and make sure your user has access. A stable `/dev/serial/by-id/` path is preferable when available. Stop any previous agent first. `packaging/sysboy-rust.service` is an optional systemd user unit; install the binary at `~/.local/bin/sysboy-agent` and set `ExecStart` to the actual device before enabling it.

```powershell
.\agent\target\release\sysboy-agent.exe ports
.\agent\target\release\sysboy-agent.exe COM3
# In a second terminal:
.\agent\target\release\sysboy-agent.exe ctl brightness 75
```

Use `auto` only if exactly one candidate is present. `--once` prints a telemetry sample without opening a device. `--iface NAME`, `--gpu INDEX`, `--no-gpu`, and `--no-media` control optional sources. Local commands use a Unix socket or Windows named pipe, not TCP. A queued command has **not** been acknowledged by the board.

The agent does not need Python or pip at runtime. Linux music metadata is optional and uses `playerctl`; Windows uses the current desktop's media sessions. An NVIDIA driver with `nvidia-smi` on `PATH` enables extra GPU data; AMD/Intel GPU telemetry is not implemented. Missing sensors are expected on some systems. Disk rates describe the selected system disk; on Windows, run the agent in the interactive session for media and idle detection.

## Layout and tests

`firmware/` holds the ESP32 sketch, text glyphs, and native simulation tests. `agent/` contains the Rust telemetry sources, USB framing and local commands. The two sides exchange UTF-8 JSON Lines at 115200 baud. `packaging/` contains the optional service template; `tools/` contains development utilities only.

```sh
pio run -d firmware -e cyd
python -m unittest discover -s firmware/tests
cargo fmt --manifest-path agent/Cargo.toml -- --check
cargo clippy --manifest-path agent/Cargo.toml --locked --all-targets -- -D warnings
cargo test --manifest-path agent/Cargo.toml --locked
cargo build --manifest-path agent/Cargo.toml --locked
python agent/tests/pty_smoke.py agent/target/debug/sysboy-agent
```

The firmware host tests use real sketch code with simulated time, touch, TFT and serial. The PTY test covers Linux USB framing and local commands without connecting to a board. `agent/tests/wine_smoke.py` exercises a Windows build with an isolated Wine prefix and virtual COM99; it is not a substitute for checking physical USB, sensors and media sessions on Windows.

## Third-party assets

The generated CJK glyph strike is based on Noto Sans CJK. Its SIL Open Font License is in [licenses/OFL-cjk.txt](licenses/OFL-cjk.txt). The strike ships in the firmware source, so no font tools are needed to build. `tools/generate_cjk.py` is only for regenerating it.
