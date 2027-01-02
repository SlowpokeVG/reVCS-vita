#include "pass_timers.h"
#include <vitaGL.h>
#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>

namespace revcs::passes {
Timers<128> timers;

static void begins(GLuint) { timers.begins(sceKernelGetProcessTimeWide()); }

static void ends(vglNotification *vertices, vglNotification *pixels)
{
	volatile unsigned *where;
	unsigned value;
	if(!timers.ends(sceKernelGetProcessTimeWide(), where, value)) return;
	*vertices = {where, value};
	*pixels = {where + 1, value};
}

void start()
{
	timers.start(sceGxmGetNotificationRegion() + 1);
	vglSetSceneCallbacks(begins, ends);
}
}
