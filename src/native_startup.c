/* Shell and Workbench share one 68k entry and small-data base. */
#include <dos/dosextens.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/utility.h>
#include <workbench/startup.h>

#include "native_startup.h"
#include "productIdentity.h"

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
#if !APP_REQUIRES_68020
struct Library *UtilityBase;
#endif

int main(void);
int runNativeProgram(void);

__asm__(
	"\t.text\n"
	"\t.even\n"
	"\t.globl\t_start\n"
	"_start:\n"
	"\tmove.l\ta4,-(sp)\n"
	"\tlea\t___a4_init,a4\n"
	"\tjsr\t_runNativeProgram\n"
	"\tmove.l\t(sp)+,a4\n"
	"\trts\n"
	"\t.globl\t___restore_a4\n"
	"\t.globl\t_geta4\n"
	"___restore_a4:\n"
	"_geta4:\n"
	"\tlea\t___a4_init,a4\n"
	"\trts\n");

int runNativeProgram(void)
{
	SysBase = *(struct ExecBase *volatile *)4;
	struct Process *process = (struct Process *)FindTask(NULL);
	struct WBStartup *message = NULL;
	if (!process->pr_CLI)
	{
		WaitPort(&process->pr_MsgPort);
		message = (struct WBStartup *)GetMsg(&process->pr_MsgPort);
	}

	DOSBase = (struct DosLibrary *)OpenLibrary("dos.library", 0);
	int result = 20;
#if APP_REQUIRES_68020
	BOOL usable = DOSBase && (SysBase->AttnFlags & AFF_68020);
	if (DOSBase && !usable && !message)
	{
		BPTR error = ErrorOutput();
		if (error)
			FPuts(error, APP_DISPLAY_NAME " needs a 68020. Use " APP_FILE_STEM ".000 on a 68000.\n");
	}
#else
	UtilityBase = OpenLibrary("utility.library", 0);
	BOOL usable = DOSBase && UtilityBase;
#endif
	if (usable)
	{
		BPTR lock = message && message->sm_NumArgs ? message->sm_ArgList[0].wa_Lock : 0;
		BPTR oldDir = lock ? CurrentDir(lock) : 0;
		result = main();
		releaseMemoryPool();
		if (lock)
			CurrentDir(oldDir);
	}
#if !APP_REQUIRES_68020
	if (UtilityBase)
		CloseLibrary(UtilityBase);
#endif
	if (DOSBase)
		CloseLibrary((struct Library *)DOSBase);
	if (message)
	{
		Forbid();
		ReplyMsg(&message->sm_Message);
	}
	return result;
}

/* Only registers survive StackSwap, so the call across it is in assembly. */
int __attribute__((stkparm)) callOnStack(int (*program)(void), struct StackSwapStruct *stack);
__asm__(
	"\t.text\n"
	"\t.even\n"
	"\t.globl\t_callOnStack\n"
	"_callOnStack:\n"
	"\tmovem.l\ta2-a3/a6,-(sp)\n"
	"\tmove.l\t16(sp),a2\n"
	"\tmove.l\t20(sp),a3\n"
	"\tmove.l\t4.w,a6\n"
	"\tmove.l\ta3,a0\n"
	"\tjsr\t-732(a6)\n"
	"\tjsr\t(a2)\n"
	"\tmove.l\td0,a2\n"
	"\tmove.l\ta3,a0\n"
	"\tmove.l\t4.w,a6\n"
	"\tjsr\t-732(a6)\n"
	"\tmove.l\ta2,d0\n"
	"\tmovem.l\t(sp)+,a2-a3/a6\n"
	"\trts\n");

int runWithStack(ULONG size, int (*program)(void))
{
	struct Task *task = FindTask(NULL);
	if ((ULONG)task->tc_SPUpper - (ULONG)task->tc_SPLower >= size)
		return program();
	UBYTE *stack = AllocVec(size, MEMF_ANY);
	if (!stack)
		return -1;
	struct StackSwapStruct swap = { stack, (ULONG)(stack + size), stack + size };
	int result = callOnStack(program, &swap);
	FreeVec(stack);
	return result;
}
