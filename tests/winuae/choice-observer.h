/* Included only in a disposable filter smoke build, after NativeWindow. */

#ifndef NATIVE_DETAIL_GENRE_LINE
#define NATIVE_DETAIL_GENRE_LINE 0
#endif

static ULONG choiceRefreshSerial;

static BOOL recordChoiceGadget(FILE *out, char kind, Object *gadget, BOOL chooser,
	const struct SessionChoiceList *values, ULONG *selected)
{
	ULONG labels = 0;
	const struct Gadget *control = (const struct Gadget *)gadget;
	if (!GetAttr(chooser ? CHOOSER_Selected : LISTBROWSER_Selected, gadget, selected) ||
	    !GetAttr(chooser ? CHOOSER_Labels : LISTBROWSER_Labels, gadget, &labels) ||
	    !labels || labels == ~0UL)
		return FALSE;
	ULONG disabled = (control->Flags & GFLG_DISABLED) != 0;
	const char *value = values ? sessionChoiceValue(values, *selected) : NULL;
	fprintf(out, "%c\t%lu\t%lu\t%s", kind, *selected, disabled, value ? value : "");
	ULONG index = 0;
	for (struct Node *node = ((struct List *)labels)->lh_Head; node->ln_Succ; node = node->ln_Succ, index++)
	{
		ULONG text = 0;
		if (chooser)
			GetChooserNodeAttrs(node, CNA_Text, &text, TAG_DONE);
		else
			GetListBrowserNodeAttrs(node, LBNA_Column, 0, LBNCA_Text, &text, TAG_DONE);
		if (!text)
			return FALSE;
		fprintf(out, "\t%s", (const char *)text);
	}
	fputc('\n', out);
	return *selected < index;
}

static BOOL recordChoiceGames(FILE *out, const struct NativeWindow *ui)
{
	ULONG labels = 0, selected = ~0UL, total = 0;
	if (!GetAttr(LISTBROWSER_Labels, ui->list.games, &labels) || !labels || labels == ~0UL ||
	    !GetAttr(LISTBROWSER_TotalNodes, ui->list.games, &total) ||
	    !GetAttr(LISTBROWSER_Selected, ui->list.games, &selected))
		return FALSE;
	const struct GameRecord *game = nativeListSelection(&ui->list);
	const struct Gadget *launch = (const struct Gadget *)ui->launch;
	fprintf(out, "S\t%ld\t%d\t%s\t%d\n", (long)selected,
		(launch->Flags & GFLG_DISABLED) != 0, game ? game->path : "", game ? game->instance : -1);
	fprintf(out, "D\t%s\n", ui->detailText[NATIVE_DETAIL_GENRE_LINE]);
	ULONG count = 0;
	for (struct Node *node = ((struct List *)labels)->lh_Head; node->ln_Succ; node = node->ln_Succ, count++)
	{
		ULONG data = 0, title = 0;
		GetListBrowserNodeAttrs(node, LBNA_UserData, &data, LBNA_Column, 0, LBNCA_Text, &title, TAG_DONE);
		const struct GameRecord *row = (const struct GameRecord *)data;
		if (!row || !title)
			return FALSE;
		fprintf(out, "R\t%s\t%d\t%s\t%d\t%d\n", row->path, row->instance,
			(const char *)title, row->year, row->players);
	}
	return count == total;
}

static void observeNativeChoices(const struct NativeWindow *ui)
{
	FILE *request = fopen("LauncherTest:choice-request.txt", "r");
	if (!request)
		return;
	char stage[40];
	ULONG minimum;
	BOOL ready = fscanf(request, "%39s %lu", stage, &minimum) == 2 && choiceRefreshSerial >= minimum;
	fclose(request);
	if (!ready || remove("LauncherTest:choice-request.txt"))
		return;

	FILE *out = fopen("LauncherTest:choice-states.tsv", "a");
	if (!out)
		return;
	const struct NativeListView *view = &ui->list;
	const struct Gadget *genreControl = (const struct Gadget *)(ui->compact ? view->genreChooser : view->genres);
	fprintf(out, "H\t%s\t%lu\t%d\t%d\t%lu\t%lu\t%d\t%d\t%d\n", stage, choiceRefreshSerial,
		ui->compact, view->state.hiddenOnly, view->sortColumn, view->sortDirection,
		ui->window->Width, ui->window->MinWidth, genreControl->Width);
	ULONG group = ~0UL, genre = ~0UL, chipset = ~0UL;
	BOOL recorded = recordChoiceGadget(out, 'L', ui->compact ? view->group : view->library,
		ui->compact, NULL, &group) &&
		recordChoiceGadget(out, 'G', ui->compact ? view->genreChooser : view->genres,
			ui->compact, &view->choices.genres, &genre) &&
		recordChoiceGadget(out, 'C', view->chipsets, TRUE, &view->choices.chipsets, &chipset) &&
		recordChoiceGames(out, ui);
	if (fclose(out) || !recorded)
		return;
	out = fopen("LauncherTest:choice-response.txt", "w");
	if (out)
	{
		fprintf(out, "%s %lu %lu %lu %lu\n", stage, choiceRefreshSerial, group, genre, chipset);
		fclose(out);
	}
}
