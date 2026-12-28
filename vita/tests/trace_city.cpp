#include <cstdio>
#include <cmath>
#include <cstring>
#include <cstdlib>
#undef NULL
#include "Replay.cpp"
#include <cassert>
unsigned revcs::trace::current = revcs::trace::Game;
int probes;
cVuMatrix::cVuMatrix(){}
cVuMatrix &cVuMatrix::operator=(const cVuMatrix &src){ memcpy(this,&src,sizeof(*this)); return *this; }
int CityNumPages(){ return 0; }
bool CityFindPlace(sCityPlace *, gfx::Mesh *, const cVuMatrix &, const CVuVector &){ probes++; return false; }
const cVuMatrix& GetWorldMatrix(){ static cVuMatrix m; return m; }
void GetView(sView *){}
namespace gfx {
bool IsSimple(){ return true; }
int FindBase(const State &, Word, const Constants &){ return 1; }
bool JoinRange(Range *, const Range &){ return false; }
void GetSurfaceSize(const Surface *, Word *w, Word *h){ *w=960; *h=544; }
void GetLookConstants(float (*rows)[4], const State &, const Constants &){ memset(rows, 0, sizeof(float)*4*CITY_ROWS); rows[0][0]=2; rows[1][0]=5; }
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
  GetBoxes();
  JoinCity();
  assert(revcs::trace::phase()==revcs::trace::Game);
  assert(gCommands.size()==2);
  for(int i=0;i<2;i++){
    assert(gCommands[i].kind==DRAW_CITY && gCommands[i].index==(unsigned)i);
    const sCityDraw &d = gNew->city[i];
    assert(d.centre[0]==13 && d.half[0]==10 && d.at.page<0);
  }
}
