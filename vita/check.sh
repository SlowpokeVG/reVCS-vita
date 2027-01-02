#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
source "${VITA_DEPS_DIR:-$root/.vita-deps}/env.sh"
if [ "${1:-trace}" = release ]; then
	# The build for playing has no switches to turn: what compares a switch on and off was run with the trace build, out of the same source
	elf="$root/build-release/reVCS-$(cat vita/RELEASE_VERSION).elf"
	for name in release fps_input jump flight fast_mem startup camera_cuts power render_buffers city_indices world_layers \
	            render_depth depth_scenes render_direct audio game_cpu events road_search model_data view_planes hud_resources; do
		[ -f "vita/tests/${name}_arm.py" ] && name=${name}_arm
		python3 "vita/tests/$name.py" "$elf"
	done
	exit
fi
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
python3 vita/tests/fast_mem_arm.py "$elf"
python3 vita/tests/startup_arm.py "$elf"
python3 vita/tests/camera_cuts_arm.py "$elf"
python3 vita/tests/power_arm.py "$elf"
python3 vita/tests/render_buffers_arm.py "$elf"
python3 vita/tests/scale_arm.py "$elf"
python3 vita/tests/city_indices_arm.py "$elf"
python3 vita/tests/world_layers_arm.py "$elf"
python3 vita/tests/start_tests.py
python3 vita/tests/depth_scenes.py
python3 vita/tests/render_depth_arm.py "$elf"
python3 vita/tests/render_direct_arm.py "$elf"
python3 vita/tests/mesh_pass_arm.py "$elf"
python3 vita/tests/audio_arm.py "$elf"
python3 vita/tests/game_cpu_arm.py "$elf"
python3 vita/tests/events_arm.py "$elf"
python3 vita/tests/film.py
python3 vita/tests/trace_host.py
python3 vita/tests/fps_experiments.py
python3 vita/tests/animations_arm.py "$elf"
python3 vita/tests/trace_report.py
python3 vita/tests/trace_arm.py "$elf"
python3 vita/tests/replay_setup_arm.py "$elf"
python3 vita/tests/city_material_arm.py "$elf"
python3 vita/tests/uniform_matrix_arm.py "$elf"
python3 vita/tests/wave_noise_arm.py "$elf"
python3 vita/tests/water_mesh_arm.py "$elf"
python3 vita/tests/parallel_visibility_arm.py "$elf"
python3 vita/tests/hud_resources_arm.py "$elf"
python3 vita/tests/hud_draw_arm.py "$elf"
python3 vita/tests/script_arm.py "$elf"
python3 vita/tests/lean_tick_arm.py "$elf"
python3 vita/tests/road_search_arm.py "$elf"
python3 vita/tests/model_data_arm.py "$elf"
python3 vita/tests/view_planes_arm.py "$elf"
python3 vita/tests/trace_tests_arm.py "$elf"
