#include <cstdio>
#include <cmath>
#include <cstring>
#include <cstdlib>
#undef NULL
#include "Replay.cpp"
#include "DirectCity.cpp"
#include <cassert>
unsigned revcs::trace::current[revcs::trace::Sides] = {revcs::trace::Game, revcs::trace::DrawIdle};
revcs::draw::StackRange revcs::draw::stack;
int probes;
cVuMatrix::cVuMatrix(){}
cVuMatrix &cVuMatrix::operator=(const cVuMatrix &src){ memcpy(this,&src,sizeof(*this)); return *this; }
// Of the join with pages, which this test does not have
void cVuMatrix::SetIdentity(){ abort(); }
CVuVector::CVuVector(float, float, float, float){ abort(); }
namespace gfx {
Half *RoomForWorldIndices(Word){ abort(); }
Mesh *MakeWorldIndices(Half *, Word){ abort(); }
}
int CityNumPages(){ return 0; }
bool CityFindPlace(sCityPlace *, gfx::Mesh *, const cVuMatrix &, const CVuVector &){ probes++; return false; }
const cVuMatrix& GetWorldMatrix(){ static cVuMatrix m; return m; }
static float cameraWidth;
void GetView(sView *view){view->width = cameraWidth;}
uint32 GetCameraSerial(){	// a number for each camera, as in Display.cpp
	static float known[8]; static uint32 num;
	for(uint32 i = 0; i < num; i++) if(known[i] == cameraWidth) return i + 1;
	known[num++] = cameraWidth;
	return num;
}
namespace gfx {
bool IsSimple(){ return true; }
TickNeeds::TickNeeds() {}
int FindBase(const State &, Word, const Constants &){ return 1; }
bool JoinRange(Range *, const Range &){ return false; }
void GetSurfaceSize(const Surface *, Word *w, Word *h){ *w=960; *h=544; }
void GetLookConstants(float (*rows)[4], const State &, const Constants &c){ memset(rows, 0, sizeof(float)*4*CITY_ROWS); rows[0][0]=2; rows[1][0]=5; rows[5][0]=c.fogScale; }
}
static std::vector<int> emitted;
static std::vector<uint16> uploaded;
static bool ready = true, indexRoom = true;
static int pageNumber;
static uint16 sourceIndices[] = {0, 1, 2, 3, 4, 5};
static bool solidRange = true, layered;
bool revcs::trace::experiments[revcs::trace::ExperimentCount] = {};
unsigned revcs::trace::hits[revcs::trace::Sides][revcs::trace::ExperimentCount] = {};
uint32 CityTick(){ return 7; }
bool CityFindDirectPlace(sCityPlace *at, gfx::Mesh *mesh, const cVuMatrix &, const CVuVector &)
{
	if(!ready) return false;
	at->page = pageNumber;
	at->first = (uintptr)mesh * 10;
	at->indices = sourceIndices;
	return true;
}
gfx::Mesh *CityPage(int32, float *origin)
{
	memset(origin, 0, 3*sizeof(float));
	return nullptr;
}
void GetScreenMatrix(cVuMatrix *m, const sView &){ memset((void*)m, 0, sizeof(*m)); }
namespace gfx {
Range GetRange(State *, Word, const Constants &, Mesh *, Word part)
{
	Range r{};
	r.firstIndex = part * 3;
	r.numIndices = 3;
	r.solid = solidRange;
	r.layer = layered;
	return r;
}
int MakeLook(const State &s, Word, const Constants &, const Mesh *, bool){ return s.clamp; }
int CityCommand(const State &s, Word stages, const Constants &c, Mesh *mesh, Word, bool full)
{
	return MakeLook(s, stages, c, mesh, full);
}
bool IsSingleOpaqueCityLook(int n){return n >= 0;}
void InvalidateCityUniforms(){}
Half *ReserveDirectWorldIndices(Word n)
{
	if(!indexRoom) return nullptr;
	uploaded.resize(n);
	return uploaded.data();
}
void DrawLookOfPage(int look, const float *, const float (*)[4], Mesh *, Word first, Word n)
{
	assert(first+n <= uploaded.size());
	emitted.push_back(look);
}
void DrawMesh(const State &, Word, const Constants &, Mesh *mesh, Word){ emitted.push_back(-(int)(uintptr)mesh); }
}

// Drive the same entry point that world strips call on the console.
static gfx::Constants stripConstants{};
static gfx::State stripState{};
static sShaderStages stripStages{};
cShader *GetCurrentShader(){ return nullptr; }
sShaderStages GetShaderStages(const cShader *){ return stripStages; }
void FillConstants(gfx::Constants *c, const sShaderStages &){ *c = stripConstants; }
gfx::State MakeGfxState(int32, uint32){ return stripState; }
uint32 GetPrimitiveBits(int32){ return 0; }
void DrawMeshPart(gfx::Mesh *mesh, uint32){ emitted.push_back(-(int)(uintptr)mesh); }

