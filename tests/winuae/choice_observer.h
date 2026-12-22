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
	fprintf(out, "S\t%ld\t%d\t%s\t%d\n", (long)selected,
		game == NULL, game ? game->path : "", game ? game->instance : -1);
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

#ifdef CHOICE_OBSERVE_SEARCH
/* Menu item flags by command, independent of the item's text. */
static UWORD choiceMenuFlags(const struct NativeWindow *ui, ULONG action)
{
	for (struct Menu *menu = ui->window->MenuStrip; menu; menu = menu->NextMenu)
		for (struct MenuItem *item = menu->FirstItem; item; item = item->NextItem)
			if ((ULONG)GTMENUITEM_USERDATA(item) == action)
				return item->Flags;
	return 0;
}

/* K, Search traces only: Clear Filters disabled, Clear holding the keyboard after Tab, Search active,
 * the Hidden Games checkmark, Game > Play enabled, the window title and the status line. */
static void recordChoiceClear(FILE *out, const struct NativeWindow *ui)
{
	fprintf(out, "K\t%d\t%d\t%d\t%d\t%d\t%s\t%s\n", (((const struct Gadget *)ui->clear)->Flags & GFLG_DISABLED) != 0,
		ui->clearFocused, searchFieldActive(ui), (choiceMenuFlags(ui, CMD_TOGGLE_HIDDEN_VIEW) & CHECKED) != 0,
		(choiceMenuFlags(ui, CMD_PLAY_SELECTED) & ITEMENABLED) != 0, ui->window->Title, ui->statusText);
}

/* Search's TextVal and BufferPos attributes, its selected flag and public StringInfo text and caret,
 * the applied query, dispatches and the games shown since the last observation. BufferPos through
 * GetAttr stays -1 on the 3.2 guest; the verifier uses the public caret of the active String.
 * choiceLaunches, choiceSubmits and choiceShown come from the search launch instrumentation. The last
 * fields are the hook's edit count, which only edits and clicks in Search advance, and how often
 * Search's choice and queued keys were dropped. */
static void recordChoiceSearch(FILE *out, const struct NativeWindow *ui)
{
	Object *search = ui->list.search;
	const struct Gadget *field = (const struct Gadget *)search;
	const struct StringInfo *info = (const struct StringInfo *)field->SpecialInfo;
	ULONG text = 0, position = ~0UL;
	GetAttr(STRINGA_TextVal, search, &text);
	GetAttr(STRINGA_BufferPos, search, &position);
	fprintf(out, "Q\t%s\t%ld\t%d\t%s\t%d\t%s\t%lu\t%s\t%lu\t%u\t%lu\n", text ? (const char *)text : "", (long)position,
		(field->Flags & GFLG_SELECTED) != 0, (const char *)info->Buffer, info->BufferPos,
		ui->list.state.query, choiceLaunches, choiceShown[0] ? choiceShown : "-", choiceSubmits,
		(unsigned)ui->searchInput.edits, choiceFlushes);
	choiceShown[0] = '\0';
}
#endif

