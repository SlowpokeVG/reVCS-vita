// Fixed, opt-in test jobs for the Vita trace launcher. Run on simulation
// updates after the mission scripts, never on replay/interpolated pictures.
#if defined(REVCS_TRACE) && !defined(REVCS_RELEASE)
#include "skel.h"
#include "commands.h"
#include "phase.h"
#include "trace_game.h"
#include "trace_tests.h"

namespace revcs::trace {
volatile unsigned char testStick = 128;
namespace {
constexpr int carModel = 270;
constexpr unsigned captureMs = 20000, seriesMs = 180000;
constexpr unsigned firstScene = 2; // of all in a row: the start of a new game has shown INTRO and JERA1
enum class Step { Off, Intro, Fade, Waiting, Measuring, Mission, Scene, Stress, Done, Cancelled };

struct Run {
	TestSetup setup;
	Step step = Step::Off;
	unsigned freeFrames = 0, startMs = 0, fuseMs = 0;
	bool sawIntro = false, tapped = false, capture = false;
	int cars[3] = {-1, -1, -1}; // generation-checked pool handles, never pointers across WAIT
	unsigned nextCar = 0;
	unsigned stress = 0, blasts = 0; // which of stressPlaces, how many cars blown up
	bool settled = false;
	float aside = 0.0f; // degrees from the view of the place to that of the camera
	unsigned turnMs = 0;
	unsigned scene = 0; // index in cutscenes, in Step::Scene the one that is played
	int script = -1;    // the script that plays it
};
Run run;
int shownScene = -1; // the scene that runs, whoever started it

// Only launched peds are sampled. Drop a stale handle or a cancelled jump,
// and write one summary at the first grounded update after collision.
struct Jump {
	int handle;
	unsigned frame, previousMs;
	CVector start;
	float firstY, peak, simMs;
};
Jump jumps[4];
unsigned jumpCount;


void event(TestEvent id)
{
	testEvent(id, CTimer::GetFrameCounter(), CTimer::GetTimeInMilliseconds());
}

void teleport(CPlayerPed *player, const Place &p, int heading, bool absolute = false)
{
	// LOAD_SCENE and SET_CHAR_COORDINATES, including the -100 ground query.
	CTimer::Stop();
	CStreaming::LoadSceneCollision(CVector(p.x, p.y, p.z));
	CTimer::Update();
	CColStore::LoadCollision(CVector(p.x, p.y, p.z));
	// A mark already contains the entity's centre, not a ground height.
	SetCharCoordinates(nil, player, p.x, p.y, GetGroundZ(p.x, p.y, p.z), "TRACE", absolute);
	if(heading >= 0){
		const float angle = DEGTORAD(float(heading));
		if(CVehicle *vehicle = GetVehicleOfPed(player)) vehicle->SetHeading(angle);
		else {
			player->m_fRotationDest = player->m_fRotationCur = angle;
			player->SetHeading(angle);
		}
	}
	TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
	TheCamera.RestoreWithJumpCut();
	// Fade-in from fully black makes CCamera load the destination level
	// before CWorld processes the new position, including cross-island moves.
	TheCamera.Fade(0.0f, FADE_IN);
	const CVector &at = player->GetPosition();
	printf("test: %s at %.2f %.2f %.2f heading %d level %d\n", p.key, at.x, at.y, at.z, heading, int(CGame::currLevel));
}

// Same model and ground-relative positions as tools/host_run/overdraw.sh.
// Load synchronously, then rely on the cars' own model references, without
// taking ownership of another script's model or writing into its variables.
bool spawnCars(const Preset &preset)
{
	if(!CModelInfo::IsCarModel(carModel)) return false;
	CStreaming::RequestModel(carModel, STREAMFLAGS_DEPENDENCY | STREAMFLAGS_NOFADE, "TRACE");
	CTimer::Stop();
	CStreaming::LoadAllRequestedModels(false);
	CTimer::Update();
	if(!CStreaming::HasModelLoaded(carModel) || !CModelInfo::GetModelInfo(carModel)->GetColModel() ||
	   CPools::GetVehiclePool()->GetNoOfFreeSpaces() < int(preset.cars)) return false;

	struct Point { float x, y; };
	constexpr Point haiti[] = {{-786.9f, -26.5f}, {-791.9f, -24.0f}, {-786.0f, -33.0f}};
	constexpr Point base = {-1614.15f, -125.8f};
	for(unsigned i = 0; i < preset.cars; ++i){
		const Point &pos = preset.fixedPlace == Base ? base : haiti[i];
		CAutomobile *car = new CAutomobile(carModel, MISSION_VEHICLE);
		if(!car) return false;
		PlaceScriptCar(nil, car, pos.x, pos.y, -100.0f);
		run.cars[i] = CPools::GetVehiclePool()->GetIndex(car);
	}
	run.fuseMs = CTimer::GetTimeInMilliseconds();
	return true;
}

CVehicle *testCar(int handle)
{
	CVehicle *car = CPools::GetVehiclePool()->GetAt(handle);
	return car && car->GetModelIndex() == carModel && car->VehicleCreatedBy == MISSION_VEHICLE ? car : nil;
}

void explodeNext()
{
	const unsigned i = run.nextCar++;
	CVehicle *car = testCar(run.cars[i]);
	run.cars[i] = -1;
	if(!car){
		printf("test: missing car %u before explosion\n", i+1);
		cancelTest();
		return;
	}
	event(TestEvent(Blast1 + i));
	if(car->GetStatus() != STATUS_WRECKED){
		car->bCanBeDamaged = true;
		car->BlowUpCar(nil, false);
	}else printf("test: car %u already wrecked by chain reaction\n", i+1);
	CTheScripts::CleanUpThisVehicle(car);
	run.fuseMs = CTimer::GetTimeInMilliseconds();
}

// The stress test: at night in the rain at the places where a picture of the
// city has the most to draw, more people and cars than the game ever lets in,
// a car blown up every few seconds, and a camera that never stands still.
constexpr unsigned settleMs = 10000, stressMs = 60000, blastMs = 4000;
constexpr int gamePeds = 25, gameCars = 16, stressPeds = 45, stressCars = 30; // the pools have 70 and 40
constexpr int lookAround = 58, swing = 45; // how far the stick is pushed, and the camera to both sides of the view of the place

void stressPlayer(CPlayerPed *player, bool on)
{
	player->bBulletProof = player->bFireProof = player->bCollisionProof = player->bMeleeProof = player->bExplosionProof = on;
	player->bIsFrozen = on;
}

void stress(bool on)
{
	CPopulation::PedDensityMultiplier = on ? 25.0f : 1.0f; // a heavy rain leaves a fifth of the people
	CCarCtrl::CarDensityMultiplier = on ? 4.0f : 1.0f;
	CPopulation::MaxNumberOfPedsInUse = on ? stressPeds : gamePeds;
	CCarCtrl::MaxNumberOfCarsInUse = on ? stressCars : gameCars;
	testStick = on ? 128 + lookAround : 128;
	if(CPlayerPed *player = FindPlayerPed()) stressPlayer(player, on);
	if(on){
		CClock::SetGameClock(22, 0);
		CWeather::ForceWeatherNow(2);
	}else CWeather::ReleaseWeather();
}

void arriveStress(CPlayerPed *player)
{
	const Place &place = stressPlaces[run.stress];
	teleport(player, place, place.heading);
	stress(true);
	run.settled = false;
	run.startMs = CTimer::GetTimeInMilliseconds();
	run.step = Step::Stress;
}

// Degrees from the view of the place to where this vector points, to the left
float aside(const CVector &v)
{
	float angle = RADTODEG(atan2f(-v.x, v.y)) - stressPlaces[run.stress].heading;
	while(angle > 180.0f) angle -= 360.0f;
	while(angle < -180.0f) angle += 360.0f;
	return angle;
}

// To and fro, so that the street with the most to draw stays in the picture.
// Which side the stick turns to is up to the settings of the player.
void lookOver(unsigned now)
{
	const float angle = Abs(aside(TheCamera.GetForward()));
	if(angle > swing && angle > run.aside && now - run.turnMs > 600){
		testStick = 256 - testStick;
		run.turnMs = now;
	}
	run.aside = angle;
}

// The nearest car in view that is not so near that the smoke is all there is to see
void blowOne(CPlayerPed *player)
{
	CVehicle *best = nil;
	float bestDistance = 45.0f;
	auto *pool = CPools::GetVehiclePool();
	for(int i = pool->GetSize() - 1; i >= 0; --i){
		CVehicle *car = pool->GetSlot(i);
		if(!car || !car->IsCar() || car->GetStatus() == STATUS_WRECKED || car == player->m_pMyVehicle) continue;
		const float distance = (car->GetPosition() - player->GetPosition()).Magnitude();
		if(distance < 9.0f || distance > bestDistance || Abs(aside(car->GetPosition() - player->GetPosition())) > swing + 20) continue;
		best = car;
		bestDistance = distance;
	}
	if(!best) return; // the next one drives by soon
	event(TestEvent(Blast + run.blasts++));
	best->bCanBeDamaged = true;
	best->BlowUpCar(nil, false);
}

// Functions of MAIN.SCM as it is on SLUS-21590, called by address. The game
// has a list of its cutscenes and one function that plays entry n of it: the
// room put into its building, near clip, fades, subtitles, all that. The
// missions call it, and so does a viewer that is still in the game's script.
constexpr int mainScript = 248547, sceneList = 143257, playScene = 147767, wearOutfit = 33928, fadeIn = 35111;
constexpr int playerChar = 677; // global variable: the player's handle

// A script of our own behind the space of the missions (CTheScripts::Init)
struct Bytes {
	unsigned char data[traceScriptSize], *at = data;
	void put(int value) { *at++ = value; }
	void command(int op) { put(op & 0xFF); put(op >> 8); }
	void number(int value) { put(6); memcpy(at, &value, 4); at += 4; }
	void local(int i) { put(13 + i); }
	void global(int i) { put(205 + (i >> 8)); put(i & 0xFF); }
	void call(int address, int in, int out, int locals)
	{
		command(0x37B); put(in); put(out); put(locals);
		number(address);
	}
};

int startScene(const Cutscene &scene)
{
	const auto *play = &CTheScripts::ScriptSpace[playScene]; // begins with the call of another one
	if(CTheScripts::MainScriptSize != mainScript || play[0] != 0x7B || play[1] != 0x03) return -1;
	enum { Building, Name, X, Y, Z, Mission, NearClip, Unknown, Area, Locals };
	Bytes b;
	b.call(sceneList, 1, Locals, Locals);
	b.number(scene.entry);
	for(int i = 0; i < Locals; ++i) b.local(i);
	b.command(0x33A); b.local(Mission); // LOAD_MISSION_TEXT: the subtitles
	b.call(wearOutfit, 2, 0, Locals);
	b.number(scene.outfit); b.number(0);
	b.command(0x253); b.local(X); b.local(Y); b.local(Z); // LOAD_SCENE
	b.command(0x44); b.global(playerChar); b.local(X); b.local(Y); b.local(Z); // SET_CHAR_COORDINATES
	b.call(playScene, 1, 0, Locals);
	b.number(scene.entry);
	b.call(fadeIn, 0, 0, Locals); // the missions do that themselves
	b.command(0x23); // TERMINATE_THIS_SCRIPT
	const int ip = CTheScripts::MainScriptSize + CTheScripts::MissionScriptSize;
	memcpy(&CTheScripts::ScriptSpace[ip], b.data, b.at - b.data);
	return CTheScripts::StartNewScript(ip)->m_nId;
}

bool scriptRuns(int id)
{
	for(CRunningScript *s = CTheScripts::pActiveScripts; s; s = s->GetNext())
		if(s->m_nId == id) return true;
	return false;
}

// Marks for all cutscenes of a run, whoever plays them
void sampleScene()
{
	auto *cs = CCutsceneMgr::Instance();
	int now = -1;
	if(cs && cs->IsRunning())
		for(unsigned i = 0; i < cutsceneCount && now < 0; ++i)
			if(!CGeneral::faststricmp(cs->GetCutsceneName(), cutscenes[i].name)) now = i;
	if(now == shownScene) return;
	if(shownScene >= 0) event(TestEvent(SceneEnd + shownScene));
	shownScene = now;
	if(now < 0) return;
	event(TestEvent(SceneBegin + now));
	int hour = CClock::GetHours(), minute = CClock::GetMinutes();
	const CVector &at = FindPlayerCoors();
	printf("scene: %s %02d:%02d weather %d area %d player at %.2f %.2f %.2f\n", cutscenes[now].name, hour, minute,
	       int(CWeather::NewWeatherType), int(CGame::currArea), at.x, at.y, at.z);
}

bool scriptedIntro()
{
	return TheCamera.m_WideScreenOn || (CPad::GetPad(0)->DisablePlayerControls &
	                                    (PLAYERCONTROL_PLAYERINFO | PLAYERCONTROL_CUTSCENE));
}

bool freePlay(CPlayerPed *player)
{
	auto *cs = CCutsceneMgr::Instance();
	return CGame::currArea == AREA_MAIN_MAP && player && cs && !cs->IsRunning() && !cs->IsCutsceneProcessing() &&
	       !scriptedIntro() && !player->DyingOrDead();
}

void capturePoint(unsigned frame)
{
	REVCS_PHASE(TraceHUD);
	if(frame < 30 || !freePlay(FindPlayerPed()) || TheCamera.GetScreenFadeStatus() != FADE_0){
		printf("trace: frame %u marker only, no outdoor player position\n", frame);
		return;
	}
	// Use the vehicle's transform if seated, just as SET_CHAR_COORDINATES does.
	CEntity *entity = FindPlayerEntity();
	const CVector &at = entity->GetPosition();
	const float angle = RADTODEG(entity->GetHeading());
	if(!(angle >= -181.0f && angle <= 181.0f)) return;
	const int heading = int(angle + 360.5f) % 360;
	printf("trace: frame %u mark %.3f %.3f %.3f heading %d\n", frame, at.x, at.y, at.z, heading);
	queuePoint(at.x, at.y, at.z, heading);
}
} // namespace

void beginJump(CPed *ped)
{
	const int handle = CPools::GetPedRef(ped);
	if(handle < 0) return;
	unsigned i = 0;
	while(i < jumpCount && jumps[i].handle != handle) ++i;
	if(i == sizeof(jumps)/sizeof(*jumps)) return;
	if(i == jumpCount) ++jumpCount;
	jumps[i] = {handle, CTimer::GetFrameCounter(), CTimer::GetPreviousTimeInMilliseconds(),
	            ped->GetPosition(), 0.0f, 0.0f, 0.0f};
}

void sampleJumps()
{
	for(unsigned i = 0; i < jumpCount; ){
		Jump &j = jumps[i];
		CPed *ped = CPools::GetPed(j.handle);
		const unsigned frames = CTimer::GetFrameCounter() - j.frame + 1;
		if(ped && frames <= 600 && !ped->bIsInWater && !ped->m_attachedTo){
			const CVector delta = ped->GetPosition() - j.start;
			if(frames == 1) j.firstY = ped->GetMoveSpeed().y;
			if(delta.z > j.peak) j.peak = delta.z;
			j.simMs += CTimer::GetTimeStepInMillisecondsF();
			if(!ped->bIsStanding && (ped->bIsInTheAir || ped->bIsLanding)){
				++i;
				continue;
			}
			if(ped->bIsStanding)
				printf("jump: ped=%d player=%d fix=%d frame=%u steps=%u simMs=%.1f gameMs=%u firstVy=%.4f start=%.3f,%.3f,%.3f delta=%.3f,%.3f,%.3f xy=%.3f peak=%.3f\n",
				       j.handle, int(ped->IsPlayer()), int(CTimer::IsFrameRateFixEnabled()), j.frame, frames,
				       j.simMs, CTimer::GetTimeInMilliseconds() - j.previousMs,
				       j.firstY, j.start.x, j.start.y, j.start.z, delta.x, delta.y, delta.z,
				       delta.Magnitude2D(), j.peak);
		}
		jumps[i] = jumps[--jumpCount];
	}
}

void configureTest(const TestSetup &setup)
{
	run = {};
	run.setup = setup;
	if(setup.active()) run.step = Step::Intro;
}

bool testIntro() { return run.step == Step::Intro; }

// Some of the intro runs in the mission script with IsRunning() false.
// Like the PSP launcher, send a short CROSS pulse once per second. Both
// skippable WAITs and actual cutscenes consume the normal rising edge.
void skipIntro()
{
	if(run.setup.kind == TestSetup::AllScenes) return; // it begins with the ones of the start
	if(CTimer::GetTimeInMillisecondsPauseMode() % 1000 >= 150) return;
	if(CGame::currArea == AREA_MAIN_MAP && !CCutsceneMgr::Instance()->IsRunning() && !scriptedIntro()) return;
	auto *pad = CPad::GetPad(0);
	if(!pad->NewState.Start && !pad->NewState.Select) pad->NewState.Cross = 255;
}

void cancelTest()
{
	jumpCount = 0;
	run.capture = false;
	if(run.step == Step::Off || run.step == Step::Done || run.step == Step::Cancelled) return;
	for(int handle : run.cars)
		if(handle >= 0) CTheScripts::CleanUpThisVehicle(testCar(handle));
	if(run.step == Step::Stress) stress(false);
	run.step = Step::Cancelled;
	event(CancelTest);
}

void savePoint()
{
	// Input is also polled during loads and interpolated pictures. Only
	// inspect the player on the game thread after the scripts have run.
	run.capture = true;
}

bool testTouch()
{
	if(run.step != Step::Waiting || triggers[run.setup.trigger].delayMs != 0 || run.tapped) return false;
	run.tapped = true;
	return true;
}

const char *testStatus()
{
	switch(run.step){
	case Step::Mission: return " WAIT";
	case Step::Scene: {
		static char text[24];
		snprintf(text, sizeof(text), " %s %u/%u", cutscenes[run.scene].name, run.scene + 1, cutsceneCount);
		return text;
	}
	case Step::Intro:
	case Step::Fade: return " WAIT";
	case Step::Waiting: return triggers[run.setup.trigger].delayMs == 0 && !run.tapped ? " READY" : " WAIT";
	case Step::Stress:
	case Step::Measuring: return " TEST";
	case Step::Done: return " DONE";
	case Step::Cancelled: return " STOP";
	default: return "";
	}
}

void processTest()
{
	const unsigned frame = CTimer::GetFrameCounter();
	if(run.capture){
		run.capture = false;
		capturePoint(frame);
	}
	sampleScene();
	const unsigned now = CTimer::GetTimeInMilliseconds();
	const auto &preset = presets[run.setup.preset];
	switch(run.step){
	case Step::Intro: {
		// Like PSP START AT: brief returns to area 0 during the intro do
		// not count. Allow builds without intro movies after frame 600.
		auto *player = FindPlayerPed();
		if(CGame::currArea != AREA_MAIN_MAP || CCutsceneMgr::Instance()->IsRunning())
			run.sawIntro = true;
		run.freeFrames = freePlay(player) ? run.freeFrames + 1 : 0;
		if(run.freeFrames < 30 || (!run.sawIntro && frame < 600) ||
		   TheCamera.GetScreenFadeStatus() != FADE_0) return;
		TheCamera.Fade(0.0f, FADE_OUT);
		run.step = Step::Fade;
		return;
	}
	case Step::Fade: {
		auto *player = FindPlayerPed();
		if(!freePlay(player) || TheCamera.GetScreenFadeStatus() != FADE_2){
			TheCamera.Fade(0.0f, FADE_IN);
			cancelTest();
			return;
		}
		if(run.setup.scenes()){
			// The first mission still runs. It would talk into the scenes and
			// look after its own people and cars
			run.scene = run.setup.kind == TestSetup::Scene ? run.setup.scene : firstScene;
			run.step = Step::Mission;
			event(BeginTest);
			return;
		}
		if(run.setup.kind == TestSetup::Stress){
			arriveStress(player);
			event(BeginTest);
			return;
		}
		teleport(player, run.setup.destination(), run.setup.degrees(), run.setup.marked());
		run.startMs = CTimer::GetTimeInMilliseconds();
		run.step = Step::Waiting;
		event(Arrived);
		return;
	}
	case Step::Waiting: {
		const int delay = triggers[run.setup.trigger].delayMs;
		if(delay < 0 && frame < 900) return;
		if(delay == 0 && !run.tapped) return;
		if(delay > 0 && now - run.startMs < unsigned(delay)) return;
		if(!freePlay(FindPlayerPed()) || TheCamera.GetScreenFadeStatus() != FADE_0) return;
		run.step = Step::Measuring;
		run.startMs = now;
		event(BeginTest);
		if(preset.hour >= 0) CClock::SetGameClock(preset.hour, 0);
		if(preset.weather >= 0) CWeather::ForceWeatherNow(preset.weather);
		if(preset.cars && !spawnCars(preset)){
			printf("test: cannot load model 270 or allocate test cars\n");
			cancelTest();
		}
		return;
	}
	case Step::Measuring:
		if(run.nextCar < preset.cars && now - run.fuseMs >= (run.nextCar ? 300u : 6000u)){
			explodeNext();
			return;
		}
		if(now - run.startMs >= (run.setup.series ? seriesMs : captureMs)){
			run.step = Step::Done;
			event(EndTest);
		}
		return;
	case Step::Mission: {
		if(CTheScripts::bAlreadyRunningAMissionScript){
			if(!CTheScripts::FailCurrentMission) CTheScripts::FailCurrentMission = 2;
			return;
		}
		const Cutscene &scene = cutscenes[run.scene];
		CClock::SetGameClock(scene.hour, scene.minute);
		CWeather::ForceWeatherNow(scene.weather);
		run.script = startScene(scene);
		if(run.script < 0){
			printf("test: this MAIN.SCM is not that of SLUS-21590, no cutscenes\n");
			TheCamera.Fade(0.0f, FADE_IN);
			cancelTest();
		}else run.step = Step::Scene;
		return;
	}
	case Step::Stress: {
		CPlayerPed *player = FindPlayerPed();
		if(!player || player->DyingOrDead()){
			cancelTest();
			return;
		}
		const unsigned mark = cutsceneCount + run.stress, since = now - run.startMs;
		if(!run.settled){
			if(since < settleMs || TheCamera.GetScreenFadeStatus() != FADE_0) return;
			run.settled = true;
			run.startMs = run.fuseMs = now;
			event(TestEvent(SceneBegin + mark));
			return;
		}
		lookOver(now);
		if(now - run.fuseMs >= blastMs){
			run.fuseMs = now;
			blowOne(player);
		}
		if(since < stressMs) return;
		event(TestEvent(SceneEnd + mark));
		printf("test: %d people, %d cars, %u blown up so far\n", int(CPools::GetPedPool()->GetNoOfUsedSpaces()),
		       int(CPools::GetVehiclePool()->GetNoOfUsedSpaces()), run.blasts);
		if(++run.stress < stressCount){
			TheCamera.Fade(0.0f, FADE_OUT);
			arriveStress(player);
			return;
		}
		stress(false);
		run.step = Step::Done;
		event(EndTest);
		return;
	}
	case Step::Scene:
		if(scriptRuns(run.script)) return;
		if(run.setup.kind == TestSetup::AllScenes && ++run.scene < cutsceneCount){
			TheCamera.Fade(0.0f, FADE_OUT);
			run.step = Step::Mission;
			return;
		}
		run.step = Step::Done;
		event(EndTest);
		return;
	default: return;
	}
}
}
#endif
