/* GameLaunch version, source revision and target CPU stamps. */

#include "productIdentity.h"

#define APP_VERSION "1.0.0"

#ifndef RELEASE_DATE
#define RELEASE_DATE 2025
#endif

#ifndef SOURCE_REVISION
#define SOURCE_REVISION unrecorded
#endif

#ifndef APP_TARGET_CPU
#define APP_TARGET_CPU 68000
#endif

#define APP_STRINGIFY_VALUE(value) #value
#define APP_STRINGIFY(value) APP_STRINGIFY_VALUE(value)

#ifndef VERSION
#define VERSION "$VER: " APP_DISPLAY_NAME " " APP_VERSION
#endif