static void TestDirectCity(bool batching)
{
	gRecording = false;
	assert(!DirectCityPassEnabled());
	revcs::trace::experiments[revcs::trace::CityMerge] = true;
	assert(DirectCityPassEnabled() == batching);
	gRecording = true;
	assert(!DirectCityPassEnabled());
	gRecording = false;
	gfx::State s{};
	s.target = (gfx::Surface*)1;
	gfx::Constants c{};
	for(int i=0; i<3; i++){
		c.positionScale[i] = 2.0f/65535;
		c.positionOffset[i] = c.positionScale[i]*32768-1;
	}
	c.toScreen[15] = 1;
	auto queue = [&](int look, int mesh, int x, int part = 0){
		s.clamp = look;
		c.toScreen[12] = x;
		return QueueDirectCity(s, 0, c, (gfx::Mesh*)(uintptr)mesh, part);
	};
	auto finish = [&](std::vector<int> expected, unsigned folds){
		FlushDirectCity();
		assert(emitted == expected);
		assert(revcs::trace::hits[0][revcs::trace::CityMerge] == folds);
		emitted.clear();
		uploaded.clear();
		revcs::trace::hits[0][revcs::trace::CityMerge] = 0;
	};
	assert(queue(1,1,0) && queue(2,2,100) && queue(1,3,0));
	FlushDirectCity();
	assert(emitted == std::vector<int>({1,-2}));
	assert(uploaded == std::vector<uint16>({10,11,12,30,31,32}));
	assert(revcs::trace::hits[0][revcs::trace::CityMerge] == 1);
	emitted.clear(); uploaded.clear(); revcs::trace::hits[0][revcs::trace::CityMerge] = 0;
	assert(queue(1,1,0) && queue(2,2,1) && queue(1,3,0));
	finish({-1,-2,-3}, 0); // potentially shared pixels preserve submission order
	assert(queue(1,1,0) && queue(2,2,100));
	assert(!gDirectGroups[0].boundsReady && !gDirectGroups[1].boundsReady);
	assert(queue(1,3,0) && gDirectGroups[1].boundsReady);
	assert(queue(2,4,0) && !gDirectGroups[1].boundsReady);
	assert(queue(1,5,0));
	finish({1,2,-5}, 2); // a newly extended group covers the previous gap
	assert(queue(1,1,0,0) && queue(1,1,0,1));
	finish({-1,-1}, 0); // contiguous ranges already join in ordinary DrawMesh
	assert(queue(1,1,0));
	c.fogScale = 2;
	assert(queue(1,3,0));
	finish({-1,-3}, 0);
	assert(queue(1,1,0));
	pageNumber++;
	assert(queue(1,3,0));
	finish({-1,-3}, 0);
	ready = false;
	assert(!queue(1,1,0)); // missing page stays on the immediate path
	ready = true;
	layered = true;
	assert(!queue(1,1,0));
	layered = false;
	solidRange = false;
	assert(!queue(1,1,0));
	solidRange = true;
	s.test = 5<<1 | 1; // partial alpha test
	assert(!queue(1,1,0));
	s.test = 1<<14;
	assert(!queue(1,1,0));
	s.test = 0;
	c.toScreen[15] = -1;
	assert(queue(1,1,0) && queue(2,2,2000) && queue(1,3,0));
	finish({-1,-2,-3}, 0); // near-plane crossings never move past another look
	c.toScreen[15] = 1;
	assert(queue(1,1,0) && queue(2,2,100) && queue(1,3,0));
	indexRoom = false;
	finish({-1,-2,-3}, 0); // full arena: fall back in original input order
	assert(gDirectUploads == MAX_DIRECT_UPLOADS);

	DirectCityStartTick();
	indexRoom = true;
	stripConstants = c;
	stripState = s;
	stripState.clamp = 3;
	SetDirectCityModel(true);
	DrawDirectCityStrip((gfx::Mesh*)1, 0, true);
	ready = false;
	DrawDirectCityStrip((gfx::Mesh*)2, 0, true);
	ready = true;
	DrawDirectCityStrip((gfx::Mesh*)3, 0, true);
	SetDirectCityModel(false);
	finish({-1,-2,-3}, 0); // a page miss forms a hard group boundary
	SetDirectCityModel(true);
	DrawDirectCityStrip((gfx::Mesh*)1, 0, true);
	DrawDirectCityStrip((gfx::Mesh*)2, 0, true);
	DrawDirectCityStrip((gfx::Mesh*)3, 0, false);
	SetDirectCityModel(false);
	finish({3,-3}, 1); // decal draw follows flush
	SetDirectCityModel(true);
	DrawDirectCityStrip((gfx::Mesh*)1, 0, true);
	DrawDirectCityStrip((gfx::Mesh*)2, 0, true);
	gDirectUploads = MAX_DIRECT_UPLOADS - 1;
	cameraWidth += 1;
	DrawDirectCityStrip((gfx::Mesh*)3, 0, true);
	DrawDirectCityStrip((gfx::Mesh*)4, 0, true);
	SetDirectCityModel(false);
	finish({3,-3,-4}, 1); // view-triggered final upload precedes fresh-view native draws
}

int main(int argc,char **argv){
  bool enabled = atoi(argv[1]) != 0;
  assert(CityBatching()==enabled);
  setenv("VCS_TRACE_CITY",enabled?"0":"1",1);
  assert(CityBatching()==enabled);
  gfx::State state{};
  gfx::Constants constants{};
  gRecording = true;
  sCityStart start{};
  assert(StartCity(&start,state,0,constants));
  assert(gRun.any == enabled);
  gfx::Range r{}; r.numIndices=3; r.low[0]=-1; r.high[0]=9;
  AddCity(nullptr,r,1,start);
  AddCity(nullptr,r,2,start);
  assert(probes==(int)enabled);
  gNew->pages.clear(); // of AskGame: there are none
  GetBoxes(*gNew);
  assert(!StartJoin(*gNew)); // no pages: the commands stay as they are
  assert(revcs::trace::phase()==revcs::trace::Game);
  assert(gNew->drawn.size()==2);
  for(int i=0;i<2;i++){
    assert(gNew->drawn[i].kind==DRAW_CITY && gNew->drawn[i].index==(unsigned)i);
    const sCityDraw &d = gNew->city[i];
    assert(d.centre[0]==13 && d.half[0]==10 && d.at.page<0);
  }
  TestDirectCity(enabled);
}
