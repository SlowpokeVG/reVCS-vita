#pragma once
#include "fps_overlay.h"
#include "hud_stats.h"

namespace revcs::trace::hud {
using namespace revcs::fps;

// Keep newlib's floating point formatter and its allocator out of the HUD.
struct Value {
	char s[16];
	explicit Value(unsigned n, unsigned scale = 1)
	{
		if(n == ~0u) strcpy(s, "--");
		else if(scale == 1) snprintf(s, sizeof(s), "%u", n);
		else{
			const unsigned t = unsigned((10ull * n + scale/2) / scale);
			snprintf(s, sizeof(s), "%u.%u", t/10, t%10);
		}
	}
};
inline Value ms(unsigned us) { return Value(us, 1000); }
inline Value mib(unsigned kib) { return Value(kib, 1024); }
inline Ink heat(unsigned pct) { return pct >= 90 ? Red : pct >= 75 ? Gold : Mint; }

class Panel {
	Batch &b;
	const State &h;
	const Frames &f;
	const Resources &m;

	void bar(int x, int y, int w, unsigned pct, Ink ink)
	{
		b.rect(x,y,w,8,Grid);
		if(pct != ~0u) b.rect(x,y,w*std::min(pct,100u)/100,8,ink);
	}

	void pair(int y, const char *a, unsigned left, const char *label, unsigned right)
	{
		b.text(22,y,Muted,a);
		b.print(154,y,Paper,"%6s MS", ms(f.avg(left)).s);
		b.text(304,y,Muted,label);
		b.print(424,y,Paper,"%6s MS", ms(f.avg(right)).s);
	}

	void graph()
	{
		const auto stats = h.history.summary();
		b.print(22,52,Paper,"AVG %s    P95 %s    MAX %s MS",
		        ms(stats.avg).s, ms(stats.p95).s, ms(stats.peak).s);
		for(int i=1; i<=3; ++i){
			b.rect(22,190-i*34,480,1,Grid);
			b.text(510,181-i*34,Muted,i == 1 ? "16.7" : i == 2 ? "33.4" : "50.1");
		}
		for(unsigned i=0; i<h.history.size; ++i){
			const unsigned t = h.history.at(i);
			const int height = std::clamp(int(std::min(t, 55000u)*34/16683),1,112);
			b.rect(22+4*(History::length-h.history.size+i),190-height,3,height,
			       t <= 16684 ? Mint : t <= 33367 ? Gold : Red);
		}
		b.print(22,201,Muted,"LAST %3u FRAMES",h.history.size);
		b.print(254,201,stats.slow ? Red : Mint,"%3u OVER 33.4 MS",stats.slow);
		b.print(478,201,Sky,"%2u TPS",f.tps());
		pair(237,"SWAP",f.swap,"SLEEP",f.sleep);
		b.print(22,267,Muted,"HUD CPU   %u US AVG    %u US PEAK",f.avg(f.hudUs),f.hudMax);
	}

	void cpu()
	{
		b.print(22,52,Paper,"CPU %s MHZ     BUS %s MHZ",Value(m.cpuMHz).s,Value(m.busMHz).s);
		const char *names[] = {"CORE 0","CORE 1","CORE 2","GAME","DISC","AUDIO","TRACE"};
		for(int i=0; i<7; ++i){
			const unsigned pct = h.system.load((i+4)%7);
			const int y = 87 + i*26 + (i >= 3 ? 12 : 0);
			b.text(22,y,Muted,names[i]);
			bar(134,y+5,314,pct,i < 3 ? Sky : heat(pct));
			b.print(480,y,Paper,"%4s%%",Value(pct).s);
		}
		b.text(22,292,Muted,"THREADS AS % OF ONE CORE");
	}

	void gpu()
	{
		b.print(22,52,Paper,"GPU %s MHZ     XBAR %s MHZ",Value(m.gpuMHz).s,Value(m.xbarMHz).s);
		b.text(22,86,Sky,"PER PRESENT");
		b.print(22,114,Paper,"%u DRAWS    %u DIRECT    %u INDICES",f.avg(f.calls),f.avg(f.direct),f.avg(f.indices));
		const unsigned pct = f.calls ? unsigned(100ull*f.direct/f.calls) : 0;
		bar(22,146,390,pct,Mint);
		b.print(432,141,Mint,"%3u%% FAST",pct);
		b.print(22,170,Muted,"TARGET BINDS %u     SHADERS %u / +%u",f.avg(f.targets),h.shaders,f.shaders);
		if(h.timers) pair(203,"CPU SETUP",f.setup,"SUBMIT",f.issue);
		else b.text(22,203,Gold,"MESH CPU TIMERS OFF / SEE DRAW TIMERS");
		pair(231,"REPLAY",f.stage[TimeReplay],"SWAP",f.swap);
		b.text(22,267,Muted,"SWAP INCLUDES PRESENT AND VSYNC WAIT");
	}

