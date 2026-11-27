#ifndef GAMELAUNCH_LAUNCH_CLOCK_H
#define GAMELAUNCH_LAUNCH_CLOCK_H

#include <devices/timer.h>
#include <exec/ports.h>
#include <proto/timer.h>

#define LAUNCH_CLOCK_PORT "GameLaunchTest.LaunchClock"

/* The input driver keeps timer.device open until the fixture has recorded its entry. */
struct LaunchClock
{
	struct MsgPort port;
	struct Device *timer;
	struct EClockVal entry;
	volatile ULONG frequency;
};

#endif
