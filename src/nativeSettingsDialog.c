/* ReAction settings dialog. */

#include "nativeSettings.h"

#include <clib/alib_protos.h>
#include <dos/dos.h>
#define __NOLIBBASE__
#include <proto/checkbox.h>
#undef __NOLIBBASE__
#include <proto/chooser.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/string.h>
#include <proto/window.h>
#include <reaction/reaction_macros.h>

#include "nativeLocale.h"
#undef SetGadgetAttrs

static struct Library *CheckBoxBase;

enum { SETTINGS_SAVE = 1, SETTINGS_USE, SETTINGS_CANCEL, SETTINGS_TITLES,
       SETTINGS_SCREENSHOTS, SETTINGS_SIZE };

struct SettingsGadgets
{
	Object *filter, *saveStats, *smartSpaces, *titles, *showScreenshots, *shotSize,
	       *width, *height, *showDetails, *favourites, *useData;
};

static Object *settingsCheck(ULONG id, enum GameLaunchMessageId label, BOOL checked)
{
	return CheckBoxObject,
		GA_ID, id, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
		GA_Text, gameLaunchMessage(label),
		CHECKBOX_Checked, checked,
	End;
}

static Object *sizeField(int value)
{
	return StringObject,
		GA_TabCycle, TRUE, STRINGA_LongVal, value, STRINGA_MaxChars, 11,
	End;
}

static ULONG choice(Object *object, ULONG attribute)
{
	ULONG value = 0;
	GetAttr(attribute, object, &value);
	return value;
}

static BOOL checked(Object *object)
{
	ULONG value = 0;
	if (GetAttr(CHECKBOX_Checked, object, &value))
		return value != 0;
	return (((struct Gadget *)object)->Flags & GFLG_SELECTED) != 0;
}

static struct NativeSettingsDraft readDraft(const struct SettingsGadgets *gadgets)
{
	return (struct NativeSettingsDraft) {
		.screenshotSize = choice(gadgets->shotSize, CHOOSER_Selected),
		.width = (int)choice(gadgets->width, STRINGA_LongVal),
		.height = (int)choice(gadgets->height, STRINGA_LongVal),
		.filterUseEnter = checked(gadgets->filter),
		.saveStatsOnExit = checked(gadgets->saveStats),
		.addSmartSpaces = checked(gadgets->smartSpaces),
		.titlesFromDirs = choice(gadgets->titles, CHOOSER_Selected) != 0,
		.showScreenshots = checked(gadgets->showScreenshots),
		.showDetailsAtStartup = checked(gadgets->showDetails),
		.startWithFavourites = checked(gadgets->favourites),
		.useDataTitle = checked(gadgets->useData),
	};
}

static void updateControls(struct Window *window, const struct SettingsGadgets *gadgets)
{
	struct NativeSettingsDraft draft = readDraft(gadgets);
	struct NativeSettingsControls controls = nativeSettingsControls(&draft);
	SetGadgetAttrs((struct Gadget *)gadgets->shotSize, window, NULL, GA_Disabled, !controls.presetEnabled, TAG_DONE);
	SetGadgetAttrs((struct Gadget *)gadgets->width, window, NULL, GA_Disabled, !controls.dimensionsEnabled, TAG_DONE);
	SetGadgetAttrs((struct Gadget *)gadgets->height, window, NULL, GA_Disabled, !controls.dimensionsEnabled, TAG_DONE);
	SetGadgetAttrs((struct Gadget *)gadgets->smartSpaces, window, NULL, GA_Disabled, !controls.smartSpacesEnabled, TAG_DONE);
}

static Object *createSettingsWindow(struct Window *parent, const struct NativeSettings *settings,
	struct SettingsGadgets *gadgets)
{
	const char *titles[] = { gameLaunchMessage(GLMSG_SETTINGS_TITLES_SOURCE_SLAVE), gameLaunchMessage(GLMSG_SETTINGS_TITLES_SOURCE_DRAWER), NULL };
	const char *sizes[] = {
		gameLaunchMessage(GLMSG_SETTINGS_PREVIEW_SIZE_SMALL), gameLaunchMessage(GLMSG_SETTINGS_PREVIEW_SIZE_LARGE),
		gameLaunchMessage(GLMSG_SETTINGS_PREVIEW_SIZE_CUSTOM), NULL,
	};
	struct NativeSettingsDraft draft = nativeSettingsDraft(settings);