	void memory()
	{
		const auto pool = [&](int y, const char *label, unsigned left, unsigned total){
			const bool valid = total && total != ~0u && left <= total;
			const unsigned pct = valid ? unsigned(100ull*(total-left)/total) : ~0u;
			b.text(22,y,Muted,label);
			bar(148,y+5,132,pct,heat(pct));
			b.print(286,y,Paper,"%6s / %6s   %4s",mib(valid ? total-left : ~0u).s,
			        mib(total).s,mib(left).s);
		};
		b.text(22,52,Sky,"MIB          USED       USED /  TOTAL   FREE");
		pool(82,"NEWLIB",m.heapFree,m.heapTotal);
		pool(108,"MAIN",m.mainFree,m.mainTotal);
		pool(134,"SMALL",m.smallFree,m.smallTotal);
		pool(160,"LEVEL",m.levelFree,m.levelTotal);
		pool(194,"GL RAM",m.glRamFree,m.glRamTotal);
		pool(220,"GL VRAM",m.glVramFree,m.glVramTotal);
		pool(246,"GL PHY",m.glPhyFree,m.glPhyTotal);
		b.print(22,280,Paper,"TEXTURES %u / %s    MESHES %u / %s",
		        h.textures,mib(h.textureBytes/1024).s,h.meshes,mib(h.meshBytes/1024).s);
		b.print(22,307,Muted,"HEAP LIMIT %s    ALLOCATED %s",mib(m.heapLimit).s,mib(m.heapUsed).s);
		b.print(22,334,Muted,"FREE RAM %s   CDRAM %s   PHY %s",
		        mib(m.userFree).s,mib(m.cdramFree).s,mib(m.phyFree).s);
	}

	void hot()
	{
		const auto *bins = h.system.samples;
		Ranking rank(bins);
		if(!h.sampling) b.text(22,52,Gold,"SAMPLING OFF / ENABLE IN CORE");
		else if(!rank.total) b.text(22,52,Muted,"WAITING FOR SAMPLES");
		else b.print(22,52,Sky,"%u SAMPLES / %s S   WALL TIME INCL WAITS",
		             rank.total,Value(h.system.period,1000000).s);
		for(unsigned i=0; i<rank.count; ++i){
			const unsigned id = rank.id[i], share = 1000ull*bins[id]/rank.total;
			const int y = 82+25*i;
			const Ink ink = i == 0 ? Gold : Sky;
			b.text(22,y,Paper,phaseFunctions[id]);
			bar(312,y+5,130,share/10,ink);
			b.print(456,y,ink,"%6s%%",Value(share,10).s);
		}
		b.text(22,265,Muted,"MEAN MS / PRESENT    HUD SAMPLES EXCLUDED");
		pair(295,"GAME",f.stage[TimeGame],"SCENE",f.stage[TimeScene]);
		pair(319,"EFFECTS",f.stage[TimeEffects],"LINK",f.stage[TimeLink]);
		pair(343,"REPLAY",f.stage[TimeReplay],"SLEEP",f.sleep);
	}

	void world()
	{
		auto pool = [&](int y,const char *name,unsigned used,unsigned total){
			const unsigned pct = total && total != ~0u && used <= total ? 100*used/total : ~0u;
			b.text(22,y,Muted,name);
			bar(134,y+5,222,pct,heat(pct));
			b.print(370,y,Paper,"%6s / %5s",Value(used).s,Value(total).s);
		};
		pool(52,"PEDS",m.peds,m.pedLimit);
		pool(80,"VEHICLES",m.cars,m.carLimit);
		pool(108,"OBJECTS",m.objects,m.objectLimit);
		b.print(22,142,Sky,"SCRIPTS %s     STREAMING %s MIB",Value(m.scripts).s,mib(m.streamUsed).s);
		b.print(22,170,Muted,"REQUESTS %s       READS %u / %s S",Value(m.requests).s,f.io.reads,Value(f.duration,1000000).s);
		b.text(22,204,Muted,"MEAN WAIT PER PRESENT");
		pair(230,"DISC",f.io.disc,"SOUND",f.io.sound);
		pair(256,"MODELS",f.io.models,"TEXTURES",f.io.textures);
		b.print(22,290,h.system.late ? Gold : Paper,"AUDIO BLOCKS %u    LATE %u",h.system.audio,h.system.late);
	}

public:
	Panel(Batch &out, const State &state) : b(out), h(state), f(h.window.count?h.window:h.pending), m(h.mem) {}

	void draw(const char *status)
	{
		b.count = 0;
		if(h.page == Hidden) return;
		const bool compact = h.page == Compact;
		constexpr int height[] = {0,54,334,354,334,394,404,354};
		constexpr const char *title[] = {"","","FRAME TIME","CPU","GPU / DRAWS","MEMORY","HOT FUNCTIONS","WORLD / IO"};
		const int bottom = 8 + height[h.page];
		const char *warning = h.failed ? " ERR" : h.dropped ? " DROP" : "";
		b.rect(8,8,556,height[h.page],Night);
		b.rect(8,8,4,height[h.page],*warning ? Red : Mint);
		b.print(22,15,Mint,"FPS %2u",h.fps);
		if(compact){
			b.print(126,15,Paper,"W %u  D %u  E %u",h.world,h.display,h.elements);
			b.print(22,37,Muted,"VB %u  F %u  T %u.%02u",h.vb,h.picture,h.centis/100,h.centis%100);
			b.print(430,15,Gold,"M %u%s",h.marks,warning);
			b.text(430,37,Sky,status);
			return;
		}
		b.text(137,15,Paper,title[h.page]);
		b.print(344,15,Gold,"M %u%s%s",h.marks,status,warning);
		b.rect(22,41,528,1,Grid);
		switch(h.page){
		case Graph: graph(); break;
		case Cpu: cpu(); break;
		case Gpu: gpu(); break;
		case Memory: memory(); break;
		case Hot: hot(); break;
		case World: world(); break;
		default: break;
		}
		b.rect(22,bottom-37,528,1,Grid);
		b.print(22,bottom-28,Muted,"%u/7   TAP NEXT   LOW HIDE   SELECT + R MARK",unsigned(h.page));
	}
};
}
