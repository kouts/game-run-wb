#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nativeSettings.h"
#include "unity.h"

static const char global[] = "ENVARC:gamelaunch.prefs";
static const char local[] = "PROGDIR:gamelaunch.prefs";
static const char localPrevious[] = "PROGDIR:gamelaunch.prefs.previous";
static const char localPending[] = "PROGDIR:gamelaunch.prefs.pending";
static const char localLock[] = "PROGDIR:gamelaunch.prefs.lock";
static const char previous[] = "ENVARC:gamelaunch.prefs.previous";
static const char pending[] = "ENVARC:gamelaunch.prefs.pending";
static const char localFixture[] = "filter_use_enter=0\nstart_with_favorites=1";
static const char editedFixture[] = "save_stats_on_exit=0\r\nuse_metadata_title=0\r\n"
	"titles_from_dirs=0\r\nno_smart_spaces=1\r\nscreenshot_width=272\r\n"
	"screenshot_height=400\r\nlast_scan_setup=5";
static const char savedFixture[] = "filter_use_enter=1\nhide_side_panel=1\n"
	"start_with_favorites=0\nsave_stats_on_exit=0\nno_smart_spaces=1\n"
	"titles_from_dirs=0\nhide_screenshots=0\nscreenshot_width=272\nscreenshot_height=400\n"
	"use_metadata_title=0\nlast_scan_setup=5\n";

static int parent;

void setUp(void)
{
	char directory[] = "settings-XXXXXX";
	parent = open(".", O_RDONLY);
	TEST_ASSERT_TRUE(parent >= 0);
	TEST_ASSERT_NOT_NULL(mkdtemp(directory));
	TEST_ASSERT_EQUAL_INT(0, chdir(directory));
}

void tearDown(void)
{
	if (parent >= 0)
	{
		int restored = fchdir(parent);
		close(parent);
		TEST_ASSERT_EQUAL_INT(0, restored);
	}
}

static void writeFile(const char *name, const char *data)
{
	FILE *file = fopen(name, "w");
	TEST_ASSERT_NOT_NULL(file);
	TEST_ASSERT_TRUE(fputs(data, file) >= 0);
	TEST_ASSERT_EQUAL_INT(0, fclose(file));
}

static void assertFile(const char *name, const char *data)
{
	char buffer[512];
	FILE *file = fopen(name, "r");
	TEST_ASSERT_NOT_NULL(file);
	size_t count = fread(buffer, 1, sizeof(buffer) - 1, file);
	TEST_ASSERT_TRUE(feof(file));
	TEST_ASSERT_EQUAL_INT(0, fclose(file));
	buffer[count] = '\0';
	TEST_ASSERT_EQUAL_STRING(data, buffer);
}

static void loads_defaults_without_a_preferences_file(void)
{
	struct NativeSettings settings;
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.searchOnEnter);
	TEST_ASSERT_TRUE(settings.saveStatsOnExit);
	TEST_ASSERT_TRUE(settings.screenshots.hidden);
	TEST_ASSERT_TRUE(settings.scan.drawerTitles);
	TEST_ASSERT_TRUE(settings.scan.metadataTitles);
	TEST_ASSERT_FALSE(settings.hideDetailsAtStartup);
	TEST_ASSERT_FALSE(settings.startWithFavourites);
	TEST_ASSERT_FALSE(settings.scan.literalSpacing);
	TEST_ASSERT_EQUAL_INT(160, settings.screenshots.width);
	TEST_ASSERT_EQUAL_INT(128, settings.screenshots.height);
	TEST_ASSERT_EQUAL_INT(3, settings.scan.lastTitleMode);
}

static void loads_program_preferences_when_envarc_is_absent(void)
{
	struct NativeSettings settings;
	writeFile(local, localFixture);
	loadNativeSettings(&settings);
	TEST_ASSERT_FALSE(settings.searchOnEnter);
	TEST_ASSERT_TRUE(settings.startWithFavourites);
}

static void prefers_envarc_and_saves_the_preference_file_format(void)
{
	struct NativeSettings settings;
	writeFile(local, localFixture);
	writeFile(global, editedFixture);
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.searchOnEnter);
	TEST_ASSERT_FALSE(settings.startWithFavourites);
	TEST_ASSERT_FALSE(settings.saveStatsOnExit);
	TEST_ASSERT_FALSE(settings.scan.metadataTitles);
	TEST_ASSERT_FALSE(settings.scan.drawerTitles);
	TEST_ASSERT_TRUE(settings.scan.literalSpacing);
	TEST_ASSERT_EQUAL_INT(0, nativeScanSetup(&settings));
	TEST_ASSERT_EQUAL_INT(5, settings.scan.lastTitleMode);
	TEST_ASSERT_EQUAL_INT(272, settings.screenshots.width);
	TEST_ASSERT_EQUAL_INT(400, settings.screenshots.height);
	settings.screenshots.hidden = 0;
	settings.hideDetailsAtStartup = 1;
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	assertFile(global, savedFixture);
	assertFile(local, localFixture);
}

