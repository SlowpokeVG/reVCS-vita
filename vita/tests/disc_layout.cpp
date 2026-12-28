// Compile with the Vita compiler. The 32-bit loader uses GAME.DTZ pools in
// place, moving each vtable pointer to the front (RelocatableChunk.cpp).
#include "pools.h"
#include "modelinfo.h"
#include "zones.h"

static_assert(sizeof(void*) == 4);
static_assert(sizeof(CMatrix) == 0x50 && alignof(CMatrix) == 4,
              "CMatrix must follow the vptr without padding. Check reVCS-vita.patch.");
static_assert(__builtin_offsetof(CEntity, rx) == 4);
static_assert(__builtin_offsetof(CEntity, m_rslObject) == 0x54);
static_assert(__builtin_offsetof(CEntity, m_modelIndex) == 0x5A);
static_assert(sizeof(CBuilding) == 0x60 && sizeof(CTreadable) == 0x60);
static_assert(sizeof(CDummy) == 0x60 && sizeof(CDummyObject) == 0x60);
static_assert(__builtin_offsetof(CBaseModelInfo, m_num2dEffects) == 0x15);

// Zone records also come directly from the disc. A short enum can move
// members even when trailing padding leaves sizeof(CZone) unchanged.
static_assert(sizeof(eLevelName) == 4 && sizeof(eZoneType) == 4);
static_assert(sizeof(CZone) == 0x38 && __builtin_offsetof(CZone, child) == 0x2C);
static_assert(sizeof(CTheZones) == 0x70 && __builtin_offsetof(CTheZones, MapZoneArray) == 0x20);
static_assert(sizeof(CWeapon) == 0x1C && __builtin_offsetof(CWeapon, m_nAmmoTotal) == 0x10);
