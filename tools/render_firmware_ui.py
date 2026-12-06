#!/usr/bin/env python3
"""Regenerate the README's host-simulated firmware screenshots; see docs/images/README.md."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from PIL import Image, PngImagePlugin


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_LIBDEPS = ROOT / "firmware/.pio/libdeps/cyd"
HEADER_NAMES = ("Arduino.h", "TFT_eSPI.h", "Preferences.h", "SPI.h",
                "XPT2046_Touchscreen.h", "esp_system.h")
SCREENS = ("home", "system", "settings")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--libdeps", type=Path, default=DEFAULT_LIBDEPS)
    parser.add_argument("--output", type=Path, default=ROOT / "docs/images")
    args = parser.parse_args()
    libdeps, output = args.libdeps.resolve(), args.output.resolve()
    json_include = libdeps / "ArduinoJson/src"
    tft_include = libdeps / "TFT_eSPI"
    if not ((json_include / "ArduinoJson.h").is_file() and
            (tft_include / "Fonts/glcdfont.c").is_file()):
        parser.error("Missing ArduinoJson or TFT_eSPI; see docs/images/README.md")

    with tempfile.TemporaryDirectory(prefix="sysboy-preview-") as temp:
        scratch = Path(temp)
        for name in HEADER_NAMES:
            (scratch / name).write_text("#pragma once\n", encoding="ascii")
        executable = scratch / "render_preview"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++17", "-O2",
            "-I", scratch, "-I", ROOT / "firmware/include",
            "-I", json_include, "-I", tft_include,
            ROOT / "tools/render_firmware_preview.cpp", "-o", executable,
        ], cwd=scratch, check=True)
        subprocess.run([executable], cwd=scratch, check=True)
        output.mkdir(parents=True, exist_ok=True)
        for screen in SCREENS:
            name = f"{screen}-simulator"
            source = scratch / f"{name}.ppm"
            target = output / f"{name}.png"
            with Image.open(source) as image:
                if image.size != (320, 240) or image.mode != "RGB" or not image.getbbox():
                    raise RuntimeError(f"Unexpected framebuffer: {source}")
                info = PngImagePlugin.PngInfo()
                info.add_text("Description", f"SYSBOY {screen.upper()} firmware UI; host simulator, synthetic telemetry, not a photograph.")
                image.save(target, pnginfo=info, optimize=True)
            with Image.open(target) as rendered:
                rendered.verify()
            print(target)


if __name__ == "__main__":
    main()
