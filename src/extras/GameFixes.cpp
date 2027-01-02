// What the PS2 version gets wrong, compared with the PSP version and with what its code means
#include "gamefixes.h"
#include "cutcontent.h"
#include "camera.h"
#include "carctrl.h"
#include "heap.h"
#include "pools.h"
#include "timer.h"
#include "vehicle.h"
#include "weather.h"

// Banks 13, 14, 16, 17, 20, 25, 30 and 35. Each of these lasts as long as on the PSP but has fewer values a second. Numbers that are not here are the same in both
static const struct { uint16 sample, ps2, psp; } gRates[] = {
	{ 5854, 18000, 22050 }, { 5855, 18000, 22050 }, { 5856, 18000, 22050 },	// Admiral, taxis, FBI, Patriot ...
	{ 5857, 16000, 22050 }, { 5858, 18000, 22050 }, { 5859, 18000, 22050 },	// Perennial, Bobcat, Cabbie, Stretch ...
	{ 5863, 22050, 27000 }, { 5864, 22050, 27000 },	// chain saw
	{ 5866, 12000, 19995 }, { 5867, 16000, 19993 },	// remote controlled planes and helicopters
	{ 5872, 18000, 22050 }, { 5873, 18000, 22076 }, { 5874, 18000, 22050 },	// Angel, Freeway, Electra
	{ 5891, 16000, 22050 }, { 5892, 16000, 22050 }, { 5893, 16000, 22050 },	// Streetfighter
	{ 5899, 22050, 31988 }, { 5900, 22050, 31994 }, { 5901, 22050, 28300 },	// Hunter
	{ 5909, 12000, 17998 }, { 5910, 12000, 18000 },	// Skimmer
};

uint32
FixedRate(uint32 sample, uint32 frequency)
{
	if(sample < gRates[0].sample || sample > gRates[ARRAY_SIZE(gRates) - 1].sample || !GetSetting(SETTING_SOUNDFIXES) || HasPspEngines())	// the files of the PSP have all values
		return frequency;
	for(const auto &r : gRates)
		if(r.sample == sample)
			return (uint32)((uint64)frequency * r.ps2 / r.psp);
	return frequency;
}

bool
OnlyLooksDown()
{
	const int32 mode = TheCamera.Cams[TheCamera.ActiveCam].Mode;
	return EngineFixes() && mode != CCam::MODE_TOPDOWN && mode != CCam::MODE_TOP_DOWN_PED;
}

// A car that changes hands between the game and a mission while police sit in it takes its place in the counter with it, and no new car comes once the counters are full
void
CheckTraffic()
{
	if(!EngineFixes())
		return;
	int32 *const counters[] = { &CCarCtrl::NumRandomCars, &CCarCtrl::NumMissionCars, &CCarCtrl::NumParkedCars, &CCarCtrl::NumLawEnforcerCars, &CCarCtrl::NumAmbulancesOnDuty, &CCarCtrl::NumFiretrucksOnDuty };
	static const char *const names[] = { "random", "mission", "parked", "police", "ambulances", "fire engines" };
	int32 there[ARRAY_SIZE(names)] = {};
	for(int32 i = CPools::GetVehiclePool()->GetSize() - 1; i >= 0; i--)
		if(const CVehicle *v = CPools::GetVehiclePool()->GetSlot(i)){
			there[0] += v->VehicleCreatedBy == RANDOM_VEHICLE;
			there[1] += v->VehicleCreatedBy == MISSION_VEHICLE;
			there[2] += v->VehicleCreatedBy == PARKED_VEHICLE;
			there[3] += v->bIsLawEnforcer;
			there[4] += v->bIsAmbulanceOnDuty;
			there[5] += v->bIsFireTruckOnDuty;
		}
	for(uint32 i = 0; i < ARRAY_SIZE(names); i++)
		if(*counters[i] != there[i]){
			printf("traffic: counter of %s cars says %d, there are %d\n", names[i], *counters[i], there[i]);
			*counters[i] = there[i];
		}
	static uint32 last;
	if(CTimer::GetTimeInMilliseconds() - last < 60000 && CTimer::GetTimeInMilliseconds() >= last)
		return;
	last = CTimer::GetTimeInMilliseconds();
	printf("traffic: random %d, mission %d, parked %d, police %d, memory free %u KB\n", there[0], there[1], there[2], there[3], cMainMemoryManager::Instance()->GetFreeMemory() / 1024);
}

// The list of the PSP version has 2 hours of rain and 9 grey ones among its 256, that of the PS2 13 and 23. What stays: the group around the hurricane at the end of the list and every third grey hour
int32
WeatherOfHour(int32 hour, int32 type)
{
	enum { LAST_GROUP = 249 };
	if(!GetSetting(SETTING_LESSRAIN) || hour >= LAST_GROUP || type != WEATHER_RAINY && !(type == WEATHER_CLOUDY && hour % 3))
		return type;
	return WEATHER_EXTRA_SUNNY_2;
}
