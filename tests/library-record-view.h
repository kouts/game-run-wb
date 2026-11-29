#ifndef TEST_LIBRARY_RECORD_VIEW_H
#define TEST_LIBRARY_RECORD_VIEW_H

/* Probes also compile inside archived source revisions. */
#if defined(LIBRARY_GAMES_H) || defined(GAMELAUNCH_LIBRARY_GAMES_H)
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

#endif
