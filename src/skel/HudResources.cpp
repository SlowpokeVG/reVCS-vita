#ifdef REVCS_TRACE
#include "gl3_vita.h"
#include "skel.h"
#include "script.h"
#include "streaming.h"
#include "heap.h"
#include "hud_resources.h"
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>

extern "C" int _newlib_heap_size_user;

namespace revcs::trace {
namespace {
constexpr unsigned unknown = Resources::unknown;

unsigned mhz(int frequency)
{
	return frequency > 0 ? unsigned(frequency) : unknown;
}

unsigned kib(int bytes)
{
	return bytes >= 0 ? unsigned(bytes) / 1024 : unknown;
}

void glPool(unsigned bytes, unsigned left, unsigned &available, unsigned &total)
{
	// The pinned vitaGL patch reports zero capacity for failed allocations.
	available = total = unknown;
	if(bytes && left <= bytes){
		available = left / 1024;
		total = bytes / 1024;
	}
}

void gameHeap(base::cMemoryManager *heap, unsigned &available, unsigned &total)
{
	available = total = unknown;
	if(!heap || !heap->m_start || !heap->m_end) return;

	// Same region as GetFreeMemory(). Fixed-size pages taken from the end
	// cannot be reused for general allocations.
	const unsigned bytes = heap->m_end - heap->m_start;
	if(bytes <= heap->GetSize() && heap->m_used <= bytes){
		available = (bytes - heap->m_used) / 1024;
		total = bytes / 1024;
	}
}

void memory(Resources &out)
{
	SceKernelFreeMemorySizeInfo info{};
	info.size = sizeof(info);
	out.userFree = out.cdramFree = out.phyFree = unknown;
	if(sceKernelGetFreeMemorySize(&info) >= 0){
		out.userFree = kib(info.size_user);
		out.cdramFree = kib(info.size_cdram);
		out.phyFree = kib(info.size_phycont);
	}
	unsigned bytes[3], left[3];
	rw::gl3::VitaMemoryPools(bytes, left);
	glPool(bytes[0], left[0], out.glRamFree, out.glRamTotal);
	glPool(bytes[1], left[1], out.glVramFree, out.glVramTotal);
	glPool(bytes[2], left[2], out.glPhyFree, out.glPhyTotal);

	out.heapLimit = kib(_newlib_heap_size_user);

	// Instance() lazily constructs the main heap. Only sample it once the
	// game has already allocated its pools.
	gameHeap(CPools::GetPedPool() ? cMainMemoryManager::Instance() : nullptr, out.mainFree, out.mainTotal);
	gameHeap(&cSmallHeap::msInstance, out.smallFree, out.smallTotal);
	gameHeap(&gLevelMemory, out.levelFree, out.levelTotal);
}

template<class Pool>
void occupancy(const Pool *pool, unsigned &used, unsigned &limit)
{
	used = limit = unknown;
	if(pool && pool->m_flags && pool->GetSize() > 0){
		limit = pool->GetSize();
		used = pool->GetNoOfUsedSpaces();
	}
}

unsigned activeScripts()
{
	if(!CTheScripts::ScriptSpace) return unknown;
	unsigned count = 0;
	for(auto *script = CTheScripts::pActiveScripts; script; script = script->next){
		if(count == MAX_NUM_SCRIPTS || script < CTheScripts::ScriptsArray ||
		   script >= CTheScripts::ScriptsArray + MAX_NUM_SCRIPTS) return unknown;
		++count;
	}
	return count;
}

unsigned pending(cRing<CStreamingRequest> &ring)
{
	// Requests with dependencies can exceed MAXSTREAMREQUESTS. Bound the
	// walk even if a partially initialized list never reaches its sentinel.
	unsigned count = 0;
	for(auto *request = ring.GetFirst(); request != ring.Head(); request = request->next){
		if(!request || count == 256) return unknown;
		++count;
	}
	return count;
}
}

void readResources(Resources &out, unsigned sections)
{
	if(sections & ResourceClocks){
		out.cpuMHz = mhz(scePowerGetArmClockFrequency());
		out.gpuMHz = mhz(scePowerGetGpuClockFrequency());
		out.busMHz = mhz(scePowerGetBusClockFrequency());
		out.xbarMHz = mhz(scePowerGetGpuXbarClockFrequency());
	}
	if(sections & ResourceMemory) memory(out);
	if(sections & ResourceWorld){
		occupancy(CPools::GetPedPool(), out.peds, out.pedLimit);
		occupancy(CPools::GetVehiclePool(), out.cars, out.carLimit);
		occupancy(CPools::GetObjectPool(), out.objects, out.objectLimit);
		out.scripts = activeScripts();
		auto *stream = CStreaming::mspInst;
		out.streamUsed = stream ? kib(stream->ms_memoryUsed) : unknown;
		out.requests = stream ? pending(stream->m_requests) : unknown;
	}
}
}
#endif
