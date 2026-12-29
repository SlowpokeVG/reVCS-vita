#include "hud_draw.h"
#include "hud_input.h"
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <initializer_list>

using namespace revcs::trace;
using namespace revcs::trace::hud;
using namespace revcs::fps;

static void input()
{
	HudInput h;
	unsigned short touchButtons;
	const auto touch = [&](std::initializer_list<HudInput::Touch> points){
		touchButtons = 0;
		return h.touch(points.begin(), points.size(), touchButtons);
	};
	assert(touch({{1, 1200, 300}}) == HudInput::NextPage && touchButtons == 0);
	assert(touch({{1, 1400, 300}}) == HudInput::NoTap && touchButtons == 0);
	assert(touch({{1, 600, 300}}) == HudInput::NoTap && touchButtons == 0);
	assert(touch({}) == HudInput::NoTap && touchButtons == 0);
	assert(touch({{1, 1400, 300}}) == HudInput::NoTap && touchButtons == SKELPAD_R2);
	assert(touch({{1, 1410, 340}}) == HudInput::NoTap && touchButtons == SKELPAD_R2);
	assert(touch({{1, 1410, 590}, {2, 600, 300}}) == HudInput::NoTap && touchButtons == SKELPAD_L2);
	assert(touch({{2, 600, 300}, {1, 1410, 340}}) == HudInput::NoTap && touchButtons == SKELPAD_L2);
	assert(touch({{2, 900, 960}}) == HudInput::NoTap && touchButtons == 0);
	assert(touch({}) == HudInput::NoTap && touchButtons == 0);
	assert(touch({{2, 900, 960}, {4, 800, 300}}) == HudInput::NoTap && touchButtons == 0);
	assert(touch({{2, 900, 960}}) == HudInput::NoTap && touchButtons == 0);
	assert(touch({}) == HudInput::NoTap && touchButtons == 0);
	assert(touch({{2, 900, 960}}) == HudInput::TogglePage && touchButtons == 0);
	assert(touch({}) == HudInput::NoTap && touchButtons == 0);
	assert(touch({{3, -1, 300}}) == HudInput::NoTap && touchButtons == 0);
	unsigned vb = 100;
	auto press = [&](unsigned short before, unsigned after, bool mark = false){
		assert(h.buttons(before,vb++) == mark);
		assert(before == after);
	};
	constexpr unsigned sel = SKELPAD_SELECT, r = SKELPAD_R1, exit = sel | SKELPAD_START;
	press(sel, 0);
	press(sel | r, 0, true);
	for(int i=0; i<60; ++i) press(sel | r, 0);
	press(sel, 0);
	press(0, 0);
	press(sel | r | SKELPAD_UP, SKELPAD_UP, true);
	press(r, 0);
	press(0, 0);
	press(r, r);
	press(sel, 0);
	for(int i=0; i<4; ++i) press(0, sel);
	press(0, 0);
	press(exit | r, exit | r);
	press(exit, exit);
	press(0, 0);
	assert(next(Page::World) == Hidden && next(Hidden) == Compact);
	assert(!resources(Compact) && !resources(Hidden) && !resources(Hot));
	assert(resources(Gpu)==ResourceClocks && resources(Memory)==ResourceMemory && resources(Page::World)==ResourceWorld);
}

