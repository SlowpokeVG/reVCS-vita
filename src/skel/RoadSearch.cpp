// RoadSearch.cpp : the shortest way over the roads and pavements for CPathFind::DoPathSearch. The answer is that of CPathSearch (control/PathSearch.cpp), to the bit, for a small part
// of the work: there each search begins with linking 4096 entries (a division for each of them, which the Vita has to do in software), each step looks at all entries that wait,
// and for each neighbour at a tenth of all that are known. A police car that had lost the player went through half of the city that way, 4 million instructions in one tick.
// Here an entry is found by the number of its node, and the best one that waits is the top of a heap.
// The same are also: which one goes first when two are equally good, and the numbers of the entries. One that was given up for a shorter way is used again while others may still
// have it as their parent
#include "pathsearch.h"

enum { NUM_NODES = 0x4000, NUM_ENTRIES = 4096, CLOSED = 0xFFFF };	// the entry 0 is never used

struct sEntry {	// tSearchNode
	float dist, estimate;
	uint16 id, parent;
	uint16 nextFree;
	uint16 place;	// in gWaiting; CLOSED: it does not wait any more
};
struct sWaiting {
	// the smallest one is the best. The upper half: estimate + dist, floats that are not negative have the order of their bits. The lower half: as CSearchNodeList::RemoveBest
	// finds them, by the last digit of the number, and among those of one list the newest first
	uint64 order;
	uint32 entry;
};
static sEntry gEntries[NUM_ENTRIES];
static uint16 gEntryOf[NUM_NODES];	// 0: this node is not known yet
static sWaiting gWaiting[NUM_ENTRIES];
static uint32 gNumWaiting;

static inline uint64
GetOrder(float sum, uint32 id, uint32 age)
{
	uint32 bits;
	memcpy(&bits, &sum, 4);
	return (uint64)bits << 32 | (id % 10u) << 28 | (0x0FFFFFFF - age);
}

static inline void
Put(uint32 place, const sWaiting &w)
{
	gWaiting[place] = w;
	gEntries[w.entry].place = place;
}

static void
Wait(uint32 place, const sWaiting &w)	// place: a free one, or that of an entry that was not better
{
	while(place != 0){
		const uint32 above = (place - 1) / 2;
		if(gWaiting[above].order < w.order)
			break;
		Put(place, gWaiting[above]);
		place = above;
	}
	Put(place, w);
}

static void
RemoveBest()
{
	gEntries[gWaiting[0].entry].place = CLOSED;
	const sWaiting last = gWaiting[--gNumWaiting];
	if(gNumWaiting == 0)
		return;
	uint32 place = 0;
	for(uint32 below = 1; below < gNumWaiting; below = place * 2 + 1){
		if(below + 1 < gNumWaiting && gWaiting[below + 1].order < gWaiting[below].order)
			below++;
		if(last.order < gWaiting[below].order)
			break;
		Put(place, gWaiting[below]);
		place = below;
	}
	Put(place, last);
}

void
SearchRoadsSlowly(tPathRequest *request, bool includeDisabled)	// the original
{
	tSearchNode poolNodes[NUM_ENTRIES];
	tSearchNodePool pool(poolNodes, NUM_ENTRIES);
	CPathGraph graph;
	graph.SetIncludeDisabled(includeDisabled);
	CPathSearch search(pool, &graph);
	search.Start(request);
	while(!search.Step(request)) {}
	if(request->status == tPathRequest::FOUND)
		search.GetPath(request);
}

static bool
Search(tPathRequest *request, bool includeDisabled, uint32 *numUsed)	// false: nothing for this search
{
	const CPathNode *nodes = gpThePaths->m_pathNodes;
	const int32 numCarNodes = gpThePaths->m_numCarPathNodes;
	const bool cars = request->start < numCarNodes;
	const CVector end = nodes[request->end].GetPosition();
	uint32 age = 0, free = 0;	// free: the last one that was given up
	#define ESTIMATE(id) (SQR(nodes[id].GetX() - end.x) + SQR(nodes[id].GetY() - end.y))

	sEntry &first = gEntries[1];
	first.id = request->start;
	first.parent = 0;
	first.dist = 0.0f;
	first.estimate = ESTIMATE(first.id);
	gEntryOf[first.id] = 1;
	*numUsed = 2;
	gNumWaiting = 1;
	const sWaiting start = { GetOrder(first.estimate + first.dist, first.id, age++), 1 };
	const uint64 nothing = GetOrder(1.0e23f, 0, 0x0FFFFFFF);	// RemoveBest looks for something better than that
	Put(0, start);

	for(;;){
		if(gNumWaiting == 0 || gWaiting[0].order >= nothing){
			request->status = tPathRequest::NO_WAY;
			return true;
		}
		const uint32 bestEntry = gWaiting[0].entry;
		const sEntry &best = gEntries[bestEntry];
		if(best.id == request->end){
			int32 num = 0;
			for(uint32 entry = bestEntry; entry != 0 && num < NUM_ENTRIES; entry = gEntries[entry].parent, num++)
				if(num < request->maxNodes)	// not tested there
					request->path[num] = gEntries[entry].id;
			request->numNodes = Min(num, (int32)request->maxNodes);
			request->dist = best.dist;
			request->status = tPathRequest::FOUND;
			return true;
		}
		RemoveBest();

		const CPathNode &node = nodes[best.id];
		const CVector position = node.GetPosition();
		uint32 num = 0;
		for(uint32 i = 0; i < node.numLinks; i++){
			const uint32 id = gpThePaths->ConnectedNode(node.firstLink + i);
			if(((int32)id < numCarNodes) != cars || (nodes[id].bDisabled && !includeDisabled))
				continue;
			// CPathGraph::GetNeighbours measures to neighbours[i] and not to neighbours[num]: after a link that was left out that one is empty, the node 0
			const float dist = best.dist + (position - nodes[i == num ? id : 0].GetPosition()).MagnitudeSqr();
			num++;
			if(free == 0 && *numUsed == NUM_ENTRIES){
				request->status = tPathRequest::POOL_FULL;
				return true;
			}
			const uint32 entry = free ? free : *numUsed, known = gEntryOf[id];
			sEntry &next = gEntries[entry];
			next.id = id;	// also when it is not taken
			next.dist = dist;
			if(known == bestEntry)
				return false;	// a link to itself: there it would be a second entry of the same node. The city has none
			if(known && gEntries[known].dist <= dist)
				continue;
			if(free) free = next.nextFree;
			else ++*numUsed;
			next.parent = bestEntry;
			gEntryOf[id] = entry;
			uint32 place;
			if(known){	// a shorter way to it
				sEntry &old = gEntries[known];
				next.estimate = old.estimate;
				place = old.place != CLOSED ? old.place : gNumWaiting++;
				old.nextFree = free;
				free = known;
			}else{
				next.estimate = ESTIMATE(id);
				place = gNumWaiting++;
			}
			const sWaiting w = { GetOrder(next.estimate + dist, id, age++), entry };
			Wait(place, w);
		}
	}
	#undef ESTIMATE
}

void
SearchRoads(tPathRequest *request, bool includeDisabled)
{
	uint32 numUsed = 0;
	const bool done = request->start < NUM_NODES && request->end < NUM_NODES && Search(request, includeDisabled, &numUsed);
	for(uint32 i = 1; i < numUsed; i++)	// each node that is known has an entry with its number
		gEntryOf[gEntries[i].id] = 0;
	if(!done)
		SearchRoadsSlowly(request, includeDisabled);
}
