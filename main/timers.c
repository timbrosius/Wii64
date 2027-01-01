/****************************************************************************************
* timers.c - timer functions borrowed from mupen64 and mupen64plus, modified by sepp256
****************************************************************************************/

#include <stdio.h>
#include "winlnxdefs.h"
#include "ogc/lwp_watchdog.h"
#include <ogc/video.h>
#include "rom.h"
#include "timers.h"
#include "../gc_memory/memory.h"
#include "../r4300/r4300.h"
#include "../gui/DEBUG.h"
#include "gamehacks.h"
#include "speedlog.h"

timers Timers = {0.0, 0.0, 0, 1, 0, 100};
float VILimit = 60.0;
double VILimitMicroseconds = 1000000.0/60.0;

int GetVILimit(void)
{
	switch (ROM_HEADER.Country_code&0xFF)
	{
		// PAL codes
		case 0x44:
		case 0x46:
		case 0x49:
		case 0x50:
		case 0x53:
		case 0x55:
		case 0x58:
		case 0x59:
			return 50;
			break;

		// NTSC codes
		case 0x37:
		case 0x41:
		case 0x45:
		case 0x4a:
			return 60;
			break;

		// Fallback for unknown codes
		default:
			return 60;
	}
}

void InitTimer(void) {
	int temp;
	VILimit = GetVILimit();
	if (Timers.useFpsModifier) {
		temp = Timers.fpsModifier ; 
	}  
	else {
		temp = 100;
	}
	VILimitMicroseconds = (double) 1000000.0/(VILimit * temp / 100);
	Timers.frameDrawn = 0;
}

extern unsigned int usleep(unsigned int us);
typedef void (*GameSpecificHack) (void);

// To handle a ucode that yields part-way through a display list
static int Dlist_Incomplete = 0;

void dlist_incomplete(void) {
	Dlist_Incomplete = 1;
}

void new_frame(void) {
	DWORD CurrentFPSTime;
	static DWORD CounterTime;
	static int Fps_Counter=0;
	const int dlistCompleted = !Dlist_Incomplete;
	Dlist_Incomplete = 0;

	if (r4300.stop) {
		CounterTime = ticks_to_microsecs(gettick());
		Fps_Counter = 0;
		return;
	}

	//if (!Config.showFPS) return;
	if (dlistCompleted)
		Fps_Counter++;
	Timers.frameDrawn = 1;
	
	CurrentFPSTime = ticks_to_microsecs(gettick());
	
	if (CounterTime > CurrentFPSTime) {
		CounterTime = ticks_to_microsecs(gettick());
		Fps_Counter = 0;
	}
	else if (CurrentFPSTime - CounterTime >= 500000.0 ) {
		Timers.fps = (float) (Fps_Counter * 1000000.0 / (CurrentFPSTime - CounterTime));
		CounterTime = ticks_to_microsecs(gettick());
		Fps_Counter = 0;
	}
	// Apply game specific hacks until we resolve actual issues in the core!
	if(GetGameSpecificHack()) {
		GameSpecificHack hack = (GameSpecificHack)GetGameSpecificHack();
		hack();
	}
}


// Refresh rate of the TV mode in use.
extern GXRModeObj *vmode;
static float tv_refresh_rate(void) {
	return (vmode && (vmode->viTVMode >> 2) == VI_PAL) ? 50.0f : 60.0f * 1000.0f / 1001.0f;
}

// A game may fall this many frames behind before the time is written off.
#define MAX_LAG_FRAMES 3

// Keep the emulated VI in step with the TV itself when the two rates agree
// (60 Hz game on a 59.94 Hz mode, 50 Hz game on a 50 Hz mode). A timer set to
// 60.0 slides past the TV's 59.94 and has to skip or repeat pictures.
static void wait_for_vi(void) {
	static unsigned int nextRetrace;
	static u64 nextTime;
	static int synced = -1;
	const float TVRefreshRate = tv_refresh_rate();
	const float want = 1000000.0f / VILimitMicroseconds;
	const float diff = (want - TVRefreshRate) / TVRefreshRate;
	const int sync = diff > -0.005f && diff < 0.005f;

	if (sync) {
		unsigned int now = VIDEO_GetRetraceCount();
		int ahead = (int)(nextRetrace - now);
		if (synced != 1 || ahead > MAX_LAG_FRAMES || ahead < -MAX_LAG_FRAMES)
			nextRetrace = now;	// too far behind: start afresh, without waiting
		while ((int)(nextRetrace - VIDEO_GetRetraceCount()) > 0)
			VIDEO_WaitVSync();
		nextRetrace++;
	}
	else {
		// Absolute 64-bit schedule: no drift, and no wrap every 70 seconds.
		const u64 period = (u64)(VILimitMicroseconds * (TB_TIMER_CLOCK / 1000.0));
		u64 now = gettime();
		if (synced != 0 || now > nextTime + MAX_LAG_FRAMES * period || nextTime > now + MAX_LAG_FRAMES * period)
			nextTime = now;
		if (nextTime > now)
			usleep(ticks_to_microsecs(nextTime - now));
		nextTime += period;
	}
	synced = sync;
}

void new_vi(void) {
	static u64 CounterTime = 0;
	static int VI_Counter = 0;
	static int VI_WaitCounter = 0;

	if (r4300.stop) {
		CounterTime = gettime();
		VI_Counter = 0;
		return;
	}

	start_section(IDLE_SECTION);
	VI_Counter++;
	u64 waitStart = gettime();

	if (Timers.limitVIs) {
		if (Timers.limitVIs == 2 && Timers.frameDrawn == 0)
			VI_WaitCounter++;
		else {
			for (; VI_WaitCounter >= 0; VI_WaitCounter--)
				wait_for_vi();
			Timers.frameDrawn = 0;
			VI_WaitCounter = 0;
		}
	}

	u64 now = gettime();
	speedlog_vi(ticks_to_microsecs(now - waitStart));
	u32 elapsed = ticks_to_microsecs(now - CounterTime);
	if (elapsed >= 500000) {
		Timers.vis = (float) (VI_Counter * 1000000.0 / elapsed);
		CounterTime = now;
		VI_Counter = 0;
	}
	end_section(IDLE_SECTION);
}