	return WindowObject,
		WA_Title, gameLaunchMessage(GLMSG_SETTINGS_TITLE), WA_AutoAdjust, TRUE,
		WA_DragBar, TRUE, WA_CloseGadget, TRUE, WA_Activate, TRUE,
		WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_GADGETUP,
		WA_CustomScreen, parent->WScreen,
		WINDOW_RefWindow, parent, WINDOW_Position, WPOS_CENTERWINDOW,
		WINDOW_Layout, VLayoutObject,
			LAYOUT_SpaceOuter, TRUE, LAYOUT_SpaceInner, TRUE,
			LAYOUT_AddChild, VLayoutObject,
				LAYOUT_BevelStyle, BVS_GROUP, LAYOUT_Label, gameLaunchMessage(GLMSG_SETTINGS_GROUP_PREVIEWS),
				LAYOUT_AddChild, gadgets->showScreenshots = settingsCheck(SETTINGS_SCREENSHOTS,
					GLMSG_SETTINGS_PREVIEW_SHOW, draft.showScreenshots),
				LAYOUT_AddChild, HLayoutObject,
					LAYOUT_AddChild, gadgets->shotSize = ChooserObject,
						GA_ID, SETTINGS_SIZE, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
						CHOOSER_PopUp, TRUE, CHOOSER_LabelArray, sizes, CHOOSER_Selected, draft.screenshotSize,
					End,
					Label(gameLaunchMessage(GLMSG_SETTINGS_PREVIEW_SIZE)),
				End,
				LAYOUT_AddChild, HLayoutObject,
					LAYOUT_AddChild, gadgets->width = sizeField(draft.width),
					Label(gameLaunchMessage(GLMSG_SETTINGS_PREVIEW_WIDTH)),
					LAYOUT_AddChild, gadgets->height = sizeField(draft.height),
					Label(gameLaunchMessage(GLMSG_SETTINGS_PREVIEW_HEIGHT)),
				End,
			End,
			LAYOUT_AddChild, VLayoutObject,
				LAYOUT_BevelStyle, BVS_GROUP, LAYOUT_Label, gameLaunchMessage(GLMSG_SETTINGS_GROUP_TITLES),
				LAYOUT_AddChild, HLayoutObject,
					LAYOUT_AddChild, gadgets->titles = ChooserObject,
						GA_ID, SETTINGS_TITLES, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
						CHOOSER_PopUp, TRUE, CHOOSER_LabelArray, titles,
						CHOOSER_Selected, draft.titlesFromDirs,
					End,
					Label(gameLaunchMessage(GLMSG_SETTINGS_TITLES_SOURCE)),
				End,
				LAYOUT_AddChild, gadgets->smartSpaces = settingsCheck(0, GLMSG_SETTINGS_TITLES_SPACE_DRAWER_NAMES,
					draft.addSmartSpaces),
				LAYOUT_AddChild, gadgets->useData = settingsCheck(0, GLMSG_SETTINGS_TITLES_PREFER_METADATA,
					draft.useDataTitle),
			End,
			LAYOUT_AddChild, VLayoutObject,
				LAYOUT_BevelStyle, BVS_GROUP, LAYOUT_Label, gameLaunchMessage(GLMSG_SETTINGS_GROUP_BEHAVIOUR),
				LAYOUT_AddChild, gadgets->saveStats = settingsCheck(0, GLMSG_SETTINGS_HISTORY_SAVE_ON_QUIT,
					draft.saveStatsOnExit),
				LAYOUT_AddChild, gadgets->filter = settingsCheck(0, GLMSG_SETTINGS_SEARCH_PRESS_RETURN,
					draft.filterUseEnter),
				LAYOUT_AddChild, gadgets->showDetails = settingsCheck(0, GLMSG_SETTINGS_STARTUP_SHOW_DETAILS,
					draft.showDetailsAtStartup),
				LAYOUT_AddChild, gadgets->favourites = settingsCheck(0, GLMSG_SETTINGS_STARTUP_FAVOURITES,
					draft.startWithFavourites),
			End,
			LAYOUT_AddChild, HLayoutObject,
				LAYOUT_AddChild, Button(gameLaunchMessage(GLMSG_SETTINGS_AND_DRAWERS_SAVE), SETTINGS_SAVE),
				LAYOUT_AddChild, Button(gameLaunchMessage(GLMSG_SETTINGS_APPLY_FOR_SESSION), SETTINGS_USE),
				LAYOUT_AddChild, Button(gameLaunchMessage(GLMSG_SETTINGS_AND_DRAWERS_CANCEL), SETTINGS_CANCEL),
			End,
		End,
	End;
}

