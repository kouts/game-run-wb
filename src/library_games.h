#ifndef LIBRARY_GAMES_H
#define LIBRARY_GAMES_H

#include <stddef.h>

/* Text capacities include the terminating NUL. */
enum {
	GAME_TITLE_CAPACITY = 128,
	GAME_PATH_CAPACITY = 256,
	GAME_GENRE_CAPACITY = 32,
	GAME_CHIPSET_CAPACITY = 16
};
#define GAME_PUBLISHER_CAPACITY 128
#define GAME_RECORD_HAS_METADATA 1
#define GAME_DEVELOPER_CAPACITY GAME_PUBLISHER_CAPACITY

enum GameMembership
{
	GAME_STANDALONE = -1, GAME_SCANNED = 0,
	/* Temporary states are never saved. A committed removal stays unseen until forgetRemovedGames(). */
	GAME_SCAN_UNSEEN = -32768, GAME_SCAN_RETARGET_SEEN
};

/* A library entry owns its text. A custom title overrides the discovered title. */
struct GameRecord
{
	struct GameRecord *next;
	struct GameMetadata *metadata;

	char title[GAME_TITLE_CAPACITY], customTitle[GAME_TITLE_CAPACITY];
	char path[GAME_PATH_CAPACITY];
	char genre[GAME_GENRE_CAPACITY], chipset[GAME_CHIPSET_CAPACITY];

	/* Keep the signed integers loaded from the library, including legacy flag values. */
	int instance, playCount;
	int favourite, recentlyPlayed, hidden, deleted;
	int year, players;
	/* One-based place in title order when last known. A hint that orderGameTitles() repairs. */
	unsigned int titleRank;
	/* The repository scan's index. Meaningless outside a scan. */
	struct GameRecord *scanNext;
	unsigned short scanHash;
	unsigned char newInDrawer;
};

static inline int gameIsStandalone(const struct GameRecord *game)
{
	return game->deleted == GAME_STANDALONE;
}

static inline int gameIsActive(const struct GameRecord *game)
{
	return game->deleted == GAME_SCANNED || gameIsStandalone(game);
}

enum GameClearField
{
	GAME_CLEAR_TITLE = 1, GAME_CLEAR_GENRE = 2, GAME_CLEAR_PUBLISHER = 4,
	GAME_CLEAR_DEVELOPER = 8, GAME_CLEAR_YEAR = 16, GAME_CLEAR_PLAYERS = 32,
	GAME_CLEAR_CHIPSET = 64, GAME_CLEAR_ALL = 127
};

/* Only games with credits or intentional clears have a metadata entry. */
struct GameMetadata
{
	unsigned char cleared, developerOffset;
	char credits[];
};

/* Zero-initialize a library. Each entry owns its optional metadata. */
struct GameLibrary
{
	struct GameRecord *first, *last;
};

extern struct GameLibrary liveGameLibrary;

/* Fixed-size records share the native Exec pool and do not need a size header. */
struct GameRecord *newGameRecord(void);
void freeGameRecord(struct GameRecord *game);
/* Copy every field, sharing the metadata. */
void copyGameRecord(struct GameRecord *to, const struct GameRecord *from);

/*
 * Append takes ownership of an entry from newGameRecord(). Borrowed entry and
 * text addresses stay valid until clear, or until a removed entry is forgotten.
 * Only the library changes the links.
 */
void gameLibraryAppend(struct GameLibrary *library, struct GameRecord *game);
/* Free the live entries left unseen by a committed removal, after views stop borrowing them. */
void forgetRemovedGames(void);
void gameLibraryClear(struct GameLibrary *library);
/* Prepare optional credits and clear flags before writing the library. */
struct GameMetadata *copyGameMetadata(const char *publisher, const char *developer, unsigned char cleared);
void replaceGameMetadata(struct GameRecord *game, struct GameMetadata *metadata);

/* Descriptive fields with values, using the GameClearField bits. */
unsigned char gamePresentFields(const struct GameRecord *game);

/* Stage the preferred title and return clear flags for the edited fields. */
unsigned char stageGameInfoEdit(struct GameRecord *draft, const struct GameRecord *game,
	const char *shownTitle, const char *editedTitle,
	const char *publisher, const char *developer);

static inline const char *metadataPublisher(const struct GameMetadata *metadata)
{
	return metadata && metadata->developerOffset ? metadata->credits : "";
}

static inline const char *metadataDeveloper(const struct GameMetadata *metadata)
{
	return metadata && metadata->developerOffset ? metadata->credits + metadata->developerOffset : "";
}

static inline const char *gamePublisher(const struct GameRecord *game)
{
	return metadataPublisher(game->metadata);
}

/* Play history keeps this many distinct games, ranked 1 for the newest. Other games hold 0. */
enum { RECENT_GAMES = 10 };

/* Fill recent with the active games in play history, hidden ones included, newest first. Ranks left
 * apart by removed games close up, and equal ranks keep library order. Return how many there are. */
size_t gatherRecentGames(struct GameRecord *first, struct GameRecord *recent[RECENT_GAMES]);
/* Put a counted launch first in play history. The others follow in order, and the eleventh leaves. */
void recordRecentGame(struct GameRecord *first, struct GameRecord *played);

/* A merge sort that leaves ordered ranges alone, so a nearly ordered list takes about one pass.
 * Equal games keep their order. spare holds half the games. */
typedef int (*GameOrder)(const struct GameRecord *left, const struct GameRecord *right);
void sortGames(struct GameRecord **games, size_t count, struct GameRecord **spare, GameOrder compare);

/* A duplicate path resolves to the earliest entry, even if marked deleted. */
struct GameRecord *gameLibraryFindPath(const struct GameLibrary *library, const char *path);

#endif
