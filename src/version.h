/* GameLaunch version, source revision and target CPU stamps. See HISTORICAL-NOTICES for the original notice. */

#define GAMELAUNCH_VERSION "1.0.0"

#ifndef RELEASE_DATE
#define RELEASE_DATE 2025
#endif

#ifndef SOURCE_REVISION
#define SOURCE_REVISION unrecorded
#endif

#ifndef GAMELAUNCH_TARGET_CPU
#define GAMELAUNCH_TARGET_CPU 68000
#endif

#define GAMELAUNCH_STRINGIFY_VALUE(value) #value
#define GAMELAUNCH_STRINGIFY(value) GAMELAUNCH_STRINGIFY_VALUE(value)

#ifndef VERSION
#define VERSION "$VER: GameLaunch " GAMELAUNCH_VERSION
#endif