static void recovers_the_previous_copy_after_interrupted_save(void)
{
	struct NativeSettings settings;
	writeFile(local, localFixture);
	writeFile(previous, savedFixture);
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.hideDetailsAtStartup);
	TEST_ASSERT_FALSE(settings.screenshots.hidden);
	TEST_ASSERT_EQUAL_INT(272, settings.screenshots.width);
	TEST_ASSERT_EQUAL_INT(400, settings.screenshots.height);
	settings.hideDetailsAtStartup = 0;
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	TEST_ASSERT_EQUAL_INT(-1, access(previous, F_OK));
	loadNativeSettings(&settings);
	TEST_ASSERT_FALSE(settings.hideDetailsAtStartup);
	TEST_ASSERT_FALSE(settings.screenshots.hidden);
	assertFile(local, localFixture);
}

static void keeps_envarc_bytes_after_a_failed_write(void)
{
	struct NativeSettings settings;
	writeFile(global, savedFixture);
	TEST_ASSERT_EQUAL_INT(0, mkdir(pending, 0700));
	loadNativeSettings(&settings);
	settings.hideDetailsAtStartup = 0;
	TEST_ASSERT_FALSE(saveNativeSettings(&settings));
	assertFile(global, savedFixture);
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.hideDetailsAtStartup);
	TEST_ASSERT_FALSE(settings.screenshots.hidden);
}

static void saves_defaults_to_progdir_when_no_preferences_exist(void)
{
	struct NativeSettings settings;
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	assertFile(local, "filter_use_enter=1\nhide_side_panel=0\n"
		"start_with_favorites=0\nsave_stats_on_exit=1\nno_smart_spaces=0\n"
		"titles_from_dirs=1\nhide_screenshots=1\nscreenshot_width=160\nscreenshot_height=128\n"
		"use_metadata_title=1\nlast_scan_setup=3\n");
	TEST_ASSERT_EQUAL_INT(-1, access(global, F_OK));
}

static void prefers_the_current_copy_over_a_leftover_previous_copy(void)
{
	struct NativeSettings settings;
	writeFile(local, savedFixture);
	writeFile(localPrevious, localFixture);
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.searchOnEnter);
	TEST_ASSERT_FALSE(settings.startWithFavourites);
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	assertFile(local, savedFixture);
	TEST_ASSERT_EQUAL_INT(-1, access(localPrevious, F_OK));
}

static void recovers_progdir_preferences_and_clears_interrupted_save_files(void)
{
	struct NativeSettings settings;
	writeFile(localPrevious, savedFixture);
	writeFile(localPending, "unfinished");
	writeFile(localLock, "");
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.hideDetailsAtStartup);
	TEST_ASSERT_EQUAL_INT(272, settings.screenshots.width);
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	assertFile(local, savedFixture);
	TEST_ASSERT_EQUAL_INT(-1, access(localPrevious, F_OK));
	TEST_ASSERT_EQUAL_INT(-1, access(localPending, F_OK));
	TEST_ASSERT_EQUAL_INT(-1, access(localLock, F_OK));
	TEST_ASSERT_EQUAL_INT(-1, access(global, F_OK));
}

static void maps_positive_controls_to_stored_values(void)
{
	struct NativeSettings original, edited;
	loadNativeSettings(&original);
	struct NativeSettingsDraft draft = nativeSettingsDraft(&original);
	TEST_ASSERT_FALSE(draft.showScreenshots);
	TEST_ASSERT_TRUE(draft.showDetailsAtStartup);
	TEST_ASSERT_TRUE(draft.addSmartSpaces);
	TEST_ASSERT_TRUE(draft.filterUseEnter);
	TEST_ASSERT_TRUE(draft.saveStatsOnExit);
	TEST_ASSERT_TRUE(draft.titlesFromDirs);
	TEST_ASSERT_TRUE(draft.useDataTitle);
	TEST_ASSERT_FALSE(draft.startWithFavourites);
	TEST_ASSERT_EQUAL_INT(SCREENSHOT_SMALL, draft.screenshotSize);
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_MEMORY(&original, &edited, sizeof(original));

	draft.showScreenshots = TRUE;
	draft.showDetailsAtStartup = FALSE;
	draft.addSmartSpaces = FALSE;
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(0, edited.screenshots.hidden);
	TEST_ASSERT_EQUAL_INT(1, edited.hideDetailsAtStartup);
	TEST_ASSERT_EQUAL_INT(1, edited.scan.literalSpacing);
	draft = nativeSettingsDraft(&edited);
	TEST_ASSERT_TRUE(draft.showScreenshots);
	TEST_ASSERT_FALSE(draft.showDetailsAtStartup);
	TEST_ASSERT_FALSE(draft.addSmartSpaces);
}

