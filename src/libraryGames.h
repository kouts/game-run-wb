#ifndef GAMELAUNCH_LIBRARY_GAMES_H
#define GAMELAUNCH_LIBRARY_GAMES_H

/* Text capacities include the terminating NUL. */
enum {
	GAME_TITLE_CAPACITY = 128,
	GAME_PATH_CAPACITY = 256,
	GAME_GENRE_CAPACITY = 32,
	GAME_CHIPSET_CAPACITY = 16
};

/* A library entry owns its text. A custom title overrides the discovered title. */
struct GameRecord
{
	char title[GAME_TITLE_CAPACITY], customTitle[GAME_TITLE_CAPACITY];
	char path[GAME_PATH_CAPACITY];
	char genre[GAME_GENRE_CAPACITY], chipset[GAME_CHIPSET_CAPACITY];

	/* Keep the signed integers loaded from the library, including legacy flag values. */
	int instance, playCount;
	int favourite, recentlyPlayed, hidden, deleted;
	int year, players;

	struct GameRecord *next;
};

/* Zero-initialize a library. Its entries are linked in append order. */
struct GameLibrary
{
	struct GameRecord *first, *last;
};

extern struct GameLibrary liveGameLibrary;

/*
 * Append takes ownership of a separately allocated entry. Borrowed entry and
 * text addresses stay valid until clear. Only the library changes the links.
 */
void gameLibraryAppend(struct GameLibrary *library, struct GameRecord *game);
void gameLibraryClear(struct GameLibrary *library);

/* A duplicate path resolves to the earliest entry, even if marked deleted. */
struct GameRecord *gameLibraryFindPath(const struct GameLibrary *library, const char *path);
void gameLibraryAssignInstance(const struct GameLibrary *library, struct GameRecord *game);

#endif
