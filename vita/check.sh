#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
source "${VITA_DEPS_DIR:-$root/.vita-deps}/env.sh"
version=$(cat vita/VERSION)
elf="$root/build-vita/reVCS-$version.elf"
python3 vita/tests/check.py "$root"
python3 vita/tests/timing.py
python3 vita/tests/fps_world.py
python3 vita/tests/fps_input.py "$elf"
python3 vita/tests/jump_arm.py "$elf"
python3 vita/tests/flight_arm.py "$elf"
python3 vita/tests/vehicle.py
python3 vita/tests/float_abi_arm.py
python3 vita/tests/startup_arm.py "$elf"
python3 vita/tests/power_arm.py "$elf"
python3 vita/tests/render_buffers_arm.py "$elf"
python3 vita/tests/render_depth_arm.py "$elf"
python3 vita/tests/render_direct_arm.py "$elf"
python3 vita/tests/audio_arm.py "$elf"
python3 vita/tests/game_cpu_arm.py "$elf"
python3 vita/tests/events_arm.py "$elf"