static State fixture()
{
	State h;
	h.fps = 37; h.marks = 2; h.picture = 98524; h.centis = 274613; h.vb = 170302;
	h.world = 1280; h.display = 3; h.elements = 294570;
	h.sampling = h.timers = true;
	h.meshes = 781; h.textures = 2024; h.textureBytes = 63550000; h.meshBytes = 17850000; h.shaders = 63;
	h.mem = {444,222,222,166, 17852,3218,1000, 17000,48000,4210,98304,771,12288,
	         75403,12597,88000,131072, 1204,20480,2240,8192,3865,8192,
	         81,140,33,100,96,720,42,32768,6};
	auto &s = h.system;
	s.period = 1000000;
	unsigned clocks[] = {876000,3000,184000,21000,60000,780000,940000};
	memcpy(s.clocks,clocks,sizeof(clocks));
	s.audio = 86;
	s.samples[Submit]=313; s.samples[WorldReplay]=149; s.samples[CityJoin]=132;
	s.samples[SkinBlend]=98; s.samples[Swap]=67; s.samples[PedDraw]=41;
	s.samples[Routes]=37; s.samples[Traffic]=20; s.samples[TraceHUD]=999;
	unsigned times[] = {6240,3920,860,1890,11030};
	unsigned draw[] = {315,1800,298,2334};
	for(int i=0; i<180; ++i){
		const unsigned us = i%29 == 0 ? 54000 : i%17 == 0 ? 38000 : i%7 == 0 ? 16400 : 21100+((i*89)%2700)+((i*897)%7919);
		h.add(us,i%4!=0,times,1300,318,65+i%13,1283,1097,294570,14,0,draw,{1,170,80,90,0});
	}
	return h;
}

// Optional PPM previews use the actual game geometry and nearest texture
// sampling. Check quad bounds and indices even without a preview directory.
static void preview(Batch &b, Page page, const char *dir)
{
	static std::uint32_t atlas[width*height], screen[544][960];
	makeAtlas(atlas);
	memset(screen, 61, sizeof(screen));
	for(unsigned i = 0; i<b.count; ++i){
		const auto *q = b.vertices+4*i;
		int x = lround((1+q[0].x)*480), y = lround((1-q[0].y)*272);
		int r = lround((1+q[3].x)*480), d = lround((1-q[3].y)*272);
		assert(8 <= x && x < r && r <= 564 && 8 <= y && y < d && d <= 412);
		assert(b.indices[i*6+5] == i*4+3);
		if(!dir) continue;
		for(int j=y; j<d; ++j)
			for(int k=x; k<r; ++k){
				int u = (q[0].u+(q[3].u-q[0].u)*(k-x+0.5)/(r-x))*width;
				int v = (q[0].v+(q[3].v-q[0].v)*(j-y+0.5)/(d-y))*height;
				assert(u>=0 && u<width && v>=0 && v<height);
				screen[j][k] = atlas[v*width+u];
			}
	}
	if(!dir || !page) return;
	char path[512];
	snprintf(path,sizeof(path),"%s/hud-%u.ppm",dir,unsigned(page));
	FILE *f = fopen(path,"wb");
	assert(f);
	fprintf(f,"P6\n960 544\n255\n");
	for(const auto &row : screen) for(auto rgb : row) fwrite(&rgb,3,1,f);
	fclose(f);
}

int main(int argc,char **argv)
{
	input();
	State h = fixture();
	assert(h.system.load(0)==88 && h.system.load(4)==94);
	assert(SystemWindow{}.load(0)==~0u);
	Ranking rank(h.system.samples);
	assert(rank.count==7 && rank.id[0]==Submit && rank.total==857);
	assert(h.window.avg(h.window.calls)==1283 && h.window.avg(h.window.setup)==613);
	assert(h.history.size==120 && h.history.at(25)==38000);
	auto p = h.history.summary();
	assert(p.peak==54000 && p.p95==38000 && p.slow==11);
	Batch b;
	for(unsigned i=0; i<PageCount; ++i){
		h.page = Page(i);
		Panel(b,h).draw(" TEST");
		assert(b.count < Batch::limit && bool(i) == bool(b.count));
		preview(b,h.page,argc>1?argv[1]:nullptr);
		State cold;
		cold.page = h.page;
		Panel(b,cold).draw("");
		preview(b,cold.page,nullptr);
	}
	h.pageTo(Hidden);
	assert(!h.history.size && !h.window.count && !h.pending.count);
	puts("Trace HUD: mark chord, touch ownership, sample ranking, frame history, pages and atlas bounds OK");
}
