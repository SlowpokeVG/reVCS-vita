// Static data for one plain city strip. No pointers into streaming storage.
#pragma once

struct sCityMaterial {
	float u, v, offsetU, offsetV;
	uint32 flags;
	uint16 tex0; // TEX0 bits 20..34. Zero leaves this strip on the general path.
	uint8 mip, clamp;
};

void BindCityMaterial(const sCityMaterial &material, gfx::Texture *texture, bool native);