static void ignores_malformed_integers_and_recovers_default_dimensions(void)
{
	struct NativeSettings settings;
	writeFile(global, "screenshot_width=-1\nscreenshot_height=2147483648\n"
		"filter_use_enter=0invalid\nuse_metadata_title=0\nlast_scan_setup=0\n"
		"no_smart_spaces=1\n");
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.searchOnEnter);
	TEST_ASSERT_EQUAL_INT(160, settings.screenshots.width);
	TEST_ASSERT_EQUAL_INT(128, settings.screenshots.height);
	TEST_ASSERT_EQUAL_INT(6, settings.scan.lastTitleMode);
}

static void applies_presets_and_custom_dimensions(void)
{
	struct NativeSettings original, edited;
	loadNativeSettings(&original);
	struct NativeSettingsDraft draft = { .screenshotSize = SCREENSHOT_SMALL, .showScreenshots = TRUE };
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(160, edited.screenshots.width);
	TEST_ASSERT_EQUAL_INT(128, edited.screenshots.height);
	TEST_ASSERT_EQUAL_INT(SCREENSHOT_SMALL, nativeScreenshotSize(&edited.screenshots));
	draft.screenshotSize = SCREENSHOT_LARGE;
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(320, edited.screenshots.width);
	TEST_ASSERT_EQUAL_INT(256, edited.screenshots.height);
	TEST_ASSERT_EQUAL_INT(SCREENSHOT_LARGE, nativeScreenshotSize(&edited.screenshots));
	draft.screenshotSize = SCREENSHOT_CUSTOM;
	draft.width = 80;
	draft.height = 64;
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(80, edited.screenshots.width);
	TEST_ASSERT_EQUAL_INT(64, edited.screenshots.height);
	TEST_ASSERT_EQUAL_INT(SCREENSHOT_CUSTOM, nativeScreenshotSize(&edited.screenshots));
}

static void rejects_invalid_visible_dimensions_and_retains_both_while_hidden(void)
{
	struct NativeSettings original, edited = { .screenshots.width = 200, .screenshots.height = 250 };
	loadNativeSettings(&original);
	struct NativeSettingsDraft draft = { .screenshotSize = SCREENSHOT_CUSTOM, .width = -1, .height = 64,
		.showScreenshots = TRUE };
	TEST_ASSERT_FALSE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(200, edited.screenshots.width);
	TEST_ASSERT_EQUAL_INT(250, edited.screenshots.height);
	draft.showScreenshots = FALSE;
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_TRUE(edited.screenshots.hidden);
	TEST_ASSERT_EQUAL_INT(160, edited.screenshots.width);
	TEST_ASSERT_EQUAL_INT(128, edited.screenshots.height);
}

static void enables_controls_from_the_draft_and_preserves_unedited_fields(void)
{
	struct NativeSettings original, edited;
	loadNativeSettings(&original);
	struct NativeSettingsDraft draft = { .screenshotSize = SCREENSHOT_CUSTOM, .width = 80, .height = 64,
		.showScreenshots = TRUE };
	struct NativeSettingsControls controls = nativeSettingsControls(&draft);
	TEST_ASSERT_TRUE(controls.presetEnabled);
	TEST_ASSERT_TRUE(controls.dimensionsEnabled);
	TEST_ASSERT_FALSE(controls.smartSpacesEnabled);

	draft.screenshotSize = SCREENSHOT_SMALL;
	draft.titlesFromDirs = TRUE;
	draft.useDataTitle = TRUE;
	controls = nativeSettingsControls(&draft);
	TEST_ASSERT_TRUE(controls.presetEnabled);
	TEST_ASSERT_FALSE(controls.dimensionsEnabled);
	TEST_ASSERT_TRUE(controls.smartSpacesEnabled);
	draft.screenshotSize = SCREENSHOT_CUSTOM;
	draft.showScreenshots = FALSE;
	controls = nativeSettingsControls(&draft);
	TEST_ASSERT_FALSE(controls.presetEnabled);
	TEST_ASSERT_FALSE(controls.dimensionsEnabled);

	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(7, nativeScanSetup(&edited));
	TEST_ASSERT_EQUAL_INT(original.scan.lastTitleMode, edited.scan.lastTitleMode);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(loads_defaults_without_a_preferences_file);
	RUN_TEST(loads_program_preferences_when_envarc_is_absent);
	RUN_TEST(prefers_envarc_and_saves_the_preference_file_format);
	RUN_TEST(recovers_the_previous_copy_after_interrupted_save);
	RUN_TEST(keeps_envarc_bytes_after_a_failed_write);
	RUN_TEST(saves_defaults_to_progdir_when_no_preferences_exist);
	RUN_TEST(prefers_the_current_copy_over_a_leftover_previous_copy);
	RUN_TEST(recovers_progdir_preferences_and_clears_interrupted_save_files);
	RUN_TEST(maps_positive_controls_to_stored_values);
	RUN_TEST(ignores_malformed_integers_and_recovers_default_dimensions);
	RUN_TEST(applies_presets_and_custom_dimensions);
	RUN_TEST(rejects_invalid_visible_dimensions_and_retains_both_while_hidden);
	RUN_TEST(enables_controls_from_the_draft_and_preserves_unedited_fields);
	return UNITY_END();
}
