#pragma once

// The animation callback sets launch speed before ProcessControl sees the
// preceding collision. At long steps the last contact with a sloping vehicle
// can fall one update short of the callback. Retain just that contact, never
// a pointer into the vehicle pool or damage/impact state.
struct JumpContact {
	int owner, vehicle;
	unsigned frame, ms;
	float x, y;
	bool valid;

	void remember(int ped, int surface, unsigned update, unsigned now,
	              float nx, float ny, float nz)
	{
		valid = ped >= 0 && surface >= 0 && nz > 0.4f && nx*nx + ny*ny > 0.01f;
		if(!valid) return;
		owner = ped;
		vehicle = surface;
		frame = update;
		ms = now;
		x = nx;
		y = ny;
	}

	bool take(int ped, unsigned update, unsigned now, float vx, float vy)
	{
		const bool use = valid && owner == ped && update - frame == 1 &&
		                 now - ms <= 67 && x*vx + y*vy > 0.0f;
		valid = false;
		return use;
	}
};
