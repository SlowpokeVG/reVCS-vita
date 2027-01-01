#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#undef NULL
#include "CityPages.cpp"
#include "WorldBuild.cpp"

static bool direct = true;
static unsigned uploads;
static gfx::WorldVertex uploaded[3];
static gfx::Mesh page{};

bool DirectCityPassEnabled() { return direct; }
unsigned revcs::trace::current[revcs::trace::Sides] = {revcs::trace::Game, revcs::trace::DrawIdle};
revcs::draw::StackRange revcs::draw::stack;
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

// The solid middles of leaves: of which triangles they were asked for, and that what was made goes with its model
unsigned made, solid = 1;
Mesh middles[4];
Mesh *MakeLeafCores(const LeafCores &, bool repeatU, bool repeatV, const PlainVertex *, const uint16_t *indices, Word num)
{
    assert(repeatU && !repeatV && num == 3 && indices[0] < 3);
    return ++made <= solid ? &middles[made - 1] : nullptr;
}
}
static std::vector<gfx::Mesh*> destroyed;
static void destroy(gfx::Mesh *mesh) { destroyed.push_back(mesh); }

// The model as WorldBuild.cpp hands it over. layers: empty when nobody has looked for them
static void keep(gfx::Mesh *mesh, const std::vector<gfx::PlainVertex> &vertices, const std::vector<uint16> &indices,
                 const std::vector<uint8> &layers = {}, bool decal = false)
{
    sBuiltModel built{};
    built.plain = true;
    built.vertices = vertices;
    built.indices = indices;
    built.layers = layers;
    built.hasDecal = decal;
    for (uint8 layer : layers) built.hasLayers |= layer != 0;
    CityKeepModel(mesh, &built);
    assert(built.vertices.empty() && built.indices.empty()); // taken, not copied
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
    keep(&mesh, vertices, indices);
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
    gfx::Mesh stranger{};
    gfx::Mesh *others[] = {&stranger, nullptr};
    CityForgetModels(others, 2, destroy); // nothing of this model
    assert(CityIsThere(retained.slot, retained.version));
    gfx::Mesh *gone[] = {&stranger, &mesh};
    CityForgetModels(gone, 2, destroy); // retire a resident placement and discard a pending request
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
    keep(&mesh, overlayVertices, overlayIndices);
    assert(!CityFindDirectPlace(&at, &mesh, world, offset));
    CityStartTick();
    assert(parts[1].program && !CityFindDirectPlace(&at, &mesh, world, offset));
    assert(uploads == 2);

    // What the thread in the background has found is taken as it is, nobody looks again.
    const auto known = [&](const std::vector<uint8> &layers, bool decal) {
        gfx::Mesh *last = &mesh;
        CityForgetModels(&last, 1, destroy);
        parts[0].program = parts[1].program = 0;
        keep(&mesh, overlayVertices, overlayIndices, layers, decal);
        const unsigned before = uploads;
        assert(!CityFindDirectPlace(&at, &mesh, world, offset));
        CityStartTick();
        const bool there = CityFindDirectPlace(&at, &mesh, world, offset);
        assert(uploads == before + there);
        return there;
    };
    CityStartTick();
    assert(!known({0, 1}, false) && parts[1].program == 1 && !parts[0].program);
    assert(known({0, 0}, false) && !parts[1].program);
    assert(!known({0, 0}, true)); // a decal keeps the whole model out of the pages of the direct path

    // The middles of leaves: made once for each part and texture, also when there is nothing solid, and destroyed with the model.
    gfx::LeafCores oak{}, palm{};
    oak.hash = 1, palm.hash = 2;
    assert(!CityLeafCores(&stranger, 0, 3, oak, true, false) && !gfx::made);
    assert(CityLeafCores(&mesh, 0, 3, oak, true, false) == &gfx::middles[0] && gfx::made == 1);
    assert(CityLeafCores(&mesh, 0, 3, oak, true, false) == &gfx::middles[0] && gfx::made == 1);
    assert(!CityLeafCores(&mesh, 3, 3, oak, true, false) && gfx::made == 2);
    assert(!CityLeafCores(&mesh, 3, 3, oak, true, false) && gfx::made == 2);
    gfx::solid = 3;
    assert(CityLeafCores(&mesh, 0, 3, palm, true, false) == &gfx::middles[2] && gfx::made == 3);
    assert(!CityLeafCores(&mesh, 6, 3, oak, true, false) && gfx::made == 3); // beyond the model
    CityForgetModels(others, 2, destroy);
    assert(destroyed.empty());
    CityForgetModels(gone, 2, destroy);
    assert(destroyed == (std::vector<gfx::Mesh*>{&gfx::middles[0], &gfx::middles[2]}));
    puts("Direct city pages: deferred uploads, transformed vertices, reuse, layers and retirement OK");
}
