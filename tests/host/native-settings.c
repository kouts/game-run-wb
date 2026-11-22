#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nativeSettings.h"
#include "unity.h"

static const char global[] = "ENVARC:igame.prefs";
static const char local[] = "PROGDIR:igame.prefs";
static const char previous[] = "ENVARC:igame.prefs.previous";
static const char pending[] = "ENVARC:igame.prefs.pending";
static const char localFixture[] = "filter_use_enter=0\nstart_with_favorites=1";
static const char legacyFixture[] = "save_stats_on_exit=0\r\nuse_igame.data_title=0\r\n"
	"titles_from_dirs=0\r\nno_smart_spaces=1\r\nscreenshot_width=272\r\n"
	"screenshot_height=400\r\nlast_scan_setup=5";
static const char savedFixture[] = "no_guigfx=1\nfilter_use_enter=1\nhide_side_panel=1\n"
	"start_with_favorites=0\nsave_stats_on_exit=0\nno_smart_spaces=1\n"
	"titles_from_dirs=0\nhide_screenshots=0\nscreenshot_width=272\nscreenshot_height=400\n"
	"use_igame.data_title=0\nlast_scan_setup=5\n";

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
	igame_settings settings;
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.filter_use_enter);
	TEST_ASSERT_TRUE(settings.save_stats_on_exit);
	TEST_ASSERT_TRUE(settings.hide_screenshots);
	TEST_ASSERT_TRUE(settings.titles_from_dirs);
	TEST_ASSERT_TRUE(settings.useIgameDataTitle);
	TEST_ASSERT_FALSE(settings.hide_side_panel);
	TEST_ASSERT_FALSE(settings.start_with_favorites);
	TEST_ASSERT_FALSE(settings.no_smart_spaces);
	TEST_ASSERT_TRUE(settings.no_guigfx);
	TEST_ASSERT_EQUAL_INT(160, settings.screenshot_width);
	TEST_ASSERT_EQUAL_INT(128, settings.screenshot_height);
	TEST_ASSERT_EQUAL_INT(3, settings.lastScanSetup);
}

static void loads_program_preferences_when_envarc_is_absent(void)
{
	igame_settings settings;
	writeFile(local, localFixture);
	loadNativeSettings(&settings);
	TEST_ASSERT_FALSE(settings.filter_use_enter);
	TEST_ASSERT_TRUE(settings.start_with_favorites);
}

static void prefers_envarc_and_preserves_legacy_file_format(void)
{
	igame_settings settings;
	writeFile(local, localFixture);
	writeFile(global, legacyFixture);
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.filter_use_enter);
	TEST_ASSERT_FALSE(settings.start_with_favorites);
	TEST_ASSERT_FALSE(settings.save_stats_on_exit);
	TEST_ASSERT_FALSE(settings.useIgameDataTitle);
	TEST_ASSERT_FALSE(settings.titles_from_dirs);
	TEST_ASSERT_TRUE(settings.no_smart_spaces);
	TEST_ASSERT_EQUAL_INT(0, nativeScanSetup(&settings));
	TEST_ASSERT_EQUAL_INT(5, settings.lastScanSetup);
	TEST_ASSERT_EQUAL_INT(272, settings.screenshot_width);
	TEST_ASSERT_EQUAL_INT(400, settings.screenshot_height);
	settings.hide_screenshots = 0;
	settings.hide_side_panel = 1;
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	assertFile(global, savedFixture);
	assertFile(local, localFixture);
}

static void recovers_the_previous_copy_after_interrupted_save(void)
{
	igame_settings settings;
	writeFile(local, localFixture);
	writeFile(previous, savedFixture);
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.hide_side_panel);
	TEST_ASSERT_FALSE(settings.hide_screenshots);
	TEST_ASSERT_EQUAL_INT(272, settings.screenshot_width);
	TEST_ASSERT_EQUAL_INT(400, settings.screenshot_height);
	settings.hide_side_panel = 0;
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	TEST_ASSERT_EQUAL_INT(-1, access(previous, F_OK));
	loadNativeSettings(&settings);
	TEST_ASSERT_FALSE(settings.hide_side_panel);
	TEST_ASSERT_FALSE(settings.hide_screenshots);
	assertFile(local, localFixture);
}

static void keeps_envarc_bytes_after_a_failed_write(void)
{
	igame_settings settings;
	writeFile(global, savedFixture);
	TEST_ASSERT_EQUAL_INT(0, mkdir(pending, 0700));
	loadNativeSettings(&settings);
	settings.hide_side_panel = 0;
	TEST_ASSERT_FALSE(saveNativeSettings(&settings));
	assertFile(global, savedFixture);
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.hide_side_panel);
	TEST_ASSERT_FALSE(settings.hide_screenshots);
}

