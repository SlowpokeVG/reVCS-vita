// Fixed, opt-in test jobs for the Vita trace launcher. Run on simulation
// updates after the mission scripts, never on replay/interpolated pictures.
#ifdef REVCS_TRACE
#include "skel.h"
#include "commands.h"
#include "phase.h"
#include "trace_game.h"
#include "trace_tests.h"

namespace revcs::trace {
namespace {
constexpr int carModel = 270;
constexpr unsigned captureMs = 20000, seriesMs = 180000;
enum class Step { Off, Intro, Fade, Waiting, Measuring, Done, Cancelled };

struct Run {
	TestSetup setup;
	Step step = Step::Off;
	unsigned freeFrames = 0, startMs = 0, fuseMs = 0;
	bool sawIntro = false, tapped = false, capture = false;
	int cars[3] = {-1, -1, -1}; // generation-checked pool handles, never pointers across WAIT
	unsigned nextCar = 0;
};
Run run;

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

void teleport(CPlayerPed *player)
{
	const Place &p = run.setup.destination();
	// LOAD_SCENE and SET_CHAR_COORDINATES, including the -100 ground query.
	CTimer::Stop();
	CStreaming::LoadSceneCollision(CVector(p.x, p.y, p.z));
	CTimer::Update();
	CColStore::LoadCollision(CVector(p.x, p.y, p.z));
	// A mark already contains the entity's centre, not a ground height.
	SetCharCoordinates(nil, player, p.x, p.y, GetGroundZ(p.x, p.y, p.z), "TRACE", run.setup.marked());
	const int heading = run.setup.degrees();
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
	case Step::Intro:
	case Step::Fade: return " WAIT";
	case Step::Waiting: return triggers[run.setup.trigger].delayMs == 0 && !run.tapped ? " READY" : " WAIT";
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
		teleport(player);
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
	default: return;
	}
}
}
#endif
