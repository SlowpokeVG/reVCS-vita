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

// The cutscenes, in the order of the game's own list of them in MAIN.SCM
// (entry: the number in that list, INTRO is played by the first mission
// itself). Place, room and near clip come from that list while it runs.
// Hour and weather as the mission sets them before it plays the scene. Most
// set nothing: there it is whatever the player had, and noon and sunny here.
// Outfit 0 is the uniform, 1 what he wears since the end of the first three.
struct Cutscene {
	const char *name, *mission;
	unsigned char entry;
	unsigned char hour = 12, minute = 0, weather = 0, outfit = 1;
};
inline constexpr Cutscene cutscenes[] = {
	{"INTRO", "NEW GAME", 0},
	{"JERA1", "SOLDIER", 1, 6, 30, 4, 0},
	{"JERA2", "CLEANING HOUSE", 2, 12, 0, 0, 0},
	{"JERA3", "CONDUCT UNBECOMING", 3, 5, 30},
	{"PHILA1", "CHOLO VICTORY", 4},
	{"PHILA2", "BOOMSHINE BLOWOUT", 5},
	{"PHILA3", "TRUCK STOP", 6},
	{"PHILA4", "MARKED MEN", 7},
	{"MARA1", "SHAKEDOWN", 8},
	{"MARA2", "FEAR THE REPO", 9},
	{"MARA5", "GOT PROTECTION", 12},
	{"LOUA1", "WHEN FUNDAY COMES", 13},
	{"LOUA2", "TAKIN' OUT THE WHITE-TRASH", 14},
	{"LOUA3", "D.I.V.O.R.C.E.", 15},
	{"LANB1", "JIVE DRIVE", 16},
	{"LANB2", "THE AUDITION", 17, 0},
	{"LANB4", "CAUGHT AS AN ACT", 18},
	{"LANB5", "SNITCH HITCH", 19},
	{"LANB6", "FROM ZERO TO HERO", 20},
	{"UMBB1", "NICE PACKAGE", 21},
	{"UMBB2", "BALLS", 22},
	{"UMBB3", "PAPI DON'T SCREECH", 23},
	{"UMBB4", "HAVANA GOOD TIME", 24},
	{"BRYB1", "MONEY FOR NOTHING", 25},
	{"LANC1", "BRAWN OF THE DEAD", 28, 21},
	{"LANC3", "BLITZKRIEG", 30},
	{"LANC4", "TURN ON, TUNE IN, BUG OUT", 31},
	{"LANC5", "TAKING THE FALL", 32},
	{"LANC6", "WHITE LIES", 33},
	{"LANC8", "BLITZKRIEG STRIKES AGAIN", 35},
	{"LANC11B", "LIGHT MY PYRE", 37},
	{"LANC11A", "LIGHT MY PYRE / 2", 36},
	{"RENIC1", "ACCIDENTS WILL HAPPEN", 38},
	{"RENIC2", "THE COLONEL'S COKE", 39},
	{"RENIC3", "KILL PHIL", 40},
	{"RENIC4", "SAY CHEESE", 41},
	{"RENIC5", "KILL PHIL / PART 2", 42},
	{"RENIC6", "SO LONG SCHLONG", 43},
	{"RENIC7", "IN THE AIR TONIGHT", 44, 2},
	{"MENC1", "THE MUGSHOT LONGSHOT", 45},
	{"MENC2", "HOSTILE TAKEOVER", 46},
	{"MENC3", "UNFRIENDLY COMPETITION", 47},
	{"MENC5", "HIGH WIRE", 48},
	{"MENC6", "BURNING BRIDGES", 49},
	{"DIAC1", "STEAL THE DEAL", 50},
	{"DIAC2", "THE EXCHANGE", 51},
	{"DIAC3", "DOMO ARIGATO DOMESTOBOTO", 52},
	{"DIAC4", "OVER THE TOP", 53},
	{"DIAC5B", "LAST STAND", 55},
};
constexpr unsigned cutsceneCount = sizeof(cutscenes) / sizeof(cutscenes[0]);

// Where the stress test stands: Haiti has the most people, the other two are
// the views with the most to draw of all the streets of the city.
inline constexpr Place stressPlaces[] = {
	places[Haiti],
	{"oceandrive", "", 222.2f, -1312.5f, 10.6f, 10},
	{"vicebeach", "", 454.6f, -345.2f, 10.0f, 45},
};
constexpr unsigned stressCount = sizeof(stressPlaces) / sizeof(stressPlaces[0]);
// The marks SceneBegin and SceneEnd count the cutscenes and after them these
constexpr const char *sceneName(unsigned i)
{
	return i < cutsceneCount ? cutscenes[i].name : i < cutsceneCount + stressCount ? stressPlaces[i - cutsceneCount].key : "?";
}

struct TestSetup {
	enum Kind : unsigned char { Street, Scene, AllScenes, Stress };
	unsigned char preset = 0, place = 0, heading = 0, trigger = 0;
	bool series = false; // three minutes with every switch in turn instead of 20 seconds
	Kind kind = Street;
	unsigned char scene = 1; // Scene: index in cutscenes
	bool street() const { return kind == Street && (place || preset); }
	bool scenes() const { return kind == Scene || kind == AllScenes; }
	bool active() const { return kind != Street || place || preset; }
	bool operator==(const TestSetup &t) const
	{
		return kind == t.kind && (kind != Street || (preset == t.preset && place == t.place && heading == t.heading &&
		                                             trigger == t.trigger && series == t.series));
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
	Arrived = 0x80000001u, BeginTest, Blast1, Blast2, Blast3, EndTest, CancelTest,
	// Plus the index in cutscenes, of all scenes that the game plays
	SceneBegin = 0x80000100u, SceneEnd = 0x80000200u,
	Blast = 0x80000300u // plus how many before it, of the stress test
};
void testEvent(TestEvent event, unsigned frame, unsigned gameMs);
void configureTest(const TestSetup &setup);
bool testTouch();
void savePoint(); // input thread (game): request capture on the next simulation update
void queuePoint(float x, float y, float z, int heading);
void flushPoint(); // trace worker
const char *testStatus();
}
