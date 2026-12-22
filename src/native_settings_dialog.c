/* ReAction settings dialog. */

#include "native_settings.h"

#include <clib/alib_protos.h>
#include <dos/dos.h>
#define __NOLIBBASE__
#include <proto/checkbox.h>
#undef __NOLIBBASE__
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/layout.h>
#include <proto/window.h>
#include <reaction/reaction_macros.h>

#include "native_controls.h"
#include "native_locale.h"

static struct Library *CheckBoxBase;

enum { SETTINGS_SAVE = 1, SETTINGS_CANCEL };

struct SettingsGadgets
{
	Object *showDetails, *favourites, *filter, *saveStats;
};

static Object *createSettingsWindow(struct Window *parent, const struct NativeSettings *settings,
	struct SettingsGadgets *gadgets)
{
	Object *layout = OwnedLayout(OuterLayoutFields,
		LayoutOwnedChild(OwnedLayout(FixedTag(Vertical), FixedTag(Group),
			LayoutCaption(catalogMessage(GLMSG_SETTINGS_GROUP_PREVIEWS)),
			LayoutOwnedChild(gadgets->showDetails = newNativeCheckBox(CheckBoxBase, GLMSG_SETTINGS_STARTUP_SHOW_DETAILS,
				!settings->hideDetailsAtStartup)))),
		LayoutOwnedChild(OwnedLayout(FixedTag(Vertical), FixedTag(Group),
			LayoutCaption(catalogMessage(GLMSG_SETTINGS_GROUP_BEHAVIOUR)),
			LayoutOwnedChild(gadgets->favourites = newNativeCheckBox(CheckBoxBase, GLMSG_SETTINGS_STARTUP_FAVOURITES,
				settings->startWithFavourites != 0)),
			LayoutOwnedChild(gadgets->filter = newNativeCheckBox(CheckBoxBase, GLMSG_SETTINGS_SEARCH_PRESS_RETURN,
				!settings->searchOnEnter)),
			LayoutOwnedChild(gadgets->saveStats = newNativeCheckBox(CheckBoxBase, GLMSG_SETTINGS_HISTORY_SAVE_ON_QUIT,
				settings->saveStatsOnExit != 0)))),
		LayoutOwnedChild(OwnedLayout(
			LayoutOwnedChild(newCatalogButton(GLMSG_SETTINGS_AND_DRAWERS_SAVE, SETTINGS_SAVE)),
			LayoutOwnedChild(newCatalogButton(GLMSG_SETTINGS_AND_DRAWERS_CANCEL, SETTINGS_CANCEL)))));
	return newNativeDialog(parent, catalogMessage(GLMSG_SETTINGS_TITLE), 0, 0, layout, FALSE);
}

static void settingsMessage(struct Window *window, enum CatalogMessageId message)
{
	showNativeMessage(window, catalogMessage(GLMSG_SETTINGS_TITLE), catalogMessage(message));
}

BOOL editNativeSettings(struct Window *parent, struct NativeSettings *settings)
{
	CheckBoxBase = OpenLibrary("gadgets/checkbox.gadget", 47);
	if (!CheckBoxBase)
	{
		settingsMessage(parent, GLMSG_SETTINGS_ERROR_CHECKBOX);
		return FALSE;
	}
	BOOL applied = FALSE;
	setNativeBusy(parent, TRUE);

	struct SettingsGadgets gadgets = {0};
	struct NativeDialog dialog;
	if (!openNativeDialog(&dialog, parent, createSettingsWindow(parent, settings, &gadgets)))
	{
		settingsMessage(parent, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
		goto done;
	}
	struct Window *window = dialog.window;
	while (TRUE)
	{
		ULONG id = nextNativeDialogAction(&dialog, SETTINGS_CANCEL, SIGBREAKF_CTRL_C);
		if (id == SETTINGS_CANCEL)
			break;
		if (id != SETTINGS_SAVE)
			continue;
		struct NativeSettings edited = {
			.searchOnEnter = !nativeChecked(gadgets.filter),
			.startWithFavourites = nativeChecked(gadgets.favourites),
			.saveStatsOnExit = nativeChecked(gadgets.saveStats),
			.hideDetailsAtStartup = !nativeChecked(gadgets.showDetails),
		};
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
	setNativeBusy(parent, FALSE);
	closeNativeDialog(&dialog);
	CloseLibrary(CheckBoxBase);
	CheckBoxBase = NULL;
	return applied;
}
