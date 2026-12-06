# Firmware UI screenshots

`home-simulator.png`, `system-simulator.png`, and `settings-simulator.png` are native 320×240 **host simulator captures**, not photographs. The simulator compiles `firmware/src/main.cpp`, feeds a fixed set of sample telemetry packets through its serial parser, and rasterizes its draw calls with the pinned TFT_eSPI GLCD font, firmware glyphs, and RGB565 colors. It does not simulate panel brightness, color calibration, or hardware timing.

To regenerate from the repository root with a C++17 compiler and Python 3 + Pillow:

```sh
# If needed, install the pinned firmware libraries (does not build or upload):
(cd firmware && pio pkg install -e cyd --no-save)
python3 tools/render_firmware_ui.py
```

Use `--libdeps PATH` for a different PlatformIO library cache directory (the directory containing `ArduinoJson/` and `TFT_eSPI/`), or `--output PATH` to render elsewhere. The renderer does not open a serial device or access the desktop.
