#!/usr/bin/env python3
"""Exercise the real timer and display-list pacing without a disc or Vita SDK."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
src = root / "src"
with tempfile.TemporaryDirectory() as directory:
    test = Path(directory) / "timing"
    subprocess.run([
        "g++", "-std=gnu++98", "-O2", "-fpermissive", "-ffunction-sections",
        "-fdata-sections", "-Wl,--gc-sections", "-D__vita__", "-DLCS_64",
        "-DGTA_VCS", '-DGAME_ENV="VCS_"', "-iquote", src / "rsl",
        *[f"-iquote{d}" for d in sorted(src.iterdir()) if d.is_dir()],
        "-iquote", root / "pc", Path(__file__).with_suffix(".cpp"),
        src / "core/Timer.cpp", src / "fakersl/DisplayList.cpp",
        src / "renderer/Hud.cpp", src / "renderer/WaterCannon.cpp", "-o", test,
    ], check=True)
    subprocess.run([test], check=True)
