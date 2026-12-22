#ifndef TEST_DOS_DOSTAGS_H
#define TEST_DOS_DOSTAGS_H

#include <exec/types.h>

enum { TAG_DONE, SYS_Input, SYS_Output };

struct TagItem {
	ULONG ti_Tag, ti_Data;
};

#endif
