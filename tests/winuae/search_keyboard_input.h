/* Search to Play with keyboard input only. Requires choice_input.h and a choice observer
 * built with CHOICE_OBSERVE_SEARCH. The host verifies each recorded stage. */

enum {
	SEARCH_KEY_TAB = 0x42, SEARCH_KEY_RETURN = 0x44, SEARCH_KEY_BACKSPACE = 0x41,
	SEARCH_KEY_UP = 0x4c, SEARCH_KEY_DOWN = 0x4d, SEARCH_KEY_RIGHT = 0x4e, SEARCH_KEY_LEFT = 0x4f,
	SEARCH_KEY_A = 0x20, SEARCH_KEY_B = 0x35, SEARCH_KEY_U = 0x16, SEARCH_KEY_Z = 0x31,
	SEARCH_KEYS_END = 0, SEARCH_STAGE_KEYS = 6
};

/* Keys within a stage go back to back, and every stage then waits a few ticks before the observation.
 * Live and Return modes reach the same states except where the stage's check says otherwise.
 * Names and keys are separate arrays: VBCC misread the name through a struct of both. */
static const char *const searchKeyStageNames[] = {
	"tab", "no-match", "no-match-return", "no-match-down", "caret-left", "caret-down", "caret-return",
	"caret-edit", "cleared", "down-first", "down-second",
	"edit-return", "empty-up", "empty-boundary", "empty-held", "empty-edit", "clear-again",
	"down-third", "down-fourth", "down-last", "down-boundary", "up",
	"draft-first", "draft-held", "draft-second", "armed-left", "armed-right",
	NULL, /* Return, with no observation before the launch. */
};
static const UWORD searchKeyStageKeys[][SEARCH_STAGE_KEYS] = {
	{ SEARCH_KEY_TAB },
	{ SEARCH_KEY_Z, SEARCH_KEY_Z, SEARCH_KEY_RETURN },
	{ SEARCH_KEY_RETURN },
	{ SEARCH_KEY_DOWN },
	/* Mid-string with no match: the caret moves left, Down and Return keep it, then a inserts there. */
	{ SEARCH_KEY_LEFT },
	{ SEARCH_KEY_DOWN },
	{ SEARCH_KEY_RETURN },
	{ SEARCH_KEY_A, SEARCH_KEY_RETURN },
	{ SEARCH_KEY_RIGHT, SEARCH_KEY_BACKSPACE, SEARCH_KEY_BACKSPACE, SEARCH_KEY_BACKSPACE, SEARCH_KEY_RETURN },
	/* An arrow chooses a row from the rows shown and never applies the draft. */
	{ SEARCH_KEY_A, SEARCH_KEY_DOWN },
	{ SEARCH_KEY_DOWN },
	{ SEARCH_KEY_U, SEARCH_KEY_RETURN },
	/* An empty draft against the applied "au". The loop is parked while it and Up are typed with a tick
	 * queued, so the tick runs first. Up then chooses the one visible row, and later ticks leave it. */
	{ SEARCH_KEY_BACKSPACE, SEARCH_KEY_BACKSPACE, SEARCH_KEY_UP },
	{ SEARCH_KEY_UP },
	{ SEARCH_KEYS_END },
	/* An edit without Return ends the choice. Live search then applies "ba"; Return mode keeps it pending. */
	{ SEARCH_KEY_B, SEARCH_KEY_A },
	{ SEARCH_KEY_BACKSPACE, SEARCH_KEY_BACKSPACE, SEARCH_KEY_RETURN },
	/* Up and Down move through the visible rows from an empty draft. */
	{ SEARCH_KEY_DOWN },
	{ SEARCH_KEY_DOWN },
	{ SEARCH_KEY_DOWN },
	{ SEARCH_KEY_DOWN },
	{ SEARCH_KEY_UP },
	/* "ba" would hide Launch Fixture. The loop is parked while it and Down are typed and a tick queues
	 * behind them, so that tick runs before Down does. Then ticks pass with nothing queued. */
	{ SEARCH_KEY_B, SEARCH_KEY_A, SEARCH_KEY_DOWN },
	{ SEARCH_KEYS_END },
	{ SEARCH_KEY_DOWN },
	/* Moving the caret keeps the row Down chose, so the Return after it plays it, "ba" unapplied. */
	{ SEARCH_KEY_LEFT },
	{ SEARCH_KEY_RIGHT },
	{ SEARCH_KEY_RETURN },
};

