/* Capture the attached ListBrowser path/title pairs with empty selection. */
#include "library_record_view.h"

static BOOL captureBenchmarkRows(Object *browser, const char *filename, ULONG maxRows, ULONG *rowCount)
{
	ULONG count, labels = 0;
	ULONG selected = 0;
	if (!GetAttr(LISTBROWSER_TotalNodes, browser, &count) || count > maxRows ||
	    !GetAttr(LISTBROWSER_Selected, browser, &selected) || selected != ~0UL ||
	    !GetAttr(LISTBROWSER_Labels, browser, &labels) || !labels || labels == ~0UL)
		return FALSE;
	FILE *out = fopen(filename, "wb");
	if (!out)
		return FALSE;
	const struct List *rows = (const struct List *)labels;
	ULONG written = 0;
	struct Node *row = rows->lh_Head;
	for (; row->ln_Succ && written < count; row = row->ln_Succ)
	{
		ULONG data = 0;
		ULONG text = 0;
		/* Column zero is the title. Get the text stored on the attached node. */
		GetListBrowserNodeAttrs(row, LBNA_UserData, &data, LBNA_Column, 0, LBNCA_Text, &text, TAG_DONE);
		const ProbeGameRecord *game = (const ProbeGameRecord *)data;
		const char *title = (const char *)text;
		if (!game || !title)
			break;
		/* Each row is a pair of NUL-terminated guest byte strings. */
		size_t pathLength = strlen(game->path) + 1;
		size_t titleLength = strlen(title) + 1;
		if (fwrite(game->path, 1, pathLength, out) != pathLength ||
		    fwrite(title, 1, titleLength, out) != titleLength)
			break;
		written++;
	}
	*rowCount = written;
	return fclose(out) == 0 && written == count && !row->ln_Succ;
}