static void ignores_malformed_integers_and_recovers_default_dimensions(void)
{
	igame_settings settings;
	writeFile(global, "screenshot_width=-1\nscreenshot_height=2147483648\n"
		"filter_use_enter=0invalid\nuse_igame.data_title=0\nlast_scan_setup=0\n"
		"no_smart_spaces=1\n");
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.filter_use_enter);
	TEST_ASSERT_EQUAL_INT(160, settings.screenshot_width);
	TEST_ASSERT_EQUAL_INT(128, settings.screenshot_height);
	TEST_ASSERT_EQUAL_INT(6, settings.lastScanSetup);
}

static void applies_presets_and_custom_dimensions(void)
{
	igame_settings original, edited;
	loadNativeSettings(&original);
	struct NativeSettingsDraft draft = { .screenshotSize = SCREENSHOT_SMALL };
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(160, edited.screenshot_width);
	TEST_ASSERT_EQUAL_INT(128, edited.screenshot_height);
	TEST_ASSERT_EQUAL_INT(SCREENSHOT_SMALL, nativeScreenshotSize(&edited));
	draft.screenshotSize = SCREENSHOT_LARGE;
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(320, edited.screenshot_width);
	TEST_ASSERT_EQUAL_INT(256, edited.screenshot_height);
	TEST_ASSERT_EQUAL_INT(SCREENSHOT_LARGE, nativeScreenshotSize(&edited));
	draft.screenshotSize = SCREENSHOT_CUSTOM;
	draft.width = 80;
	draft.height = 64;
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(80, edited.screenshot_width);
	TEST_ASSERT_EQUAL_INT(64, edited.screenshot_height);
	TEST_ASSERT_EQUAL_INT(SCREENSHOT_CUSTOM, nativeScreenshotSize(&edited));
}

static void rejects_invalid_visible_dimensions_and_retains_both_while_hidden(void)
{
	igame_settings original, edited = { .screenshot_width = 200, .screenshot_height = 250 };
	loadNativeSettings(&original);
	struct NativeSettingsDraft draft = { .screenshotSize = SCREENSHOT_CUSTOM, .width = -1, .height = 64 };
	TEST_ASSERT_FALSE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(200, edited.screenshot_width);
	TEST_ASSERT_EQUAL_INT(250, edited.screenshot_height);
	draft.hideScreenshots = TRUE;
	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_TRUE(edited.hide_screenshots);
	TEST_ASSERT_EQUAL_INT(160, edited.screenshot_width);
	TEST_ASSERT_EQUAL_INT(128, edited.screenshot_height);
}

static void enables_controls_from_the_draft_and_preserves_unedited_fields(void)
{
	igame_settings original, edited;
	loadNativeSettings(&original);
	original.show_url_links = 1;
	struct NativeSettingsDraft draft = { .screenshotSize = SCREENSHOT_CUSTOM, .width = 80, .height = 64 };
	struct NativeSettingsControls controls = nativeSettingsControls(&draft);
	TEST_ASSERT_TRUE(controls.presetEnabled);
	TEST_ASSERT_TRUE(controls.dimensionsEnabled);
	TEST_ASSERT_FALSE(controls.smartSpacesEnabled);

	draft.screenshotSize = SCREENSHOT_SMALL;
	draft.titlesFromDirs = TRUE;
	draft.noSmartSpaces = TRUE;
	draft.useDataTitle = TRUE;
	controls = nativeSettingsControls(&draft);
	TEST_ASSERT_TRUE(controls.presetEnabled);
	TEST_ASSERT_FALSE(controls.dimensionsEnabled);
	TEST_ASSERT_TRUE(controls.smartSpacesEnabled);
	draft.screenshotSize = SCREENSHOT_CUSTOM;
	draft.hideScreenshots = TRUE;
	controls = nativeSettingsControls(&draft);
	TEST_ASSERT_FALSE(controls.presetEnabled);
	TEST_ASSERT_FALSE(controls.dimensionsEnabled);

	TEST_ASSERT_TRUE(applyNativeSettingsDraft(&original, &draft, &edited));
	TEST_ASSERT_EQUAL_INT(7, nativeScanSetup(&edited));
	TEST_ASSERT_EQUAL_INT(original.lastScanSetup, edited.lastScanSetup);
	TEST_ASSERT_EQUAL_INT(original.no_guigfx, edited.no_guigfx);
	TEST_ASSERT_EQUAL_INT(original.show_url_links, edited.show_url_links);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(loads_defaults_without_a_preferences_file);
	RUN_TEST(loads_program_preferences_when_envarc_is_absent);
	RUN_TEST(prefers_envarc_and_preserves_legacy_file_format);
	RUN_TEST(recovers_the_previous_copy_after_interrupted_save);
	RUN_TEST(keeps_envarc_bytes_after_a_failed_write);
	RUN_TEST(ignores_malformed_integers_and_recovers_default_dimensions);
	RUN_TEST(applies_presets_and_custom_dimensions);
	RUN_TEST(rejects_invalid_visible_dimensions_and_retains_both_while_hidden);
	RUN_TEST(enables_controls_from_the_draft_and_preserves_unedited_fields);
	return UNITY_END();
}