static void settingsMessage(struct Window *window, const char *message)
{
	struct EasyStruct box = {
		sizeof(box), 0, (STRPTR)gameLaunchMessage(GLMSG_SETTINGS_TITLE), "%s", (STRPTR)gameLaunchMessage(GLMSG_ACKNOWLEDGE_OK)
	};
	ULONG args[] = { (ULONG)message };
	EasyRequestArgs(window, &box, NULL, args);
}

BOOL editNativeSettings(struct Window *parent, struct NativeSettings *settings)
{
	CheckBoxBase = OpenLibrary("gadgets/checkbox.gadget", 47);
	if (!CheckBoxBase)
	{
		settingsMessage(parent, gameLaunchMessage(GLMSG_SETTINGS_ERROR_CHECKBOX));
		return FALSE;
	}
	struct Requester blocker;
	InitRequester(&blocker);
	if (!Request(&blocker, parent))
	{
		settingsMessage(parent, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		CloseLibrary(CheckBoxBase);
		CheckBoxBase = NULL;
		return FALSE;
	}
	SetWindowPointer(parent, WA_BusyPointer, TRUE, TAG_DONE);

	struct SettingsGadgets gadgets = {0};
	Object *object = createSettingsWindow(parent, settings, &gadgets);
	struct Window *window = object ? RA_OpenWindow(object) : NULL;
	BOOL applied = FALSE;
	if (!window)
	{
		settingsMessage(parent, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		goto done;
	}
	updateControls(window, &gadgets);
	ULONG signals = 0;
	GetAttr(WINDOW_SigMask, object, &signals);
	while (TRUE)
	{
		if (Wait(signals | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
		{
			Signal(FindTask(NULL), SIGBREAKF_CTRL_C);
			goto done;
		}
		ULONG event;
		WORD code;
		while ((event = RA_HandleInput(object, &code)) != WMHI_LASTMSG)
		{
			if ((event & WMHI_CLASSMASK) == WMHI_CLOSEWINDOW)
				goto done;
			if ((event & WMHI_CLASSMASK) != WMHI_GADGETUP)
				continue;
			ULONG id = event & WMHI_GADGETMASK;
			if (id == SETTINGS_CANCEL)
				goto done;
			if (id == SETTINGS_SCREENSHOTS || id == SETTINGS_TITLES || id == SETTINGS_SIZE)
				updateControls(window, &gadgets);
			if (id != SETTINGS_SAVE && id != SETTINGS_USE)
				continue;
			struct NativeSettingsDraft draft = readDraft(&gadgets);
			struct NativeSettings edited;
			if (!applyNativeSettingsDraft(settings, &draft, &edited))
			{
				settingsMessage(window, gameLaunchMessage(GLMSG_SETTINGS_ERROR_PREVIEW_DIMENSIONS));
				continue;
			}
			if (id == SETTINGS_SAVE && !saveNativeSettings(&edited))
			{
				settingsMessage(window, gameLaunchMessage(GLMSG_SETTINGS_ERROR_SAVE));
				continue;
			}
			*settings = edited;
			applied = TRUE;
			goto done;
		}
	}

done:
	if (object)
		DisposeObject(object);
	EndRequest(&blocker, parent);
	SetWindowPointer(parent, WA_BusyPointer, FALSE, TAG_DONE);
	ActivateWindow(parent);
	CloseLibrary(CheckBoxBase);
	CheckBoxBase = NULL;
	return applied;
}