static void observeNativeChoices(const struct NativeWindow *ui)
{
	FILE *request = fopen("LauncherTest:choice-request.txt", "r");
	if (!request)
		return;
	char stage[40];
	ULONG minimum;
	BOOL ready = fscanf(request, "%39s %lu", stage, &minimum) == 2 && choiceRefreshSerial >= minimum;
	fclose(request);
#ifdef CHOICE_OBSERVE_SEARCH
	/* An empty or partly written request leaves the stage unset. */
	if (!ready)
		return;
	/* Answer only once every Search key the hook took has run and the window's events are drained,
	 * so a click the driver sent before this request has been handled. hold-launch instead waits for
	 * the accepted Return's launch, before any dispatch, with a tick possibly already queued. */
	if (!strcmp(stage, "hold-launch") ? !ui->searchLaunch || choiceLaunches :
	    ui->searchInput.head != ui->searchInput.tail || ui->searchInput.overflow ||
	    !IsMsgPortEmpty(ui->window->UserPort))
		return;
#endif
	if (!ready || remove("LauncherTest:choice-request.txt"))
		return;
#ifdef CHOICE_OBSERVE_SEARCH
	/* Park the window loop before its Wait while the driver queues input behind it. clear-hold
	 * queues two Clear Filters releases; every hold stage records what waited. */
	BOOL clearHold = !strcmp(stage, "clear-hold");
	if (clearHold || !strncmp(stage, "hold", 4))
	{
		FILE *held = fopen("LauncherTest:choice-response.txt", "w");
		if (held)
		{
			fprintf(held, "%s %lu 0 0 0\n", stage, choiceRefreshSerial);
			fclose(held);
		}
		for (int wait = 0; wait < 1500 && remove("LauncherTest:choice-release.txt"); wait++)
			Delay(2);
		if (clearHold)
			return;
		/* What waited at release: Search keys in the hook queue, the app's own count of input messages
		 * in the window port, and the first raw message headers. The headers are copied by value with
		 * task switching off and written after; no message or tag list is followed. */
		const struct SearchInput *input = &ui->searchInput;
		unsigned keys = (unsigned)((input->head + SEARCH_COMMAND_SLOTS - input->tail) % SEARCH_COMMAND_SLOTS);
		ULONG messages = queuedInput(ui);
		struct { ULONG idcmpClass; UWORD code; UBYTE root; } headers[CHOICE_TRACE_SLOTS];
		ULONG queued = 0;
		Forbid();
		for (struct Node *node = ui->window->UserPort->mp_MsgList.lh_Head; node->ln_Succ; node = node->ln_Succ, queued++)
			if (queued < CHOICE_TRACE_SLOTS)
			{
				const struct IntuiMessage *message = (const struct IntuiMessage *)node;
				headers[queued].idcmpClass = message->Class;
				headers[queued].code = message->Code;
				headers[queued].root = message->IAddress == (APTR)ui->layout;
			}
		Permit();
		/* Trace what the IDCMP hook admits from here to the next answer. */
		choiceAdmitted = 0;
		choiceTracing = TRUE;
		/* "hold" is the held click. Other holds keep their own record: hold-draft, hold-return, hold-launch. */
		held = fopen(!strcmp(stage, "hold-draft") ? "LauncherTest:choice-held-draft.txt" :
			!strcmp(stage, "hold-empty") ? "LauncherTest:choice-held-empty.txt" :
			!strcmp(stage, "hold-return") ? "LauncherTest:choice-held-return.txt" :
			!strcmp(stage, "hold-launch") ? "LauncherTest:choice-held-launch.txt" :
			"LauncherTest:choice-held.txt", "w");
		if (held)
		{
			fprintf(held, "%u %lu\nqueued %lu", keys, messages, queued);
			for (ULONG i = 0; i < queued && i < CHOICE_TRACE_SLOTS; i++)
				fprintf(held, " %lx:%x:%u", headers[i].idcmpClass, (unsigned)headers[i].code, (unsigned)headers[i].root);
			/* The launch Return accepted and has not played, and the dispatches so far. */
			fprintf(held, "\nlaunch %s %lu\n", ui->searchLaunch ? ui->searchLaunch->path : "-", choiceLaunches);
			fclose(held);
		}
		return;
	}
#endif

#ifdef CHOICE_OBSERVE_SEARCH
	/* The raw messages the IDCMP hook admitted since the hold, oldest first: Class, Code, whether
	 * each was stale and the stale count left after it. */
	if (choiceTracing)
	{
		choiceTracing = FALSE;
		FILE *admitted = fopen("LauncherTest:choice-admitted.tsv", "w");
		if (admitted)
		{
			fprintf(admitted, "%s\t%lu\n", stage, choiceAdmitted);
			for (ULONG i = 0; i < choiceAdmitted && i < CHOICE_TRACE_SLOTS; i++)
				fprintf(admitted, "%lx\t%x\t%u\t%lu\n", choiceAdmissions[i].idcmpClass,
					(unsigned)choiceAdmissions[i].code, (unsigned)choiceAdmissions[i].stale, choiceAdmissions[i].remaining);
			fclose(admitted);
		}
	}
#endif
	FILE *out = fopen("LauncherTest:choice-states.tsv", "a");
	if (!out)
		return;
	const struct NativeListView *view = &ui->list;
	const struct Gadget *genreControl = (const struct Gadget *)view->genreChooser;
	fprintf(out, "H\t%s\t%lu\t%d\t%d\t%lu\t%lu\t%d\t%d\t%d\n", stage, choiceRefreshSerial,
		TRUE, view->groupIndex == LIBRARY_VIEW_HIDDEN, view->sortColumn, view->sortDirection,
		ui->window->Width, ui->window->MinWidth, genreControl->Width);
	ULONG group = ~0UL, genre = ~0UL, chipset = ~0UL;
	BOOL recorded = recordChoiceGadget(out, 'L', view->group,
		TRUE, NULL, &group) &&
		recordChoiceGadget(out, 'G', view->genreChooser,
			TRUE, &view->choices.genres, &genre) &&
		recordChoiceGadget(out, 'C', view->chipsets, TRUE, &view->choices.chipsets, &chipset) &&
		recordChoiceGames(out, ui);
#ifdef CHOICE_OBSERVE_SEARCH
	if (recorded)
	{
		recordChoiceClear(out, ui);
		recordChoiceSearch(out, ui);
	}
#endif
	if (fclose(out) || !recorded)
		return;
	out = fopen("LauncherTest:choice-response.txt", "w");
	if (out)
	{
		fprintf(out, "%s %lu %lu %lu %lu\n", stage, choiceRefreshSerial, group, genre, chipset);
		fclose(out);
	}
}
