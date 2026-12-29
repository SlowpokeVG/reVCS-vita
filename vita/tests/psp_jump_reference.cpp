/*
 * Optional generator for flight_arm.py. Run from SlowpokeVG/LanceVanceDance
 * checkout 81d0e63 with REVCS pointing to this reVCS-vita checkout.
 *
 * g++ -DPSPRECOMP_AOT_PAGE_TABLE -std=c++20 -O2 -ffp-contract=off \
 *   -Iinclude -Iprofiles/vcs/host -Iprofiles/vcs/vita/compat -Itools/fps \
 *   -ffunction-sections -fdata-sections -Wl,--gc-sections \
 *   "$REVCS/vita/tests/psp_jump_reference.cpp" src/guest_memory.cpp \
 *   -o /tmp/psp_jump_reference && /tmp/psp_jump_reference
 *
 * Use PSP Recomp's native force and body routines and its two-vblank
 * timestep. No assets or script required. This measures free flight back
 * to launch height, without the truck, slope or other collision responses.
 */
#include <cstdio>
#include <cstring>
#include "vcs_vehicle_native.cpp"
#include "vcs_fps.hpp"

using namespace psprecomp;

int main()
{
	GuestMemory memory;
	auto view = memory.aot_fast_view();
	AllegrexContext ctx{};
	ctx.gpr[4] = 0x08800000;  // scratch ped
	ctx.gpr[28] = 0x08900000; // scratch globals
	auto ped = view.page_pointer(ctx.gpr[4]);
	const float dt = vcs_fps::kPspStep;
	set_real(view.page_pointer(ctx.gpr[28]), kStep, dt);

	// PSP generated_unit_0074, 0892C300..0892C4C4: full animation blends.
	for(float force : {4.5f, 8.5f}){
		for(float speed : {0.10f, 0.17f, 0.22f}){
			std::memset(ped, 0, 0x1000);
			set_word(ped, kFlags, 6);         // ped
			set_word(ped, kPhysicalFlags, 2); // affected by gravity
			// PSP generated_unit_0067, CPed constructor at 08913670.
			set_real(ped, kMass, 70.0f);
			set_real(ped, kDrag, 0.4f / real(ped, kMass));
			store(ped, kSpeed, {0.6f * speed, -0.8f * speed, 0});
			push(ped, {0, 0, force});

			V3 position{};
			float peak = 0;
			for(int frame = 0; ; ++frame){
				if(frame >= 120 || !body(ctx, view))
					return 1;
				// PSP generated_unit_0152, 08A6748C: position += velocity * step.
				const V3 delta = scaled(load(ped, kSpeed), dt);
				if(position.z + delta.z <= 0){
					if(position.z <= 0)
						return 1;
					const float t = -position.z / delta.z;
					const auto landing = plus(position, scaled(delta, t));
					std::printf("    (%.1f, %.2f): (%.7f, %.6f, %.7f),\n",
					            force, speed, length(landing), (frame + t) * dt * 20, peak);
					break;
				}
				position = plus(position, delta);
				if(position.z > peak)
					peak = position.z;
			}
		}
	}
}
