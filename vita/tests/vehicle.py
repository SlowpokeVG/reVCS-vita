"""Host regression for game physics and Vita sprite rejection."""
import subprocess
import tempfile
from pathlib import Path

test = Path(__file__).resolve()
root = test.parents[2]
src = root / "src"
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "vehicle"
    subprocess.run([
        "g++", "-std=gnu++98", "-O2", "-fpermissive", "-ffunction-sections",
        "-fdata-sections", "-Wl,--gc-sections", "-D__vita__", "-DLCS_64", "-DGTA_VCS",
        "-iquote", src / "rsl", "-iquote", root / "vita/platform",
        *[f"-iquote{d}" for d in sorted(src.iterdir()) if d.is_dir()],
        "-iquote", root / "pc", test.with_suffix(".cpp"),
        src / "vehicles/Transmission.cpp", src / "entities/Physical.cpp", "-o", exe,
    ], check=True)
    subprocess.run([exe], check=True)