static BOOL sendSearchKeys(struct IOStdReq *io, const UWORD *keys)
{
	for (int i = 0; i < SEARCH_STAGE_KEYS && keys[i] != SEARCH_KEYS_END; i++)
		if (!press(io, IECLASS_RAWKEY, keys[i], FALSE) || !press(io, IECLASS_RAWKEY, keys[i], TRUE))
			return FALSE;
	Delay(15);
	return TRUE;
}

static BOOL releaseChoices(void)
{
	FILE *release = fopen("LauncherTest:choice-release.txt", "w");
	return release && !fclose(release);
}

/* Return with "ba" unapplied. Parked, Return and a tick queue; released, the tick runs first and Return
 * is accepted. Parked again before the launch, a second tick queues behind the accepted Return. */
static BOOL playSearchChoice(struct IOStdReq *io, const UWORD *keys, struct ChoiceState *state)
{
	return captureChoices("hold-return", 0, state) && sendSearchKeys(io, keys) &&
		requestChoices("hold-launch", 0) && releaseChoices() && awaitChoices("hold-launch", 0, state) &&
		(Delay(15), releaseChoices());
}

/* Clear Filters by keyboard, then by mouse. Keyboard: held-click left "a" typed and Bay Padding
 * selected; Tab activates Search (observed), then "z" makes "az", pending against "a" on Return and
 * applied by live search. Tab from Search hands the keyboard to Clear and Return presses it; on
 * Return a selected game and a pending edit wait behind it, and neither plays nor applies. Mouse:
 * Hidden Games and a Genre, then two Clear releases queued while the window loop is parked. Each pass
 * is one refresh to the defaults, and the keyboard returns to Search. */
static BOOL exerciseClearFilters(struct IOStdReq *io, struct Screen *screen, struct WindowState *main,
	struct ChoiceState *state)
{
	static const UWORD tab[] = { SEARCH_KEY_TAB, SEARCH_KEYS_END };
	static const UWORD draft[] = { SEARCH_KEY_Z, SEARCH_KEYS_END };
	static const UWORD press[] = { SEARCH_KEY_RETURN, SEARCH_KEYS_END };
	WORD clearX = nativeClearX(main);
	if (clearX < 0)
	{
		puts("FAIL: no native geometry for Clear Filters");
		return FALSE;
	}
	if (!sendSearchKeys(io, tab) || !captureChoices("clear-search", 0, state) ||
	    !sendSearchKeys(io, draft) || !captureChoices("clear-draft", 0, state) ||
	    !sendSearchKeys(io, tab) || !captureChoices("clear-focus", 0, state) ||
	    !sendSearchKeys(io, press) || !captureChoices("cleared-key", 0, state))
		return FALSE;
	/* Hidden Games is wider than View. Wait for the new Genre position
	 * before pressing the popup, including when the observer is writing. */
	struct NativeGeometry before, after;
	if (!readNativeGeometry(main, &before) || !pressWindowMenuKey(io, screen, main, GL_KEY_HIDDEN_VIEW))
		return FALSE;
	for (int retry = 0; ; retry++)
	{
		if (readNativeGeometry(main, &after) && after.genreX != before.genreX)
			break;
		if (retry == 50)
		{
			puts("FAIL: Genre did not move after choosing Hidden Games");
			return FALSE;
		}
		Delay(2);
	}
	if (!chooseGenre(io, screen, main, 0, 1) ||
	    !captureChoices("clear-click-ready", 0, state) || !captureChoices("clear-hold", 0, state) ||
	    !click(io, screen, clearX, nativeClearY(main)) || !click(io, screen, clearX, nativeClearY(main)))
		return FALSE;
	FILE *release = fopen("LauncherTest:choice-release.txt", "w");
	return release && !fclose(release) && captureChoices("cleared-click", 0, state);
}

static BOOL waitForLaunchLog(void)
{
	for (int retry = 0; retry < 50; retry++)
	{
		FILE *log = fopen("LauncherTest:launch.log", "r");
		if (log)
		{
			BOOL written = fgetc(log) != EOF;
			fclose(log);
			if (written)
				return TRUE;
		}
		Delay(5);
	}
	return FALSE;
}

