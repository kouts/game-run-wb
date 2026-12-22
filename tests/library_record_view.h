#ifndef TEST_LIBRARY_RECORD_VIEW_H
#define TEST_LIBRARY_RECORD_VIEW_H

/* Probes also compile inside archived source revisions. */
#if !defined(_SLAVES_LIST_H)
typedef struct GameRecord ProbeGameRecord;
#define probeLibraryFirst() (liveGameLibrary.first)
#define probeGameNext(game) ((game)->next)
#define probeCustomTitle(game) ((game)->customTitle)
#define probePlayCount(game) ((game)->playCount)
#define probeRecentlyPlayed(game) ((game)->recentlyPlayed)
#else
typedef slavesList ProbeGameRecord;
#define probeLibraryFirst() getSlavesListHead()
#ifdef slavesListNext
#define probeGameNext(game) slavesListNext(game)
#else
#define probeGameNext(game) ((game)->next)
#endif
#define probeCustomTitle(game) ((game)->user_title)
#define probePlayCount(game) ((game)->times_played)
#define probeRecentlyPlayed(game) ((game)->last_played)
#endif

#ifdef GAME_RECORD_HAS_METADATA
#define probeGamePublisher(game) gamePublisher(game)
#define probeGameMetadata(game) ((game)->metadata)
#elif defined(GAME_PUBLISHER_CAPACITY)
#define probeGamePublisher(game) gamePublisher(&liveGameLibrary, (game))
#define probeGameMetadata(game) gameMetadata(&liveGameLibrary, (game))
#else
#define probeGamePublisher(game) NULL
#endif

#ifdef GAME_DEVELOPER_CAPACITY
#define probeGameDeveloper(game) metadataDeveloper(probeGameMetadata(game))
static inline unsigned int probeGameClearMask(const ProbeGameRecord *game)
{
	const struct GameMetadata *metadata = probeGameMetadata(game);
	return metadata ? metadata->cleared : 0;
}
#else
#define probeGameDeveloper(game) NULL
#define probeGameClearMask(game) 0u
#endif

#endif
