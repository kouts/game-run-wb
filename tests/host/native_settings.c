#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "native_settings.h"
#include "unity.h"

static const char global[] = "ENVARC:whd-launcher.prefs";
static const char local[] = "PROGDIR:whd-launcher.prefs";
static const char localPrevious[] = "PROGDIR:whd-launcher.prefs.previous";
static const char localPending[] = "PROGDIR:whd-launcher.prefs.pending";
static const char localLock[] = "PROGDIR:whd-launcher.prefs.lock";
static const char previous[] = "ENVARC:whd-launcher.prefs.previous";
static const char pending[] = "ENVARC:whd-launcher.prefs.pending";
static const char localFixture[] = "filter_use_enter=0\nstart_with_favorites=1";
/* Unknown keys, CRLF and an unterminated last line are read and not saved back. */
static const char editedFixture[] = "save_stats_on_exit=0\r\nunknown_option=1\r\n"
	"unknown_last=2";
static const char savedFixture[] = "filter_use_enter=1\nhide_side_panel=1\n"
	"start_with_favorites=0\nsave_stats_on_exit=0\n";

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
	memset(&settings, 0xa5, sizeof(settings));
	loadNativeSettings(&settings);
	TEST_ASSERT_EQUAL_INT(1, settings.searchOnEnter);
	TEST_ASSERT_EQUAL_INT(1, settings.saveStatsOnExit);
	TEST_ASSERT_FALSE(settings.hideDetailsAtStartup);
	TEST_ASSERT_FALSE(settings.startWithFavourites);
}

static void skips_an_overlong_preference_and_resumes_at_the_next_line(void)
{
	/* The tail at the next buffer boundary must not be read as a new key. */
	char data[511 + sizeof(localFixture)];
	memset(data, 'x', 511);
	memcpy(data + 511, localFixture, sizeof(localFixture));
	writeFile(global, data);
	struct NativeSettings settings;
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.searchOnEnter);
	TEST_ASSERT_TRUE(settings.startWithFavourites);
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
	settings.hideDetailsAtStartup = 0;
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	TEST_ASSERT_EQUAL_INT(-1, access(previous, F_OK));
	loadNativeSettings(&settings);
	TEST_ASSERT_FALSE(settings.hideDetailsAtStartup);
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
}

static void leaves_a_drawer_at_the_envarc_path_untouched(void)
{
	struct NativeSettings settings;
	loadNativeSettings(&settings);
	TEST_ASSERT_EQUAL_INT(0, mkdir(global, 0700));
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	TEST_ASSERT_EQUAL_INT(0, rmdir(global));
	TEST_ASSERT_EQUAL_INT(0, access(local, F_OK));
}

static void saves_defaults_to_progdir_when_no_preferences_exist(void)
{
	struct NativeSettings settings;
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	assertFile(local, "filter_use_enter=1\nhide_side_panel=0\n"
		"start_with_favorites=0\nsave_stats_on_exit=1\n");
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
	TEST_ASSERT_TRUE(saveNativeSettings(&settings));
	assertFile(local, savedFixture);
	TEST_ASSERT_EQUAL_INT(-1, access(localPrevious, F_OK));
	TEST_ASSERT_EQUAL_INT(-1, access(localPending, F_OK));
	TEST_ASSERT_EQUAL_INT(-1, access(localLock, F_OK));
	TEST_ASSERT_EQUAL_INT(-1, access(global, F_OK));
}

static void ignores_malformed_integers(void)
{
	struct NativeSettings settings;
	writeFile(global, "hide_side_panel=2147483648\nfilter_use_enter=0invalid\n");
	loadNativeSettings(&settings);
	TEST_ASSERT_TRUE(settings.searchOnEnter);
	TEST_ASSERT_FALSE(settings.hideDetailsAtStartup);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(loads_defaults_without_a_preferences_file);
	RUN_TEST(skips_an_overlong_preference_and_resumes_at_the_next_line);
	RUN_TEST(loads_program_preferences_when_envarc_is_absent);
	RUN_TEST(prefers_envarc_and_saves_the_preference_file_format);
	RUN_TEST(recovers_the_previous_copy_after_interrupted_save);
	RUN_TEST(keeps_envarc_bytes_after_a_failed_write);
	RUN_TEST(leaves_a_drawer_at_the_envarc_path_untouched);
	RUN_TEST(saves_defaults_to_progdir_when_no_preferences_exist);
	RUN_TEST(prefers_the_current_copy_over_a_leftover_previous_copy);
	RUN_TEST(recovers_progdir_preferences_and_clears_interrupted_save_files);
	RUN_TEST(ignores_malformed_integers);
	return UNITY_END();
}
