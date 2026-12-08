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

#include "nativeControls.h"
#include "nativeLocale.h"
#undef SetGadgetAttrs

static struct Library *CheckBoxBase;

enum { SETTINGS_SAVE = 1, SETTINGS_CANCEL, SETTINGS_SIZE };

struct SettingsGadgets
{
	Object *showDetails, *shotSize, *width, *height, *favourites, *filter, *saveStats;
};

static Object *sizeField(int value, BOOL preset)
{
	return newNativeClassObject(StringBase,
		GA_TabCycle, TRUE, GA_Disabled, preset, STRINGA_LongVal, value, STRINGA_MaxChars, 11,
	End;
}

static struct NativeSettingsDraft readDraft(const struct SettingsGadgets *gadgets)
{
	return (struct NativeSettingsDraft) {
		.screenshotSize = nativeAttribute(gadgets->shotSize, CHOOSER_Selected, 0),
		.width = (int)nativeAttribute(gadgets->width, STRINGA_LongVal, 0),
		.height = (int)nativeAttribute(gadgets->height, STRINGA_LongVal, 0),
		.filterUseEnter = nativeChecked(gadgets->filter),
		.saveStatsOnExit = nativeChecked(gadgets->saveStats),
		.showDetailsAtStartup = nativeChecked(gadgets->showDetails),
		.startWithFavourites = nativeChecked(gadgets->favourites),
	};
}

static void updateControls(struct Window *window, const struct SettingsGadgets *gadgets,
	struct NativeSettingsDraft *draft)
{
	/* Keep the custom dimensions while the fields display a preset. */
	if (draft->screenshotSize == SCREENSHOT_CUSTOM)
	{
		draft->width = (int)nativeAttribute(gadgets->width, STRINGA_LongVal, 0);
		draft->height = (int)nativeAttribute(gadgets->height, STRINGA_LongVal, 0);
	}
	draft->screenshotSize = nativeAttribute(gadgets->shotSize, CHOOSER_Selected, 0);
	BOOL preset = (unsigned)draft->screenshotSize < SCREENSHOT_CUSTOM;
	int width = draft->width, height = draft->height;
	if (preset)
	{
		width = previewSizes[draft->screenshotSize].width;
		height = previewSizes[draft->screenshotSize].height;
	}
	SetGadgetAttrs((struct Gadget *)gadgets->width, window, NULL,
		STRINGA_LongVal, width, GA_Disabled, preset, TAG_DONE);
	SetGadgetAttrs((struct Gadget *)gadgets->height, window, NULL,
		STRINGA_LongVal, height, GA_Disabled, preset, TAG_DONE);
}

static Object *createSettingsWindow(struct Window *parent, const struct NativeSettingsDraft *draft,
	struct SettingsGadgets *gadgets)
{
	const char *sizes[] = {
		catalogMessage(GLMSG_SETTINGS_PREVIEW_SIZE_SMALL), catalogMessage(GLMSG_SETTINGS_PREVIEW_SIZE_MEDIUM),
		catalogMessage(GLMSG_SETTINGS_PREVIEW_SIZE_LARGE),
		catalogMessage(GLMSG_SETTINGS_PREVIEW_SIZE_CUSTOM), NULL,
	};
	BOOL preset = (unsigned)draft->screenshotSize < SCREENSHOT_CUSTOM;

	Object *layout = newNativeOuterLayout(0,
		LAYOUT_AddChild, newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
			LAYOUT_BevelStyle, BVS_GROUP, LAYOUT_Label, catalogMessage(GLMSG_SETTINGS_GROUP_PREVIEWS),
			LAYOUT_AddChild, gadgets->showDetails = newNativeCheckBox(CheckBoxBase, GLMSG_SETTINGS_STARTUP_SHOW_DETAILS,
				draft->showDetailsAtStartup),
			LAYOUT_AddChild, newNativeClassObject(LayoutBase,
				LAYOUT_AddChild, gadgets->shotSize = newNativeClassObject(ChooserBase,
					GA_ID, SETTINGS_SIZE, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
					CHOOSER_PopUp, TRUE, CHOOSER_LabelArray, sizes, CHOOSER_Selected, draft->screenshotSize,
				End,
				CHILD_Label, newCatalogLabel(GLMSG_SETTINGS_PREVIEW_SIZE),
			End,
			LAYOUT_AddChild, newNativeClassObject(LayoutBase,
				LAYOUT_AddChild, gadgets->width = sizeField(draft->width, preset),
				CHILD_Label, newCatalogLabel(GLMSG_SETTINGS_PREVIEW_WIDTH),
				LAYOUT_AddChild, gadgets->height = sizeField(draft->height, preset),
				CHILD_Label, newCatalogLabel(GLMSG_SETTINGS_PREVIEW_HEIGHT),
			End,
		End,
		LAYOUT_AddChild, newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
			LAYOUT_BevelStyle, BVS_GROUP, LAYOUT_Label, catalogMessage(GLMSG_SETTINGS_GROUP_BEHAVIOUR),
			LAYOUT_AddChild, gadgets->favourites = newNativeCheckBox(CheckBoxBase, GLMSG_SETTINGS_STARTUP_FAVOURITES,
				draft->startWithFavourites),
			LAYOUT_AddChild, gadgets->filter = newNativeCheckBox(CheckBoxBase, GLMSG_SETTINGS_SEARCH_PRESS_RETURN,
				draft->filterUseEnter),
			LAYOUT_AddChild, gadgets->saveStats = newNativeCheckBox(CheckBoxBase, GLMSG_SETTINGS_HISTORY_SAVE_ON_QUIT,
				draft->saveStatsOnExit),
		End,
		LAYOUT_AddChild, newNativeClassObject(LayoutBase,
			LAYOUT_AddChild, newCatalogButton(GLMSG_SETTINGS_AND_DRAWERS_SAVE, SETTINGS_SAVE),
			LAYOUT_AddChild, newCatalogButton(GLMSG_SETTINGS_AND_DRAWERS_CANCEL, SETTINGS_CANCEL),
		End,
	End;
	return newNativeDialog(parent, catalogMessage(GLMSG_SETTINGS_TITLE), 0, 0, layout, FALSE);
}

static void settingsMessage(struct Window *window, enum CatalogMessageId message)
{
	showNativeMessage(window, catalogMessage(GLMSG_SETTINGS_TITLE), catalogMessage(GLMSG_ACKNOWLEDGE_OK), catalogMessage(message));
}

BOOL editNativeSettings(struct Window *parent, struct NativeSettings *settings)
{
	CheckBoxBase = OpenLibrary("gadgets/checkbox.gadget", 47);
	if (!CheckBoxBase)
	{
		settingsMessage(parent, GLMSG_SETTINGS_ERROR_CHECKBOX);
		return FALSE;
	}
	struct Requester blocker;
	InitRequester(&blocker);
	if (!Request(&blocker, parent))
	{
		settingsMessage(parent, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
		CloseLibrary(CheckBoxBase);
		CheckBoxBase = NULL;
		return FALSE;
	}
	SetWindowPointer(parent, WA_BusyPointer, TRUE, TAG_DONE);

	struct SettingsGadgets gadgets = {0};
	struct NativeSettingsDraft draft = nativeSettingsDraft(settings);
	Object *object = createSettingsWindow(parent, &draft, &gadgets);
	struct Window *window = object ? RA_OpenWindow(object) : NULL;
	BOOL applied = FALSE;
	if (!window)
	{
		settingsMessage(parent, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
		goto done;
	}
	ULONG signals = nativeAttribute(object, WINDOW_SigMask, 0);
	while (TRUE)
	{
		ULONG id = nextNativeDialogAction(object, signals, SETTINGS_CANCEL, SIGBREAKF_CTRL_C);
		if (id == SETTINGS_CANCEL)
			break;
		if (id == SETTINGS_SIZE)
			updateControls(window, &gadgets, &draft);
		if (id != SETTINGS_SAVE)
			continue;
		struct NativeSettingsDraft editedDraft = readDraft(&gadgets);
		struct NativeSettings edited;
		if (!applyNativeSettingsDraft(&editedDraft, &edited))
		{
			settingsMessage(window, GLMSG_SETTINGS_ERROR_PREVIEW_DIMENSIONS);
			continue;
		}
		if (!saveNativeSettings(&edited))
		{
			settingsMessage(window, GLMSG_SETTINGS_ERROR_SAVE);
			continue;
		}
		*settings = edited;
		applied = TRUE;
		break;
	}

done:
	disposeNativeObject(object);
	EndRequest(&blocker, parent);
	SetWindowPointer(parent, WA_BusyPointer, FALSE, TAG_DONE);
	ActivateWindow(parent);
	CloseLibrary(CheckBoxBase);
	CheckBoxBase = NULL;
	return applied;
}
