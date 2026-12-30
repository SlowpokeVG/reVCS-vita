#pragma once

// Shared menu / recorder / game configuration. Keys are stable in launch.txt
// and in the capture even if the order on screen changes.
namespace revcs::trace {

struct Place {
	const char *key, *label;
	float x, y, z;
	int heading = -1; // PSP leaves the player's heading alone if omitted
};
enum { GameStart, Base, Haiti };
// LanceVanceDance 81d0e63, profiles/vcs/vita/launcher_vita.cpp (kPlaces).
// The last five outdoor points are from tools/host_run/places.txt.
inline constexpr Place places[] = {
	{"game", "GAME START", 0, 0, 0},
	{"base", "BASE", -1614.15f, -132.33f, 14.83f},
	{"haiti", "LITTLE HAITI STREET", -782.37f, -21.98f, 10.94f, 135},
	{"dtown", "DOWNTOWN NORTH", -948.01f, 1336.70f, 10.06f},
	{"airport", "AIRPORT TERMINAL", -1435.11f, -801.43f, 14.87f},
	{"ocean", "OCEAN BEACH", 269.47f, -1158.74f, 10.90f},
	{"washington", "WASHINGTON BEACH", 248.04f, -661.36f, 10.17f},
	{"vicepoint", "VICE POINT", 422.25f, 149.90f, 11.90f},
	{"havana", "LITTLE HAVANA", -1038.13f, -288.00f, -100.0f},
	{"docks", "DOCKS", -847.25f, -1315.50f, -100.0f},
	{"starfish", "STARFISH ISLAND", -363.54f, -573.15f, -100.0f},
	{"prawn", "PRAWN ISLAND STUDIOS", -18.49f, 930.07f, 10.94f},
	{"golf", "GOLF CLUB", 73.92f, 590.40f, 13.53f},
	{"business", "DOWNTOWN BUSINESS", -834.08f, 1038.18f, -100.0f},
	{"apron", "AIRPORT APRON", -1737.20f, -412.27f, 14.13f},
	{"havana2", "HAVANA SOUTH", -941.26f, -859.74f, -100.0f},
	{"docks2", "DOCKS SOUTH", -984.18f, -1260.01f, 11.32f},
	{"bridge", "STARFISH BRIDGE", -96.91f, -447.05f, 19.21f},
	{"mark", "LAST MARK", 0, 0, 0}
};
constexpr unsigned LastMark = sizeof(places) / sizeof(places[0]) - 1;
// Only the launcher updates this copy. Marks made during a run are for
// the next launch and never change the destination of a running test.
inline Place lastMark = places[LastMark];

struct Preset {
	const char *key, *label, *hint;
	int weather = -1, hour = -1;
	unsigned cars = 0, fixedPlace = 0;
};
// The explosion coordinates are absolute. Always bring the player to the
// matching scene, without overwriting their independent choice of place.
inline constexpr Preset presets[] = {
	{"off", "OFF", "SELECT A PLACE BELOW FOR A DRY RUN WITHOUT EFFECTS"},
	{"rain", "RAIN", "FORCE WEATHER 2 AT THE SELECTED LOCATION", 2},
	{"explosion", "EXPLOSION", "LITTLE HAITI / MODEL 270 / 6 SECOND FUSE", -1, -1, 1, Haiti},
	{"nightRain", "NIGHT RAIN", "22:00 / WET STREETS AND LIGHTS", 2, 22},
	{"explosion3", "TRIPLE EXPLOSION", "LITTLE HAITI / 3 CARS / 300 MS APART / LETHAL", -1, -1, 3, Haiti},
	{"explosionBase", "BASE EXPLOSION", "ARMY BASE / MODEL 270 / 6 SECOND FUSE", -1, -1, 1, Base},
	{"rainBlast", "RAIN + EXPLOSION", "LITTLE HAITI / RAIN AND SMOKE AT 22:00", 2, 22, 1, Haiti},
	{"fog", "FOG", "FORCE WEATHER 3 / CHECK DISTANT GEOMETRY", 3},
	{"storm", "HURRICANE", "FORCE WEATHER 5 / WIND AND RAIN", 5},
	{"noon", "SUNNY NOON", "12:00 / SUNNY WEATHER FOR A DAYLIGHT REFERENCE", 0, 12},
	{"night", "CLEAR NIGHT", "22:00 / CLEAR WEATHER FOR A NIGHT REFERENCE", 0, 22},
};

struct Trigger {
	const char *key, *label, *hint;
	int delayMs;
};
inline constexpr Trigger triggers[] = {
	{"frame900", "GAME FRAME 900", "GAME COUNTER LIKE PSP / WAITS FOR ARRIVAL", -1},
	{"5s", "AFTER 5 S", "5 GAME SECONDS AFTER ARRIVAL", 5000},
	{"10s", "AFTER 10 S", "10 GAME SECONDS AFTER ARRIVAL", 10000},
	{"30s", "AFTER 30 S", "30 GAME SECONDS AFTER ARRIVAL", 30000},
	{"tap", "TAP CENTER", "TAP THE CENTER ONCE WHEN THE OVERLAY SAYS READY", 0}
};
struct Direction { const char *key, *label; int degrees; };
inline constexpr Direction directions[] = {
	{"psp", "PSP DEFAULT", -1}, {"0", "0 DEG", 0}, {"45", "45 DEG", 45},
	{"90", "90 DEG", 90}, {"135", "135 DEG", 135}, {"180", "180 DEG", 180},
	{"225", "225 DEG", 225}, {"270", "270 DEG", 270}, {"315", "315 DEG", 315}
};

struct TestSetup {
	unsigned char preset = 0, place = 0, heading = 0, trigger = 0;
	bool series = false; // three minutes with every switch in turn instead of 20 seconds
	bool active() const { return place || preset; }
	bool operator==(const TestSetup &t) const
	{
		return preset == t.preset && place == t.place && heading == t.heading && trigger == t.trigger && series == t.series;
	}
	bool marked() const { return place == LastMark && !presets[preset].fixedPlace; }
	const Place &destination() const
	{
		if(marked()) return lastMark;
		const unsigned fixed = presets[preset].fixedPlace;
		return places[fixed ? fixed : (!place && preset ? unsigned(Haiti) : unsigned(place))];
	}
	int degrees() const
	{
		if(heading) return directions[heading].degrees;
		return presets[preset].fixedPlace == Base ? 0 : destination().heading;
	}
};

// High-bit Mark records are independent of the user's M1, M2, ... sequence.
enum TestEvent : unsigned {
	Arrived = 0x80000001u, BeginTest, Blast1, Blast2, Blast3, EndTest, CancelTest
};
void testEvent(TestEvent event, unsigned frame, unsigned gameMs);
void configureTest(const TestSetup &setup);
bool testTouch();
void savePoint(); // input thread (game): request capture on the next simulation update
void queuePoint(float x, float y, float z, int heading);
void flushPoint(); // trace worker
const char *testStatus();
}
