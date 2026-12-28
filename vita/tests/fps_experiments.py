"""Compile the native frame-rate toggles with the game's C++98 rules."""
from pathlib import Path
import subprocess
import tempfile

test = Path(__file__).resolve()
root = test.parents[2]
src = root / "src"
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "fps_experiments"
    subprocess.run([
        "g++", "-std=gnu++98", "-O2", "-fpermissive", "-DREVCS_TRACE",
        "-D__vita__", "-DLCS_64", "-DGTA_VCS", "-iquote", src / "rsl",
        "-iquote", root / "vita/platform",
        *[f"-iquote{d}" for d in sorted(src.iterdir()) if d.is_dir()],
        "-iquote", root / "pc", test.with_suffix(".cpp"), "-o", exe,
    ], check=True)
    subprocess.run([exe], check=True)
