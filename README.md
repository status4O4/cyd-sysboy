# CYD SYSBOY

A USB system monitor for the ESP32-2432S028R (Cheap Yellow Display). A Rust agent sends PC telemetry over USB serial; the ESP32 draws the dashboard and animates a text-only mascot. The board does not need Wi-Fi.

## Interface

Screenshots rendered by the firmware on a host simulator, using sample telemetry (not photos of the physical screen).

| HOME | SYSTEM | SETTINGS |
| --- | --- | --- |
| ![Home dashboard with the text mascot](docs/images/home-simulator.png) | ![System utilization charts](docs/images/system-simulator.png) | ![Settings with a landscape orientation selector](docs/images/settings-simulator.png) |

See [how to regenerate the screenshots](docs/images/README.md).

- **HOME:** clock and temperature at the top, track title below them, mascot on the left, CPU/GPU/RAM on the right, and system disk usage and rates at the bottom. Dim numbers after `/` show previous peaks. The music row stays blank when nothing is playing. A track scrolls only when it does not fit; the ticker supports Cyrillic and many CJK glyphs.
- **SYSTEM / NETWORK:** load history, temperatures, uptime, interface and transfer rates.
- **PROCESSES / LOGS / POWER:** top processes, recent state changes, and available fan and power readings.
- **SETTINGS:** brightness, warning and high-load thresholds, night mode, display orientation, and reboot. Tap ORIENTATION to switch between the two landscape directions. The choice is saved and touch coordinates follow the display immediately. Animations and dialogue stay enabled. The mascot recognizes and periodically talks about the connected Linux or Windows host.

Swipe to change pages, hold to open Settings, or tap the mascot to interact. Tap the night screen to wake it.

## Build, flash and run

Open a terminal in the repository root, the directory containing `firmware/` and `agent/`. You need an ESP32-2432S028R (ILI9341 320×240, XPT2046 resistive touch), a USB data cable, and a working USB-to-serial driver. Other CYD revisions may have different wiring or display controllers.

Flash only when setting up the board or upgrading the firmware. Stop any running telemetry agent or serial monitor first; a serial port can only be used by one process at a time.

### Linux

1. Install Git, Python 3 with `venv`, a C toolchain/linker, and [Rust](https://rustup.rs/) 1.95 or newer. Install [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html) in a project-local environment if it isn't already available:

   ```sh
   python3 -m venv .venv
   .venv/bin/python -m pip install platformio==6.2.0
   ```

2. Plug in the board and use `ls -l /dev/serial/by-id/` to identify its stable USB path, if one is available. If not, look for a new `/dev/ttyUSB*` or `/dev/ttyACM*` device. Check `ls -l /dev/ttyUSB0` (substitute your actual device) for ownership and permissions. If access is denied, use your distribution's serial-device group (commonly `dialout` on Debian/Ubuntu or `uucp` on Arch); log out and back in after joining. Use the actual group and verify access rather than running the agent as root.

3. Compile and upload the firmware. Replace `/dev/ttyUSB0` with your actual device or stable path:

   ```sh
   .venv/bin/pio run -d firmware -e cyd
   .venv/bin/pio run -d firmware -e cyd -t upload --upload-port /dev/ttyUSB0
   ```

4. Build and start the agent. `ports` lists candidates without opening them; use the actual path it reports for your board. `--once --no-gpu` prints sample telemetry without opening any port.

   ```sh
   cargo build --manifest-path agent/Cargo.toml --locked --release
   ./agent/target/release/sysboy-agent ports
   ./agent/target/release/sysboy-agent --once --no-gpu
   ./agent/target/release/sysboy-agent /dev/ttyUSB0
   ```

   Leave that terminal open. In a second terminal at the repository root, try `./agent/target/release/sysboy-agent ctl event coffee`. Stop the foreground agent with Ctrl+C. If you have a prebuilt executable, use it instead of the `cargo build` output; Rust is only needed to build from source.

   For optional login startup, install the executable at `~/.local/bin/sysboy-agent` and copy `packaging/sysboy-rust.service` to `~/.config/systemd/user/`. Set `ExecStart` in your copy to use the board's stable path instead of `auto`; stop the foreground agent before running `systemctl --user daemon-reload` and `systemctl --user enable --now sysboy-rust.service`. Check it with `systemctl --user status sysboy-rust.service`.

### Windows 10/11 (PowerShell)

1. Install Git, Python 3 (for example 3.12), and [Rust](https://rustup.rs/) 1.95 or newer. For the default MSVC Rust target, install the Visual Studio Build Tools with **Desktop development with C++** (including a Windows SDK).

   ```powershell
   py -3 -m venv .venv
   .\.venv\Scripts\python.exe -m pip install platformio==6.2.0
   ```

2. Plug in the board. Open **Device Manager → Ports (COM & LPT)** and note the new COM number. If no port appears, try a data-capable USB cable and check the USB bridge driver (often CH340 on this board). Use your actual COM port in the commands below.

3. Compile and upload the firmware:

   ```powershell
   .\.venv\Scripts\pio.exe run -d firmware -e cyd
   .\.venv\Scripts\pio.exe run -d firmware -e cyd -t upload --upload-port COM3
   ```

4. Build and start the agent in your interactive desktop session:

   ```powershell
   cargo build --manifest-path agent/Cargo.toml --locked --release
   .\agent\target\release\sysboy-agent.exe ports
   .\agent\target\release\sysboy-agent.exe --once --no-gpu
   .\agent\target\release\sysboy-agent.exe COM3
   ```

   In a second PowerShell window at the repository root, try `.\agent\target\release\sysboy-agent.exe ctl brightness 75`. Stop the agent with Ctrl+C. If you use a prebuilt executable, skip the Cargo build and use the path to that executable instead. No Python environment is needed just to run the agent.

### Common checks

- A working agent prints `Connected: … at 115200 baud`. After the board starts, HOME should replace `--` with CPU and RAM readings. If opening the port fails, confirm the port name and close any other agent, IDE monitor or terminal using it. If it connects but telemetry remains missing, confirm the board has the matching firmware and try running the agent with `--no-gpu --no-media`.
- The firmware image is `firmware/.pio/build/cyd/firmware.bin`. Use the PlatformIO upload command for a new board so it receives the bootloader and partition table as well. If the screen is upside down, long-press anywhere to open Settings and tap ORIENTATION; no rebuild is needed.

Use `auto` only if exactly one candidate is present. `--once` prints a telemetry sample without opening a device. `--iface NAME`, `--gpu INDEX`, `--no-gpu`, and `--no-media` control optional sources. Local commands use a Unix socket or Windows named pipe, not TCP. A queued command has **not** been acknowledged by the board.

The agent does not need Python or pip at runtime. Linux music metadata is optional and uses `playerctl`; Windows uses the current desktop's media sessions. An NVIDIA driver with `nvidia-smi` on `PATH` enables extra GPU data; AMD/Intel GPU telemetry is not implemented. Missing sensors are expected on some systems. Disk rates describe the selected system disk; on Windows, run the agent in the interactive session for media and idle detection.

## Layout and tests

`firmware/` holds the ESP32 sketch, text glyphs, and native simulation tests. `agent/` contains the Rust telemetry sources, USB framing and local commands. The two sides exchange UTF-8 JSON Lines at 115200 baud. The agent reports its platform as `"os":"linux"` or `"os":"windows"`; older agents without this field receive generic dialogue. `packaging/` contains the optional service template; `tools/` contains development utilities only.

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
