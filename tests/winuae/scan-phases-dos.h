/* DOS calls inside the isolated repository.c build. */
#include "scan-phases.h"

static BPTR scanProbeLock(const char *path, LONG mode, enum ScanPhase phase)
{
	ULONG start = scanPhaseStamp();
	BPTR lock = Lock(path, mode);
	LONG error = IoErr();
	scanPhaseRecord(phase, start);
	SetIoErr(error);
	return lock;
}

static void scanProbeUnlock(BPTR lock)
{
	ULONG start = scanPhaseStamp();
	UnLock(lock);
	scanPhaseRecord(SCAN_UNLOCK, start);
}

static BOOL scanProbeExamine(BPTR lock, struct FileInfoBlock *info)
{
	ULONG start = scanPhaseStamp();
	BOOL result = Examine(lock, info);
	LONG error = IoErr();
	scanPhaseRecord(SCAN_EXAMINE, start);
	SetIoErr(error);
	return result;
}

static BOOL scanProbeExNext(BPTR lock, struct FileInfoBlock *info)
{
	ULONG start = scanPhaseStamp();
	BOOL result = ExNext(lock, info);
	LONG error = IoErr();
	scanPhaseRecord(SCAN_EXNEXT, start);
	SetIoErr(error);
	return result;
}

static BOOL scanProbeNameFromLock(BPTR lock, char *name, LONG length)
{
	ULONG start = scanPhaseStamp();
	BOOL result = NameFromLock(lock, name, length);
	LONG error = IoErr();
	scanPhaseRecord(SCAN_NAME_FROM_LOCK, start);
	SetIoErr(error);
	return result;
}

static BOOL scanProbeInfo(BPTR lock, struct InfoData *info)
{
	ULONG start = scanPhaseStamp();
	BOOL result = Info(lock, info);
	LONG error = IoErr();
	scanPhaseRecord(SCAN_INFO, start);
	enum ScanPhase type = SCAN_INFO_FAILED;
	if (result)
	{
		switch (info->id_DiskType)
		{
			case ID_FFS_DISK: type = SCAN_INFO_DOS1; break;
			case ID_INTER_FFS_DISK: type = SCAN_INFO_DOS3; break;
			case ID_LONG_FFS_DISK: type = SCAN_INFO_DOS7; break;
			default: type = SCAN_INFO_OTHER; break;
		}
	}
	scanPhaseCalls[type]++;
	SetIoErr(error);
	return result;
}

static BPTR scanProbeCurrentDir(BPTR lock)
{
	ULONG start = scanPhaseStamp();
	BPTR previous = CurrentDir(lock);
	LONG error = IoErr();
	scanPhaseRecord(SCAN_CURRENT_DIR, start);
	SetIoErr(error);
	return previous;
}

#undef Lock
#undef UnLock
#undef Examine
#undef ExNext
#undef NameFromLock
#undef Info
#undef CurrentDir
#define Lock(path, mode) scanProbeLock(path, mode, SCAN_LOCK)
#define UnLock(lock) scanProbeUnlock(lock)
#define Examine(lock, info) scanProbeExamine(lock, info)
#define ExNext(lock, info) scanProbeExNext(lock, info)
#define NameFromLock(lock, name, length) scanProbeNameFromLock(lock, name, length)
#define Info(lock, info) scanProbeInfo(lock, info)
#define CurrentDir(lock) scanProbeCurrentDir(lock)
