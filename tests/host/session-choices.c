#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sessionChoices.h"
#include "chipsetList.h"
#include "genresList.h"
#include "slavesList.h"

#ifdef NDEBUG
#error "The session choices test requires assertions"
#endif

#undef malloc
#undef calloc
void *malloc(size_t);
void *calloc(size_t, size_t);

static unsigned int nodeRequests, labelRequests;
static int nodesBeforeFailure = -1;
static size_t labelCapacity;
static BOOL failLabels;
static const char localizedUnknown[] = "Inconnu";
static const char editorUnknown[] = "Unknown";

void *choiceTestMalloc(size_t size)
{
	assert(size == sizeof(genresList) || size == sizeof(chipsetList));
	nodeRequests++;
	if (nodesBeforeFailure == 0)
		return NULL;
	if (nodesBeforeFailure > 0)
		nodesBeforeFailure--;
	return malloc(size);
}

void *choiceTestCalloc(size_t count, size_t size)
{
	assert(size == sizeof(const char *));
	labelRequests++;
	labelCapacity = count;
	return failLabels ? NULL : calloc(count, size);
}

static void expectAllocations(unsigned int nodes, unsigned int labels, size_t capacity)
{
	assert(nodeRequests == nodes && labelRequests == labels && labelCapacity == capacity);
	nodeRequests = labelRequests = 0;
	labelCapacity = 0;
}

static slavesList *addGame(const char *genre, const char *chipset)
{
	slavesList *record = calloc(1, sizeof(*record));
	assert(record && strlen(genre) < sizeof(record->genre) && strlen(chipset) < sizeof(record->chipset));
	strcpy(record->genre, genre);
	strcpy(record->chipset, chipset);
	slavesListAddTail(record);
	return record;
}

static void expectGenres(const char *const *expected)
{
	const genresList *genre = getGenresListHead();
	for (; *expected; expected++, genre = genre->next)
		assert(genre && !strcmp(genre->title, *expected));
	assert(!genre);
}

static void expectChipsets(const char *const *expected)
{
	const chipsetList *chipset = getChipsetListHead();
	for (; *expected; expected++, chipset = chipset->next)
		assert(chipset && !strcmp(chipset->title, *expected));
	assert(!chipset);
}

static void expectEditor(const char *current, const char *const *expected, ULONG selected, size_t capacity)
{
	struct GenreChoices choices = {0};
	assert(loadSessionGenreChoices(&choices, current, editorUnknown));
	assert(choices.labels[0] == editorUnknown && choices.selected == selected);
	size_t count = 0;
	while (expected[count])
	{
		assert(count < choices.count && !strcmp(choices.labels[count], expected[count]));
		count++;
	}
	assert(choices.count == count && !choices.labels[count]);
	expectAllocations(0, 1, capacity);
	free(choices.labels);
}

static void writeGenres(const char *contents)
{
	FILE *file = fopen(DEFAULT_GENRES_FILE, "wb");
	assert(file && fputs(contents, file) >= 0 && fclose(file) == 0);
}

static void checkLearning(void)
{
	addGame("strategy", "ECS");
	slavesList *edited = addGame("Arcade", "AGA");
	slavesList *later = addGame("Strategy", "aga");
	addGame("Arcade", "ECS");
	addGame("", "");

	writeGenres("Unlearned File Choice\n");
	expectEditor("Arcade", (const char *[]) { "Unknown", NULL }, 0, 2);
	assert(!getGenresListHead() && !getChipsetListHead());
	assert(remove(DEFAULT_GENRES_FILE) == 0);

	assert(learnSessionGenres(NULL, localizedUnknown));
	expectAllocations(4, 0, 0);
	expectGenres((const char *[]) { "Arcade", "Inconnu", "Strategy", "strategy", NULL });
	assert(learnSessionChipsets(NULL));
	expectAllocations(3, 0, 0);
	expectChipsets((const char *[]) { "ECS", "AGA", "aga", NULL });
	const genresList *arcade = getGenresListHead();

	strcpy(edited->genre, "Adventure");
	strcpy(edited->chipset, "CD32");
	strcpy(later->genre, "Deferred");
	strcpy(later->chipset, "CDTV");
	char longest[MAX_GENRE_NAME_SIZE];
	memset(longest, 'z', sizeof(longest) - 1);
	longest[sizeof(longest) - 1] = '\0';
	FILE *file = fopen(DEFAULT_GENRES_FILE, "wb");
	assert(file);
	assert(fprintf(file, "File Genre\r\n\r\n\nArcade\nUnknown\n%s\r\n", longest) > 0);
	for (int i = 0; i < MAX_GENRE_NAME_SIZE; i++)
		assert(fputc('a', file) != EOF);
	assert(fputc('\n', file) != EOF);
	for (int i = 0; i < MAX_GENRE_NAME_SIZE + 1; i++)
		assert(fputc('b', file) != EOF);
	assert(fputs("Ghost Tail\nLast Genre", file) >= 0 && fclose(file) == 0);

	assert(learnSessionGenres(edited, localizedUnknown));
	expectAllocations(5, 0, 0);
	expectGenres((const char *[]) {
		"Adventure", "Arcade", "File Genre", "Inconnu", "Last Genre", "Strategy", "Unknown",
		"strategy", longest, NULL
	});
	assert(getGenresListHead()->next == arcade);
	assert(learnSessionChipsets(edited));
	expectAllocations(1, 0, 0);
	expectChipsets((const char *[]) { "ECS", "AGA", "aga", "CD32", NULL });
	expectEditor("Strategy", (const char *[]) {
		"Unknown", "Adventure", "Arcade", "File Genre", "Inconnu", "Last Genre", "Strategy",
		"strategy", longest, NULL
	}, 6, 11);

	assert(learnSessionGenres(NULL, localizedUnknown) && learnSessionChipsets(NULL));
	expectAllocations(2, 0, 0);
	assert(genresListSearchByTitle("Deferred", MAX_GENRE_NAME_SIZE));
	expectChipsets((const char *[]) { "ECS", "AGA", "aga", "CD32", "CDTV", NULL });
	assert(remove(DEFAULT_GENRES_FILE) == 0);
	assert(learnSessionGenres(NULL, localizedUnknown) && learnSessionChipsets(NULL));
	expectAllocations(0, 0, 0);
	assert(genresListSearchByTitle("File Genre", MAX_GENRE_NAME_SIZE));
	emptySlavesList();
	emptyGenresList();
	emptyChipsetList();
}

