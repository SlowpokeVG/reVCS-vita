#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#undef NULL
#include "CityPages.cpp"

static bool direct = true;
static unsigned uploads;
static gfx::WorldVertex uploaded[3];
static gfx::Mesh page{};

bool DirectCityPassEnabled() { return direct; }
unsigned revcs::trace::current = revcs::trace::Game;
sStops gStops{};
double ThreadTime() { return 0; }
int CitySector() { return 0; }
int DebugPrintf(const char *, ...) { return 0; }
void PlatformLog(const char *, ...) {}

namespace gfx {
Counters gCounters{};
Mesh *CreateWorldPage(Word) { return &page; }
void SetWorldVertices(Mesh *mesh, Word, const WorldVertex *vertices, Word count)
{
    assert(mesh == &page && count == 3);
    assert(revcs::trace::phase() == revcs::trace::DirectCityPrep);
    memcpy(uploaded, vertices, sizeof(uploaded));
    ++uploads;
}
}

int main()
{
    unsetenv("VCS_PAGES");
    gfx::Mesh mesh{};
    rw::gl3::InstanceData part{};
    part.numIndex = 3;
    mesh.inst = &part;
    mesh.numMeshes = 1;
    std::vector<gfx::PlainVertex> vertices(3);
    std::vector<uint16> indices{0, 1, 2};
    const int16 positions[3][3] = {{-32768, 0, 32767}, {0, 32767, -32768}, {32767, -32768, 0}};
    for (int i = 0; i < 3; ++i) {
        memcpy(vertices[i].v.position, positions[i], sizeof(positions[i]));
        vertices[i].uv[0] = 3.25f - i;
        vertices[i].uv[1] = -0.5f * i;
        for (int j = 0; j < 4; ++j) vertices[i].v.colour[j] = 50 * i + j;
    }
    auto overlayVertices = vertices;
    CityKeepModel(&mesh, vertices, indices, false);
    cVuMatrix world;
    world.right = CVuVector(0, 2, 0, 0);
    world.up = CVuVector(-3, 0, 0, 0);
    world.at = CVuVector(0, 0, 4, 0);
    world.pos = CVuVector(12.25f, 21.5f, 33.75f, 1);
    const CVuVector offset(2, 1, 3, 0);
    sCityPlace at{};
    CityStartTick();
    assert(!CityFindDirectPlace(&at, &mesh, world, offset));
    assert(!CityFindDirectPlace(&at, &mesh, world, offset));
    assert(uploads == 0);
    CityStartTick();
    assert(CityFindDirectPlace(&at, &mesh, world, offset));
    assert(uploads == 1 && at.indices[2] == 2);
    float origin[3];
    assert(CityPage(at.page, origin) == &page);
    assert(origin[0] == 10 && origin[1] == 20 && origin[2] == 30);
    const float zero = 1.0f / 65535.0f; // signed short zero in the game's [-1,1] range
    const float expected[3][3] = {{0.25f - 3 * zero, -1.5f, 4.75f},
                                  {-2.75f, 0.5f + 2 * zero, -3.25f},
                                  {3.25f, 2.5f, 0.75f + 4 * zero}};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            assert(fabsf(uploaded[i].position[j] - expected[i][j]) < 0.000001f);
        assert(uploaded[i].uv[0] == 3.25f - i && uploaded[i].uv[1] == -0.5f * i);
        for (int j = 0; j < 4; ++j) assert(uploaded[i].colour[j] == 50 * i + j);
    }
    CityStartTick();
    assert(CityFindDirectPlace(&at, &mesh, world, offset) && uploads == 1);
    sCityPlace retained{};
    assert(CityFindPlace(&retained, &mesh, world, offset));
    assert(CityIsThere(retained.slot, retained.version));
    const uint32 oldFirst = retained.first;
    direct = false;
    CityStartTick();
    assert(!CityIsThere(retained.slot, retained.version));
    direct = true;
    CityStartTick();
    assert(!CityFindDirectPlace(&at, &mesh, world, offset) && uploads == 1);
    CityStartTick();
    assert(CityFindDirectPlace(&at, &mesh, world, offset) && uploads == 2);
    assert(at.first != oldFirst); // the GPU may still be drawing from the retired region
    assert(CityFindPlace(&retained, &mesh, world, offset));
    assert(gDirectLastPlace && CityFindDirectPlace(&at, &mesh, world, offset));
    assert(at.first == retained.first && at.indices == retained.indices);
    const CVuVector otherOffset(3, 1, 3, 0);
    assert(!CityFindDirectPlace(&at, &mesh, world, otherOffset));
    ++world.pos.x;
    assert(!CityFindDirectPlace(&at, &mesh, world, offset));
    CityForgetModel(&mesh); // retire a resident placement and discard a pending request
    assert(!gDirectLastPlace);
    assert(!CityIsThere(retained.slot, retained.version));
    CityStartTick();
    assert(!CityFindDirectPlace(&at, &mesh, world, offset) && uploads == 2);

    // A coplanar base and overlay must keep the same depth calculation.
    rw::gl3::InstanceData parts[2] = {part, part};
    parts[1].offset = 3 * sizeof(uint16);
    mesh.inst = parts;
    mesh.numMeshes = 2;
    std::vector<uint16> overlayIndices{0, 1, 2, 0, 1, 2};
    CityKeepModel(&mesh, overlayVertices, overlayIndices, false);
    assert(!CityFindDirectPlace(&at, &mesh, world, offset));
    CityStartTick();
    assert(parts[1].program && !CityFindDirectPlace(&at, &mesh, world, offset));
    assert(uploads == 2);
    puts("Direct city pages: deferred uploads, transformed vertices, reuse, layers and retirement OK");
}
