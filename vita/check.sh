#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
source "${VITA_DEPS_DIR:-$root/.vita-deps}/env.sh"
elf="$root/build-release/reVCS-$(cat vita/RELEASE_VERSION).elf"
for name in release fps_input jump flight fast_mem startup camera_cuts power render_buffers city_indices world_layers \
            render_depth depth_scenes render_direct audio game_cpu events road_search model_data view_planes hud_resources; do
	[ -f "vita/tests/${name}_arm.py" ] && name=${name}_arm
	python3 "vita/tests/$name.py" "$elf"
done