static void checkFailures(void)
{
	slavesList *edited = addGame("Arcade", "OCS");
	writeGenres("External\n");
	nodesBeforeFailure = 0;
	assert(!learnSessionGenres(edited, localizedUnknown));
	expectAllocations(1, 0, 0);
	assert(!getGenresListHead());

	nodesBeforeFailure = 1;
	assert(!learnSessionGenres(edited, localizedUnknown));
	expectAllocations(2, 0, 0);
	expectGenres((const char *[]) { "Arcade", NULL });
	assert(!learnSessionChipsets(edited));
	expectAllocations(1, 0, 0);
	assert(!getChipsetListHead());

	nodesBeforeFailure = -1;
	assert(learnSessionGenres(edited, localizedUnknown) && learnSessionChipsets(edited));
	expectAllocations(3, 0, 0);
	expectGenres((const char *[]) { "Arcade", "External", "Inconnu", NULL });
	expectChipsets((const char *[]) { "OCS", NULL });

	struct GenreChoices choices = {0};
	failLabels = TRUE;
	assert(!loadSessionGenreChoices(&choices, "Arcade", editorUnknown) && !choices.labels);
	expectAllocations(0, 1, 5);
	failLabels = FALSE;
	expectEditor("Arcade", (const char *[]) { "Unknown", "Arcade", "External", "Inconnu", NULL }, 1, 5);
	emptySlavesList();
	emptyGenresList();
	emptyChipsetList();
}

static void checkHiddenLearning(void)
{
	slavesList *edited = addGame("Initial", "OCS");
	slavesList *later = addGame("Other", "AGA");
	writeGenres("Hidden File\n");
	assert(refreshHiddenSessionGenres(edited, localizedUnknown));
	assert(refreshHiddenSessionGenres(NULL, localizedUnknown));
	expectAllocations(0, 0, 0);
	assert(!getGenresListHead() && !getChipsetListHead());

	nodesBeforeFailure = 0;
	assert(!ensureHiddenSessionGenres(localizedUnknown));
	expectAllocations(1, 0, 0);
	nodesBeforeFailure = -1;
	assert(ensureHiddenSessionGenres(localizedUnknown));
	expectAllocations(4, 0, 0);
	expectGenres((const char *[]) { "Hidden File", "Inconnu", "Initial", "Other", NULL });

	writeGenres("Fresh File\n");
	assert(ensureHiddenSessionGenres(localizedUnknown));
	expectAllocations(0, 0, 0);
	strcpy(edited->genre, "Edited");
	strcpy(later->genre, "Scanned");
	assert(refreshHiddenSessionGenres(edited, localizedUnknown));
	expectAllocations(2, 0, 0);
	expectGenres((const char *[]) { "Edited", "Fresh File", "Hidden File", "Inconnu", "Initial", "Other", NULL });

	writeGenres("Scan File\n");
	assert(refreshHiddenSessionGenres(NULL, localizedUnknown));
	assert(refreshHiddenSessionGenres(edited, localizedUnknown));
	expectAllocations(0, 0, 0);
	assert(ensureHiddenSessionGenres(localizedUnknown));
	expectAllocations(2, 0, 0);
	expectGenres((const char *[]) {
		"Edited", "Fresh File", "Hidden File", "Inconnu", "Initial", "Other", "Scan File", "Scanned", NULL
	});
	assert(ensureHiddenSessionGenres(localizedUnknown) && !getChipsetListHead());
	expectAllocations(0, 0, 0);
	emptySlavesList();
	emptyGenresList();
}

int main(void)
{
	checkLearning();
	checkFailures();
	puts("PASS: session learning, genre file edges, retained order, editor labels and allocation failures");
	checkHiddenLearning();
	puts("PASS: hidden genres learn on first use, refresh one edited row and defer post-scan learning");
	return 0;
}