static BOOL exerciseKeyboardLaunch(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	struct ChoiceState state;
	/* No pointer input until teardown. The window must already own the keyboard. */
	if (!waitForNativeList(screen, &main) || !captureChoices("start", 0, &state))
		return FALSE;
	for (int i = 0; i < (int)(sizeof(searchKeyStageKeys) / sizeof(searchKeyStageKeys[0])); i++)
	{
		const char *stage = searchKeyStageNames[i];
		if (!stage)
		{
			if (!playSearchChoice(io, searchKeyStageKeys[i], &state))
				return FALSE;
			continue;
		}
		/* Park the loop first, so the tick that queues behind the keys runs before them. After the release
		 * wait for ticks that follow the arrow, which are the ones that draw its status. */
		const char *hold = !strcmp(stage, "empty-up") ? "hold-empty" : !strcmp(stage, "draft-first") ? "hold-draft" : NULL;
		if ((hold && !captureChoices(hold, 0, &state)) || !sendSearchKeys(io, searchKeyStageKeys[i]) ||
		    (hold && !(releaseChoices() && (Delay(15), TRUE))) || !captureChoices(stage, 0, &state))
			return FALSE;
	}
	if (!waitForLaunchLog())
	{
		puts("FAIL: Return after keyboard navigation from Search did not launch the fixture");
		captureChoices("not-launched", 0, &state);
		return FALSE;
	}
	puts("PASS: Return after keyboard navigation from Search started the fixture launcher");
	if (!captureChoices("launched", 0, &state))
		return FALSE;
	/* The launch spent Return's play, but the launched game stays selected, so Search still holds its rows
	 * and "ba" stays unapplied in both modes. Two Backspaces and Return empty it, then "a" is typed: an
	 * unapplied one-character draft in both modes, as the pointer checks below expect. */
	static const UWORD none[] = { SEARCH_KEYS_END };
	static const UWORD restore[] = { SEARCH_KEY_BACKSPACE, SEARCH_KEY_BACKSPACE, SEARCH_KEY_RETURN, SEARCH_KEY_A,
		SEARCH_KEYS_END };
	if (!sendSearchKeys(io, none) || !captureChoices("resumed", 0, &state) || !sendSearchKeys(io, restore) ||
	    !captureChoices("restored", 0, &state))
		return FALSE;

	/* Pointer checks follow the keyboard acceptance. A click in Search ends any choice Down made. */
	static const UWORD rearm[] = { SEARCH_KEY_DOWN, SEARCH_KEY_DOWN, SEARCH_KEYS_END };
	static const UWORD submit[] = { SEARCH_KEY_RETURN, SEARCH_KEYS_END };
	/* The click is observed drained before Return is typed, so Return reaches Search as a submit. */
	if (!sendSearchKeys(io, rearm) || !captureChoices("rearmed", 0, &state) ||
	    !click(io, screen, nativeSearchX(&main), nativeSearchY(&main)) ||
	    !captureChoices("search-clicked", 0, &state) || !sendSearchKeys(io, submit) ||
	    !captureChoices("stale-click-return", 0, &state))
		return FALSE;

	/* Down chooses the first row again. With the window loop held, queue another Down in Search and
	 * then a click on that same first row. Both wait together; the click is a window event, so it runs
	 * first, drops the queued Down, and the first row stays selected. Running Down first would move on. */
	static const UWORD choose[] = { SEARCH_KEY_DOWN, SEARCH_KEYS_END };
	if (!sendSearchKeys(io, choose) || !captureChoices("order-ready", 0, &state) ||
	    !captureChoices("hold", 0, &state) || !sendSearchKeys(io, choose) ||
	    !click(io, screen, nativeGameX(&main), nativeFirstRowY(&main)))
		return FALSE;
	FILE *release = fopen("LauncherTest:choice-release.txt", "w");
	if (!release || fclose(release) || !captureChoices("held-click", 0, &state) ||
	    !exerciseClearFilters(io, screen, &main, &state))
		return FALSE;

	/* Teardown only: the close gadget saves deferred play history. */
	if (!click(io, screen, main.left + 8, main.top + main.borderTop / 2))
		return FALSE;
	for (int retry = 0; retry < 50; retry++)
	{
		if (!snapshot(screen, &main))
			return TRUE;
		Delay(5);
	}
	puts("FAIL: launcher did not close after the keyboard launch");
	return FALSE;
}
