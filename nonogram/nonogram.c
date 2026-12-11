// 25x25 nonogram solver

// ------------------------- [[ includes/defines ]] -------------------------

// includes
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include <stddef.h>

// defines
#define BOARD_SIZE 25
#define MAX_CLUES (BOARD_SIZE + 1) / 2 // 1 1 1 1 ... 1 = 13 * 1s

#define FIRST_PUZZLE 1
#define LAST_PUZZLE 200

#define SHOULD_PRINT_STEPS false

#define FULL_LINE_MASK \
    ((UINT32_C(1) << BOARD_SIZE) - UINT32_C(1))

#define PATTERN_CACHE_BUCKETS 4096

/*
 * 限制永久快取最多使用 256 MB。
 *
 * 超過後，新建立的 PatternSet 仍可供當次 SolveLine 使用，
 * 但不會永久留在 cache 中。
 */
#define PATTERN_CACHE_MAX_BYTES \
    ((size_t)256 * 1024 * 1024)

#define LINE_STATE_CACHE_CAPACITY (UINT32_C(1) << 19)
#define LINE_STATE_CACHE_MASK (LINE_STATE_CACHE_CAPACITY - 1)
#define LINE_STATE_CACHE_PROBE_LIMIT 16

#define ENABLE_LINE_STATE_CACHE 1

#define MEMO_UNVISITED -1
#define MEMO_FALSE 0
#define MEMO_TRUE 1

#define LINE_TASK_COUNT (BOARD_SIZE * 2)


// ------------------------- [[ enum/struct ]] -------------------------

// enums
typedef enum {
    EMPTY = 0,
    BLACK = 1,
    UNKNOWN = 2
} CellState;

typedef enum {
    SELECT_CELL_OK,
    SELECT_CELL_SOLVED,
    SELECT_CELL_CONTRADICTION
} SelectCellStatus;

typedef enum {
    BEST_LINE_NONE,
    BEST_LINE_ROW,
    BEST_LINE_COL
} BestLineType;

typedef enum {
    PROPAGATION_CONTRADICTION, // at least one line no ans
    PROPAGATION_STABLE, // cant get new info but still got unknown
    PROPAGATION_SOLVED // all cells are solved
} PropagationStatus;

typedef enum {
    PROBE_CONTRADICTION, // no ans
    PROBE_NO_CHANGE, // no new info
    PROBE_CHANGED, // updated
    PROBE_SOLVED // solved
} ProbeStatus;

typedef enum {
    BACKTRACK_SOLVED,
    BACKTRACK_NO_SOLUTION,
    BACKTRACK_CUTOFF,
    BACKTRACK_ERROR
} BacktrackingStatus;

typedef enum {
    VALUE_MOST_COMMON_FIRST,
    VALUE_LEAST_COMMON_FIRST
} ValueOrder;

// structs
typedef struct {
    unsigned long long fixDPCalls;
    unsigned long long isLineFixableCalls;
    unsigned long long solveLineCalls;
    unsigned long long propagateCalls;
    unsigned long long probeCellCalls;
    unsigned long long fullyProbeCalls;
    unsigned long long backtrackNodes;
} PerformanceStats;

typedef struct {
    int count; // r = number of black segments in the line
    int clue[MAX_CLUES]; // d = lengths of the ith black segments
} Clue; // description

typedef struct {
    CellState board[BOARD_SIZE][BOARD_SIZE]; // i = row, j = col

    Clue rowClues[BOARD_SIZE];
    Clue colClues[BOARD_SIZE];
} Puzzle;

typedef uint32_t LinePattern;

typedef struct {
    const Clue *clue;

    /*
     * 原始 line 中已確定為 BLACK／EMPTY 的格子。
     */
    LinePattern knownBlack;
    LinePattern knownEmpty;

    /*
     * 所有合法排列中：
     *
     * anyBlack：至少有一個排列是 BLACK 的位置
     * allBlack：每一個排列都是 BLACK 的位置
     */
    LinePattern anyBlack;
    LinePattern allBlack;

    unsigned int validCount;

    /*
     * suffixRequired[i] 表示從 clue[i] 到最後，
     * 至少需要多少格。
     */
    int suffixRequired[MAX_CLUES + 1];
} LinePatternSearch;

typedef struct PatternSet {
    int clueCount;
    int clues[MAX_CLUES];

    LinePattern *patterns;
    size_t patternCount;
    size_t patternCapacity;

    /*
     * hash bucket 中的下一個節點。
     */
    struct PatternSet *next;
} PatternSet;

typedef struct {
    PatternSet *buckets[PATTERN_CACHE_BUCKETS];

    size_t entryCount;
    size_t patternCount;
    size_t memoryBytes;

    unsigned long long hits;
    unsigned long long misses;
    unsigned long long uncachedBuilds;
} PatternCache;

typedef struct {
    PatternSet *set;
    const Clue *clue;

    int suffixRequired[MAX_CLUES + 1];

    bool failed;
} PatternBuilder;

typedef struct {
    PatternSet *set;

    /*
     * true 表示這不是 cache 所擁有的，
     * 使用完後要自行釋放。
     */
    bool temporary;
} PatternHandle;

typedef struct {
    bool occupied;

    /*
     * PatternSet 在整個 pattern cache 生命週期內
     * 位址固定，因此可作為 clue 身分。
     */
    const PatternSet *patternSet;

    LinePattern knownBlack;
    LinePattern knownEmpty;

    /*
     * 過濾後的結果。
     */
    LinePattern anyBlack;
    LinePattern allBlack;
    uint32_t validCount;

} LineStateCacheEntry;

typedef struct {
    LineStateCacheEntry *entries;

    unsigned long long hits;
    unsigned long long misses;
    unsigned long long inserts;
    unsigned long long replacements;
} LineStateCache;

typedef struct {
    unsigned long long lineHits;
    unsigned long long lineMisses;
    unsigned long long lineReplacements;
    unsigned long long patternScanCalls;
    unsigned long long patternChecks;
} CacheStatsSnapshot;

typedef struct {
    bool feasible; // has answer or not
    CellState cells[BOARD_SIZE]; // what it looks

    /*
     * 與目前 line 相容的合法 pattern 數量。
     */
    uint32_t candidateCount;

    /*
     * blackCandidateCount[i]：
     * 在所有合法候選 patterns 中，
     * 第 i 格為 BLACK 的 pattern 數量。
     */
    uint32_t blackCandidateCount[BOARD_SIZE];
} LineResult;

typedef struct {
    uint32_t validCount;
    uint32_t blackCount[BOARD_SIZE];
} LineCandidateStats;

typedef struct {
    int tasks[LINE_TASK_COUNT];
    int head;
    int tail;
    int count;

    /*
     * queued[task] 表示該工作目前是否已在佇列中，
     * 避免同一條線重複加入。
     */
    bool queued[LINE_TASK_COUNT];
} LineQueue; // circular queue

typedef struct {
    unsigned long long nodes;
    unsigned long long branches;
    unsigned long long contradictions;
    int maxDepth;
    unsigned long long nodeLimit;
} BacktrackingStats;


// ------------------------- [[ gloabal vars ]] -------------------------

static PerformanceStats performanceStats;
static PatternCache patternCache;
static LineStateCache lineStateCache;
static unsigned long long patternChecks = 0;
static unsigned long long patternScanCalls = 0;
static size_t maximumPatternSetSize = 0;
FILE *input;

// ------------------------- [[ functions ]] -------------------------

// ------------ [[ general ]] ------------

Puzzle *CreatePuzzle() {

    Puzzle *puzzle = malloc(sizeof(*puzzle));

    // init board to unknown
    for (int row = 0; row < BOARD_SIZE; row++) {

        for (int col = 0; col < BOARD_SIZE; col++) {
            puzzle->board[row][col] = UNKNOWN;
        }

    }

    if (SHOULD_PRINT_STEPS) {
        printf("puzzle created\n");
    }

    return puzzle;

}

CellState GetCell(Puzzle *puzzle, int row, int col) {
    return puzzle->board[row][col];
}

void SetBoard(
    Puzzle *puzzle,
    int row,
    int col,
    CellState state)
{
    puzzle->board[row][col] = state;
}

void CopyRowToLine(const Puzzle *puzzle, int row, CellState line[BOARD_SIZE]) {

    for (int col = 0; col < BOARD_SIZE; col++) {
        line[col] = puzzle->board[row][col];
    }

}

void CopyColToLine(const Puzzle *puzzle, int col, CellState line[BOARD_SIZE]) {

    for (int row = 0; row < BOARD_SIZE; row++) {
        line[row] = puzzle->board[row][col];
    }
    
}

// read clues for current puzzle, former 25 = row clues, later 25 = col clues
void ReadClues(int puzzleNum, Puzzle *puzzle) {

    if (SHOULD_PRINT_STEPS) {
        printf("reading clues for puzzle number: %d\n", puzzleNum);
    }

    char line[256];

    // read a line
    while (fgets(line, sizeof(line), input) != NULL) {

        // puzzle number found
        if (line[0] == '$') {

            int num = 0;

            if (sscanf(line + 1, "%d", &num) == 1) {

                if (num == puzzleNum) {

                    // store clues (first 25 lines are row clues, later 25 lines are column clues)
                    for (int i = 0; i < BOARD_SIZE; i++) {

                        // former 25 for row clues
                        if (fgets(line, sizeof(line), input) == NULL) {
                            break;
                        }

                        int clueCount = 0;

                        char *token = strtok(line, "\t\n"); // split line into tokens

                        while (token != NULL && clueCount < MAX_CLUES) {

                            puzzle->rowClues[i].clue[clueCount] = atoi(token);
                            clueCount++;
                            token = strtok(NULL, "\t\n");

                        }

                        puzzle->rowClues[i].count = clueCount;

                    }

                    // later 25 for column clues
                    for (int j = 0; j < BOARD_SIZE; j++) {

                        if (fgets(line, sizeof(line), input) == NULL) {
                            break;
                        }

                        int clueCount = 0;
                        char *token = strtok(line, "\t\n"); // split line into tokens

                        while (token != NULL && clueCount < MAX_CLUES) {

                            puzzle->colClues[j].clue[clueCount] = atoi(token);
                            clueCount++;
                            token = strtok(NULL, "\t\n");

                        }

                        puzzle->colClues[j].count = clueCount;

                    }

                    if (SHOULD_PRINT_STEPS) {
                        printf("clues read successfully for puzzle number: %d\n", puzzleNum);
                    }

                    break;

                }

            }

        }

    }

}

void PrintBoard(Puzzle *puzzle) {

    for (int row = 0; row < BOARD_SIZE; row++) {

        for (int col = 0; col < BOARD_SIZE; col++) {

            CellState cell = GetCell(puzzle, row, col);

            if (cell == EMPTY) {
                printf("0");
            } else if (cell == BLACK) {
                printf("1");
            } else {
                printf("u");
            }

            if (col != BOARD_SIZE - 1) {
                printf("\t");
            }
        }

        printf("\n");
    }

}

void PrintLine(const CellState line[BOARD_SIZE]) {

    for (int i = 0; i < BOARD_SIZE; i++) {

        CellState cell = line[i];

        if (cell == EMPTY) {
            printf("0");
        } else if (cell == BLACK) {
            printf("1");
        } else {
            printf("u");
        }
        
    }

    printf("\n");

}

void ShowExeTime(clock_t start, clock_t end) {
    double exeTime = (double)(end - start) / CLOCKS_PER_SEC;
    printf("%6.3f s\n", exeTime);
}

bool ValidateSolvedLine(
    const CellState line[BOARD_SIZE],
    const Clue *clue)
{
    if (line == NULL || clue == NULL) {
        return false;
    }

    int clueIndex = 0;
    int runLength = 0;

    /*
     * i == BOARD_SIZE 時視為額外的 EMPTY，
     * 用來結束尾端黑段。
     */
    for (int i = 0; i <= BOARD_SIZE; i++) {
        CellState state =
            i < BOARD_SIZE ? line[i] : EMPTY;

        if (state != BLACK && state != EMPTY) {
            return false;
        }

        if (state == BLACK) {
            runLength++;
        }
        else if (runLength > 0) {
            if (clueIndex >= clue->count) {
                return false;
            }

            if (clue->clue[clueIndex] != runLength) {
                return false;
            }

            clueIndex++;
            runLength = 0;
        }
    }

    return clueIndex == clue->count;
}

bool ValidateSolvedPuzzle(const Puzzle *puzzle) {
    
    if (puzzle == NULL) {
        return false;
    }

    CellState line[BOARD_SIZE];

    for (int row = 0; row < BOARD_SIZE; row++) {
        CopyRowToLine(
            puzzle,
            row,
            line);

        if (!ValidateSolvedLine(
                line,
                &puzzle->rowClues[row])) {
            return false;
        }
    }

    for (int col = 0; col < BOARD_SIZE; col++) {
        CopyColToLine(
            puzzle,
            col,
            line);

        if (!ValidateSolvedLine(
                line,
                &puzzle->colClues[col])) {
            return false;
        }
    }

    return true;
}

bool WritePuzzleAnswer(
    const char *fileName,
    const Puzzle *puzzle,
    int puzzleNumber)
{
    FILE *out = fopen(fileName, "w");

    if (out == NULL) {
        return false;
    }

    fprintf(out, "$%d\n", puzzleNumber);

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            CellState state =
                puzzle->board[row][col];

            if (state == EMPTY) {
                fputc('0', out);
            }
            else if (state == BLACK) {
                fputc('1', out);
            }
            else {
                fputc('?', out);
            }

            if (col + 1 < BOARD_SIZE) {
                fputc('\t', out);
            }
        }

        fputc('\n', out);
    }

    bool succeeded = !ferror(out);

    if (fclose(out) != 0) {
        succeeded = false;
    }

    return succeeded;
}

static CacheStatsSnapshot TakeCacheStatsSnapshot(void)
{
    CacheStatsSnapshot snapshot;

    snapshot.lineHits =
        lineStateCache.hits;

    snapshot.lineMisses =
        lineStateCache.misses;

    snapshot.lineReplacements =
        lineStateCache.replacements;

    snapshot.patternScanCalls =
        patternScanCalls;

    snapshot.patternChecks =
        patternChecks;

    return snapshot;
}

static int CountUnknownCells(
    const Puzzle *puzzle)
{
    int count = 0;

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            if (puzzle->board[row][col] == UNKNOWN) {
                count++;
            }
        }
    }

    return count;
}

// ------------ [[ pattern cache ]] ------------

static bool BuildKnownMasks(
    const CellState line[BOARD_SIZE],
    LinePattern *knownBlack,
    LinePattern *knownEmpty)
{
    if (line == NULL ||
        knownBlack == NULL ||
        knownEmpty == NULL) {
        return false;
    }

    *knownBlack = 0;
    *knownEmpty = 0;

    for (int i = 0; i < BOARD_SIZE; i++) {
        LinePattern bit =
            UINT32_C(1) << i;

        if (line[i] == BLACK) {
            *knownBlack |= bit;
        }
        else if (line[i] == EMPTY) {
            *knownEmpty |= bit;
        }
        else if (line[i] != UNKNOWN) {
            return false;
        }
    }

    return true;
}

static bool BuildSuffixRequired(
    LinePatternSearch *search)
{
    if (search == NULL || search->clue == NULL) {
        return false;
    }

    int count = search->clue->count;

    if (count < 0 || count > MAX_CLUES) {
        return false;
    }

    search->suffixRequired[count] = 0;

    for (int i = count - 1; i >= 0; i--) {
        int length = search->clue->clue[i];

        if (length <= 0 || length > BOARD_SIZE) {
            return false;
        }

        search->suffixRequired[i] =
            length +
            search->suffixRequired[i + 1];

        /*
         * 目前黑段與後面的黑段之間需要一格空白。
         */
        if (i + 1 < count) {
            search->suffixRequired[i]++;
        }
    }

    return search->suffixRequired[0] <= BOARD_SIZE;
}

static LinePattern MakeBlockMask(
    int start,
    int length)
{
    LinePattern block =
        (UINT32_C(1) << length) - UINT32_C(1);

    return block << start;
}

static void EnumerateLinePatterns(
    LinePatternSearch *search,
    int clueIndex,
    int minimumStart,
    LinePattern pattern)
{
    int clueCount = search->clue->count;

    /*
     * 所有 clue 都已經放完。
     */
    if (clueIndex == clueCount) {
        /*
         * pattern 必須包含所有已知 BLACK。
         *
         * 已知 EMPTY 已在放置每個黑段時檢查。
         */
        if ((pattern & search->knownBlack) !=
            search->knownBlack) {
            return;
        }

        search->validCount++;
        search->anyBlack |= pattern;
        search->allBlack &= pattern;

        return;
    }

    int blockLength =
        search->clue->clue[clueIndex];

    /*
     * 必須保留足夠空間放置目前及後續所有 clues。
     */
    int maximumStart =
        BOARD_SIZE -
        search->suffixRequired[clueIndex];

    for (int start = minimumStart;
         start <= maximumStart;
         start++) {

        LinePattern blockMask =
            MakeBlockMask(start, blockLength);

        /*
         * 黑段不可覆蓋已知 EMPTY。
         */
        if ((blockMask & search->knownEmpty) != 0) {
            continue;
        }

        /*
         * start 之前的位置，未來不可能再由後面的黑段覆蓋。
         *
         * 如果其中有已知 BLACK，但也沒有被先前的黑段覆蓋，
         * 這個排列可以立即排除。
         */
        LinePattern beforeStartMask =
            start == 0
                ? 0
                : ((UINT32_C(1) << start) -
                   UINT32_C(1));

        LinePattern uncoveredKnownBlack =
            search->knownBlack &
            beforeStartMask &
            ~pattern;

        if (uncoveredKnownBlack != 0) {
            continue;
        }

        LinePattern newPattern =
            pattern | blockMask;

        /*
         * 下一個黑段至少從目前黑段結束後一格開始，
         * 中間保留必要的 EMPTY。
         */
        int nextMinimumStart =
            start + blockLength + 1;

        EnumerateLinePatterns(
            search,
            clueIndex + 1,
            nextMinimumStart,
            newPattern);
    }
}

static uint64_t HashClue(const Clue *clue)
{
    /*
     * FNV-1a 類型的簡單 hash。
     */
    uint64_t hash = UINT64_C(1469598103934665603);

    hash ^= (uint64_t)clue->count;
    hash *= UINT64_C(1099511628211);

    for (int i = 0; i < clue->count; i++) {
        hash ^= (uint64_t)clue->clue[i];
        hash *= UINT64_C(1099511628211);
    }

    return hash;
}

static bool SameClue(
    const PatternSet *set,
    const Clue *clue)
{
    if (set == NULL || clue == NULL) {
        return false;
    }

    if (set->clueCount != clue->count) {
        return false;
    }

    for (int i = 0; i < clue->count; i++) {
        if (set->clues[i] != clue->clue[i]) {
            return false;
        }
    }

    return true;
}

static PatternSet *FindPatternSet(
    const Clue *clue)
{
    if (clue == NULL) {
        return NULL;
    }

    size_t bucket =
        (size_t)(HashClue(clue) %
                 PATTERN_CACHE_BUCKETS);

    PatternSet *current =
        patternCache.buckets[bucket];

    while (current != NULL) {
        if (SameClue(current, clue)) {
            return current;
        }

        current = current->next;
    }

    return NULL;
}

static bool AppendPattern(
    PatternSet *set,
    LinePattern pattern)
{
    if (set == NULL) {
        return false;
    }

    if (set->patternCount ==
        set->patternCapacity) {

        size_t newCapacity;

        if (set->patternCapacity == 0) {
            newCapacity = 64;
        }
        else {
            newCapacity =
                set->patternCapacity * 2;
        }

        /*
         * 防止 size_t 乘法溢位。
         */
        if (newCapacity >
            SIZE_MAX / sizeof(*set->patterns)) {
            return false;
        }

        LinePattern *newPatterns =
            realloc(
                set->patterns,
                newCapacity *
                    sizeof(*set->patterns));

        if (newPatterns == NULL) {
            return false;
        }

        set->patterns = newPatterns;
        set->patternCapacity = newCapacity;
    }

    set->patterns[set->patternCount++] =
        pattern;

    return true;
}

static bool BuildPatternSuffixRequired(
    PatternBuilder *builder)
{
    if (builder == NULL ||
        builder->clue == NULL) {
        return false;
    }

    int count = builder->clue->count;

    if (count < 0 || count > MAX_CLUES) {
        return false;
    }

    builder->suffixRequired[count] = 0;

    for (int i = count - 1; i >= 0; i--) {
        int length =
            builder->clue->clue[i];

        if (length <= 0 ||
            length > BOARD_SIZE) {
            return false;
        }

        builder->suffixRequired[i] =
            length +
            builder->suffixRequired[i + 1];

        /*
         * 與下一個黑段之間需要至少一格 EMPTY。
         */
        if (i + 1 < count) {
            builder->suffixRequired[i]++;
        }
    }

    return count == 0 ||
           builder->suffixRequired[0] <=
               BOARD_SIZE;
}

static void GeneratePatternsRecursive(
    PatternBuilder *builder,
    int clueIndex,
    int minimumStart,
    LinePattern pattern)
{
    if (builder == NULL || builder->failed) {
        return;
    }

    int clueCount = builder->clue->count;

    /*
     * 所有黑段都放完，得到一個完整 pattern。
     */
    if (clueIndex == clueCount) {
        if (!AppendPattern(
                builder->set,
                pattern)) {
            builder->failed = true;
        }

        return;
    }

    int blockLength =
        builder->clue->clue[clueIndex];

    /*
     * 要為目前和後續黑段保留足夠空間。
     */
    int maximumStart =
        BOARD_SIZE -
        builder->suffixRequired[clueIndex];

    for (int start = minimumStart;
         start <= maximumStart;
         start++) {

        LinePattern blockMask =
            MakeBlockMask(
                start,
                blockLength);

        LinePattern newPattern =
            pattern | blockMask;

        /*
         * 下一段至少位於目前黑段結束後一格。
         */
        int nextMinimumStart =
            start + blockLength + 1;

        GeneratePatternsRecursive(
            builder,
            clueIndex + 1,
            nextMinimumStart,
            newPattern);

        if (builder->failed) {
            return;
        }
    }
}

static PatternSet *CreatePatternSet(
    const Clue *clue)
{
    if (clue == NULL) {
        return NULL;
    }

    if (clue->count < 0 ||
        clue->count > MAX_CLUES) {
        return NULL;
    }

    PatternSet *set =
        calloc(1, sizeof(*set));

    if (set == NULL) {
        return NULL;
    }

    set->clueCount = clue->count;

    for (int i = 0; i < clue->count; i++) {
        set->clues[i] = clue->clue[i];
    }

    PatternBuilder builder;

    memset(&builder, 0, sizeof(builder));

    builder.set = set;
    builder.clue = clue;
    builder.failed = false;

    if (!BuildPatternSuffixRequired(
            &builder)) {
        free(set);
        return NULL;
    }

    GeneratePatternsRecursive(
        &builder,
        0,
        0,
        0);

    if (builder.failed) {
        free(set->patterns);
        free(set);
        return NULL;
    }

    /*
     * 合法 clue 至少應產生一個 pattern。
     *
     * clue count == 0 時，會產生 pattern 0。
     */
    if (set->patternCount == 0) {
        free(set->patterns);
        free(set);
        return NULL;
    }

    /*
     * 將多餘 capacity 縮小。
     * 失敗不影響正確性，因此不把它視為錯誤。
     */
    if (set->patternCapacity >
        set->patternCount) {

        LinePattern *smaller =
            realloc(
                set->patterns,
                set->patternCount *
                    sizeof(*set->patterns));

        if (smaller != NULL) {
            set->patterns = smaller;
            set->patternCapacity =
                set->patternCount;
        }
    }

    return set;
}

static void InsertPatternSet(
    PatternSet *set)
{
    if (set == NULL) {
        return;
    }

    Clue clue;

    memset(&clue, 0, sizeof(clue));

    clue.count = set->clueCount;

    for (int i = 0; i < set->clueCount; i++) {
        clue.clue[i] = set->clues[i];
    }

    size_t bucket =
        (size_t)(HashClue(&clue) %
                 PATTERN_CACHE_BUCKETS);

    set->next = patternCache.buckets[bucket];
    patternCache.buckets[bucket] = set;

    patternCache.entryCount++;
    patternCache.patternCount +=
        set->patternCount;

    patternCache.memoryBytes +=
        sizeof(*set) +
        set->patternCapacity *
            sizeof(*set->patterns);
}

static bool AcquirePatternSet(
    const Clue *clue,
    PatternHandle *handle)
{
    if (clue == NULL || handle == NULL) {
        return false;
    }

    handle->set = NULL;
    handle->temporary = false;

    PatternSet *cached =
        FindPatternSet(clue);

    if (cached != NULL) {
        patternCache.hits++;

        handle->set = cached;
        handle->temporary = false;

        return true;
    }

    patternCache.misses++;

    PatternSet *created =
        CreatePatternSet(clue);

    if (created == NULL) {
        return false;
    }

    size_t requiredBytes =
        sizeof(*created) +
        created->patternCapacity *
            sizeof(*created->patterns);

    /*
     * 快取空間仍足夠，永久保存。
     */
    if (requiredBytes <=
            PATTERN_CACHE_MAX_BYTES -
                patternCache.memoryBytes) {

        InsertPatternSet(created);

        handle->set = created;
        handle->temporary = false;
    }
    else {
        /*
         * 快取已達上限。
         * 這組 patterns 仍可供目前 SolveLine 使用，
         * 但使用完要釋放。
         */
        patternCache.uncachedBuilds++;

        handle->set = created;
        handle->temporary = true;
    }

    return true;
}

static void ReleasePatternSet(
    PatternHandle *handle)
{
    if (handle == NULL) {
        return;
    }

    if (handle->temporary &&
        handle->set != NULL) {

        free(handle->set->patterns);
        free(handle->set);
    }

    handle->set = NULL;
    handle->temporary = false;
}

static void DestroyPatternCache(void)
{
    for (size_t bucket = 0;
         bucket < PATTERN_CACHE_BUCKETS;
         bucket++) {

        PatternSet *current =
            patternCache.buckets[bucket];

        while (current != NULL) {
            PatternSet *next =
                current->next;

            free(current->patterns);
            free(current);

            current = next;
        }

        patternCache.buckets[bucket] = NULL;
    }

    memset(
        &patternCache,
        0,
        sizeof(patternCache));
}

// ------------ [[ line-state cache ]] ------------

static bool InitializeLineStateCache(void)
{
    if (lineStateCache.entries != NULL) {
        return true;
    }

    lineStateCache.entries = calloc(
        LINE_STATE_CACHE_CAPACITY,
        sizeof(*lineStateCache.entries));

    if (lineStateCache.entries == NULL) {
        return false;
    }

    lineStateCache.hits = 0;
    lineStateCache.misses = 0;
    lineStateCache.inserts = 0;
    lineStateCache.replacements = 0;

    return true;
}

static uint64_t MixHash64(uint64_t value)
{
    value ^= value >> 30;
    value *= UINT64_C(0xbf58476d1ce4e5b9);

    value ^= value >> 27;
    value *= UINT64_C(0x94d049bb133111eb);

    value ^= value >> 31;

    return value;
}

static uint64_t HashLineState(
    const PatternSet *patternSet,
    LinePattern knownBlack,
    LinePattern knownEmpty)
{
    uint64_t hash =
        MixHash64((uint64_t)(uintptr_t)patternSet);

    hash ^= MixHash64(
        (uint64_t)knownBlack +
        UINT64_C(0x9e3779b97f4a7c15));

    hash ^= MixHash64(
        ((uint64_t)knownEmpty << 1) +
        UINT64_C(0x517cc1b727220a95));

    return MixHash64(hash);
}

static bool SameLineStateKey(
    const LineStateCacheEntry *entry,
    const PatternSet *patternSet,
    LinePattern knownBlack,
    LinePattern knownEmpty)
{
    return entry->occupied &&
           entry->patternSet == patternSet &&
           entry->knownBlack == knownBlack &&
           entry->knownEmpty == knownEmpty;
}

static bool FindLineStateCache(
    const PatternSet *patternSet,
    LinePattern knownBlack,
    LinePattern knownEmpty,
    LinePattern *anyBlack,
    LinePattern *allBlack,
    uint32_t *validCount)
{
    if (lineStateCache.entries == NULL) {
        return false;
    }

    uint64_t hash = HashLineState(
        patternSet,
        knownBlack,
        knownEmpty);

    size_t startIndex =
        (size_t)hash & LINE_STATE_CACHE_MASK;

    for (size_t offset = 0;
         offset < LINE_STATE_CACHE_PROBE_LIMIT;
         offset++) {

        size_t index =
            (startIndex + offset) &
            LINE_STATE_CACHE_MASK;

        const LineStateCacheEntry *entry =
            &lineStateCache.entries[index];

        /*
         * 遇到空格代表這個搜尋鏈中沒有該項目。
         */
        if (!entry->occupied) {
            lineStateCache.misses++;
            return false;
        }

        if (SameLineStateKey(
                entry,
                patternSet,
                knownBlack,
                knownEmpty)) {

            *anyBlack = entry->anyBlack;
            *allBlack = entry->allBlack;
            *validCount = entry->validCount;

            lineStateCache.hits++;
            return true;
        }
    }

    lineStateCache.misses++;
    return false;
}

static void StoreLineStateCache(
    const PatternSet *patternSet,
    LinePattern knownBlack,
    LinePattern knownEmpty,
    LinePattern anyBlack,
    LinePattern allBlack,
    uint32_t validCount)
{
    if (lineStateCache.entries == NULL) {
        return;
    }

    uint64_t hash = HashLineState(
        patternSet,
        knownBlack,
        knownEmpty);

    size_t startIndex =
        (size_t)hash & LINE_STATE_CACHE_MASK;

    /*
     * 優先尋找：
     * 1. 相同 key
     * 2. 空的 entry
     */
    for (size_t offset = 0;
         offset < LINE_STATE_CACHE_PROBE_LIMIT;
         offset++) {

        size_t index =
            (startIndex + offset) &
            LINE_STATE_CACHE_MASK;

        LineStateCacheEntry *entry =
            &lineStateCache.entries[index];

        if (SameLineStateKey(
                entry,
                patternSet,
                knownBlack,
                knownEmpty)) {

            entry->anyBlack = anyBlack;
            entry->allBlack = allBlack;
            entry->validCount = validCount;
            return;
        }

        if (!entry->occupied) {
            entry->occupied = true;
            entry->patternSet = patternSet;
            entry->knownBlack = knownBlack;
            entry->knownEmpty = knownEmpty;
            entry->anyBlack = anyBlack;
            entry->allBlack = allBlack;
            entry->validCount = validCount;

            lineStateCache.inserts++;
            return;
        }
    }

    /*
     * 附近 8 格都滿了，直接取代起始位置。
     * 快取資料可以被取代，不影響求解正確性。
     */
    LineStateCacheEntry *entry =
        &lineStateCache.entries[startIndex];

    entry->occupied = true;
    entry->patternSet = patternSet;
    entry->knownBlack = knownBlack;
    entry->knownEmpty = knownEmpty;
    entry->anyBlack = anyBlack;
    entry->allBlack = allBlack;
    entry->validCount = validCount;

    lineStateCache.replacements++;
}

static void DestroyLineStateCache(void)
{
    free(lineStateCache.entries);
    memset(
        &lineStateCache,
        0,
        sizeof(lineStateCache));
}

static void PrintLineStateCacheStats(void)
{
    unsigned long long lookups =
        lineStateCache.hits +
        lineStateCache.misses;

    printf("\nLine-state cache statistics:\n");

    printf(
        "capacity     = %u\n",
        (unsigned)LINE_STATE_CACHE_CAPACITY);

    printf(
        "hits         = %llu\n",
        lineStateCache.hits);

    printf(
        "misses       = %llu\n",
        lineStateCache.misses);

    printf(
        "inserts      = %llu\n",
        lineStateCache.inserts);

    printf(
        "replacements = %llu\n",
        lineStateCache.replacements);

    if (lookups > 0) {
        printf(
            "hit rate     = %.2f%%\n",
            100.0 *
            (double)lineStateCache.hits /
            (double)lookups);
    }

    if (lineStateCache.entries != NULL) {
        printf(
            "memory       = %.2f MB\n",
            (double)(
                LINE_STATE_CACHE_CAPACITY *
                sizeof(LineStateCacheEntry)) /
                (1024.0 * 1024.0));
    }
}

// ------------ [[ line solving ]] ------------

// u or 0 >> 0
static bool CanBeEmpty(
    const CellState line[BOARD_SIZE],
    int begin,
    int end)
{
    
    for (int i = begin; i < end; i++) {
        if (line[i] == BLACK) {
            return false;
        }
    }

    return true;
}

// u or 1 >> 1
static bool CanBeBlack(
    const CellState line[BOARD_SIZE],
    int begin,
    int end)
{
    
    for (int i = begin; i < end; i++) {
        if (line[i] == EMPTY) {
            return false;
        }
    }

    return true;
}

/*
 * FixDP(i, j)：
 * line 的前 i 格，是否能符合 clue 的前 j 個提示。
 */
static bool FixDP(
    const CellState line[BOARD_SIZE],
    const Clue *clue,
    int i,
    int j,
    int memo[BOARD_SIZE + 1][MAX_CLUES + 1])
{
    performanceStats.fixDPCalls++;

    if (memo[i][j] != MEMO_UNVISITED) {
        return memo[i][j] == MEMO_TRUE;
    }

    bool result = false;

    /*
     * 沒有任何提示時，前 i 格必須全部能設為 EMPTY。
     */
    if (j == 0) {
        result = CanBeEmpty(line, 0, i);
    }
    /*
     * 已經沒有格子，但仍然有提示，必定不可行。
     */
    else if (i == 0) {
        result = false;
    }
    else {
        /*
         * 情況一：
         * 第 i-1 格為 EMPTY。
         *
         * 若它目前不是已知 BLACK，就可以嘗試忽略這一格，
         * 再判斷前 i-1 格是否能符合前 j 個提示。
         */
        // ignore white, see as empty
        if (line[i - 1] != BLACK &&
            FixDP(line, clue, i - 1, j, memo)) {
            result = true;
        }

        /*
         * 情況二：
         * 第 j-1 個黑塊結束於第 i-1 格。
         */
        // black at the edge
        if (!result) {
            int blockLength = clue->clue[j - 1];
            int blockStart = i - blockLength;

            /*
             * 黑塊不能超出 line 左邊界，而且區間內不能有 EMPTY。
             */
            if (blockStart >= 0 &&
                CanBeBlack(line, blockStart, i)) {

                if (blockStart == 0) {
                    /*
                     * 黑塊剛好從 line[0] 開始。
                     * 此時前面不能還有其他提示。
                     */
                    result = (j == 1);
                }
                else {
                    /*
                     * 黑塊前一格 blockStart-1 是分隔格，
                     * 因此不能是已知 BLACK。
                     *
                     * 剩餘提示必須能放入：
                     * line[0 ... blockStart-2]
                     *
                     * 該區間長度為 blockStart-1。
                     */
                    if (line[blockStart - 1] != BLACK) {
                        result = FixDP(
                            line,
                            clue,
                            blockStart - 1,
                            j - 1,
                            memo);
                    }
                }
            }
        }
    }

    memo[i][j] = result ? MEMO_TRUE : MEMO_FALSE;
    return result;
}

bool IsLineFixable(
    const CellState line[BOARD_SIZE],
    const Clue *clue)
{
    performanceStats.isLineFixableCalls++;

    if (line == NULL || clue == NULL) {
        return false;
    }

    if (clue->count < 0 || clue->count > MAX_CLUES) {
        return false;
    }

    /*
     * 先驗證提示本身是否合法，並計算最少需要的格數。
     */
    int minimumLength = 0;

    for (int i = 0; i < clue->count; i++) {
        if (clue->clue[i] <= 0 ||
            clue->clue[i] > BOARD_SIZE) {
            return false;
        }

        minimumLength += clue->clue[i];
    }

    if (clue->count > 0) {
        minimumLength += clue->count - 1;
    }

    if (minimumLength > BOARD_SIZE) {
        return false;
    }

    int memo[BOARD_SIZE + 1][MAX_CLUES + 1];

    for (int i = 0; i <= BOARD_SIZE; i++) {
        for (int j = 0; j <= MAX_CLUES; j++) {
            memo[i][j] = MEMO_UNVISITED;
        }
    }

    return FixDP(
        line,
        clue,
        BOARD_SIZE,
        clue->count,
        memo);
}

LineResult SolveLineOld(
    const CellState line[BOARD_SIZE],
    const Clue *clue)
{
    performanceStats.solveLineCalls++;

    LineResult result;

    /*
     * 先初始化成不可行。
     * 若中途發現錯誤或矛盾，就可以直接回傳。
     */
    result.feasible = false;
    result.candidateCount = 0;

    for (int i = 0; i < BOARD_SIZE; i++) {
        result.cells[i] = UNKNOWN;
        result.blackCandidateCount[i] = 0;
    }

    if (line == NULL || clue == NULL) {
        return result;
    }

    /*
     * 先檢查原始 line 是否至少有一種合法完成方式。
     */
    if (!IsLineFixable(line, clue)) {
        return result;
    }

    result.feasible = true;

    for (int i = 0; i < BOARD_SIZE; i++) {

        /*
         * 已經確定的格子不需要再次探測。
         * 由於整條 line 已經通過 IsLineFixable()，
         * 可以直接保留原狀態。
         */
        if (line[i] == BLACK || line[i] == EMPTY) {
            result.cells[i] = line[i];
            continue;
        }

        /*
         * line[i] 是 UNKNOWN。
         * 分別測試 BLACK 和 EMPTY。
         */
        CellState testLine[BOARD_SIZE];

        memcpy(testLine, line, sizeof(testLine));
        testLine[i] = BLACK;

        bool blackFeasible = IsLineFixable(testLine, clue);

        memcpy(testLine, line, sizeof(testLine));
        testLine[i] = EMPTY;

        bool emptyFeasible = IsLineFixable(testLine, clue);

        if (blackFeasible && emptyFeasible) {
            /*
             * 兩種都存在合法完成方式，因此目前無法確定。
             */
            result.cells[i] = UNKNOWN;
        }
        else if (blackFeasible) {
            /*
             * BLACK 可行、EMPTY 不可行，因此必定為 BLACK。
             */
            result.cells[i] = BLACK;
        }
        else if (emptyFeasible) {
            /*
             * EMPTY 可行、BLACK 不可行，因此必定為 EMPTY。
             */
            result.cells[i] = EMPTY;
        }
        else {
            /*
             * 理論上不應發生。
             *
             * 因為前面已經確認原始 line 可行，而 UNKNOWN
             * 至少應該可以選擇 BLACK 或 EMPTY 其中之一。
             *
             * 若發生，通常代表 IsLineFixable() 有錯誤，
             * 或輸入包含非法 CellState。
             */
            result.feasible = false;

            for (int j = 0; j < BOARD_SIZE; j++) {
                result.cells[j] = UNKNOWN;
            }

            return result;
        }
    }

    return result;

}

LineResult SolveLinePattern(
    const CellState line[BOARD_SIZE],
    const Clue *clue)
{
    LineResult result;

    result.feasible = false;
    result.candidateCount = 0;

    for (int i = 0; i < BOARD_SIZE; i++) {
        result.cells[i] = UNKNOWN;
        result.blackCandidateCount[i] = 0;
    }

    if (line == NULL || clue == NULL) {
        return result;
    }

    LinePatternSearch search;

    memset(&search, 0, sizeof(search));

    search.clue = clue;
    search.anyBlack = 0;
    search.allBlack = FULL_LINE_MASK;
    search.validCount = 0;

    if (!BuildKnownMasks(
            line,
            &search.knownBlack,
            &search.knownEmpty)) {
        return result;
    }

    if (!BuildSuffixRequired(&search)) {
        return result;
    }

    EnumerateLinePatterns(
        &search,
        0,
        0,
        0);

    /*
     * 找不到任何符合 clue 與目前已知格的排列。
     */
    if (search.validCount == 0) {
        return result;
    }

    result.feasible = true;

    for (int i = 0; i < BOARD_SIZE; i++) {
        LinePattern bit = UINT32_C(1) << i;

        if ((search.allBlack & bit) != 0) {
            /*
             * 所有合法排列在這格都是 BLACK。
             */
            result.cells[i] = BLACK;
        }
        else if ((search.anyBlack & bit) == 0) {
            /*
             * 沒有任何合法排列在這格是 BLACK，
             * 所以一定是 EMPTY。
             */
            result.cells[i] = EMPTY;
        }
        else {
            /*
             * 有些排列是 BLACK，有些是 EMPTY。
             */
            result.cells[i] = UNKNOWN;
        }
    }

    return result;
}

static bool SameLineResult(
    const LineResult *a,
    const LineResult *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }

    if (a->feasible != b->feasible) {
        return false;
    }

    if (!a->feasible) {
        return true;
    }

    for (int i = 0; i < BOARD_SIZE; i++) {
        if (a->cells[i] != b->cells[i]) {
            return false;
        }
    }

    return true;
}

LineResult SolveLine(
    const CellState line[BOARD_SIZE],
    const Clue *clue)
{
    performanceStats.solveLineCalls++;

    LineResult result;

    result.feasible = false;
    result.candidateCount = 0;

    for (int i = 0; i < BOARD_SIZE; i++) {
        result.cells[i] = UNKNOWN;
        result.blackCandidateCount[i] = 0;
    }

    if (line == NULL || clue == NULL) {
        return result;
    }

    LinePattern knownBlack;
    LinePattern knownEmpty;

    if (!BuildKnownMasks(
            line,
            &knownBlack,
            &knownEmpty)) {
        return result;
    }

    PatternHandle handle;

    if (!AcquirePatternSet(
            clue,
            &handle)) {

        /*
         * 現有 LineResult 無法區分：
         *   1. line 不可行
         *   2. pattern 配置失敗
         *
         * 實務上可先終止程式，避免把記憶體錯誤
         * 誤判成 Nonogram 矛盾。
         */
        fprintf(
            stderr,
            "Failed to acquire pattern set\n");

        abort();
    }

    const PatternSet *set = handle.set;

    LinePattern anyBlack = 0;
    LinePattern allBlack = FULL_LINE_MASK;

    uint32_t validCount = 0;

    bool canUseStateCache =
        !handle.temporary &&
        lineStateCache.entries != NULL;

    bool cacheHit = false;

    /*
     * temporary PatternSet 在函式結束後會被釋放，
     * 其指標不可存入全域行狀態快取。
     */
    #if ENABLE_LINE_STATE_CACHE
        if (canUseStateCache) {
            cacheHit = FindLineStateCache(
                set,
                knownBlack,
                knownEmpty,
                &anyBlack,
                &allBlack,
                &validCount);
        }
    #endif

    if (!cacheHit) {
        patternScanCalls++;

        if (set->patternCount > maximumPatternSetSize) {
            maximumPatternSetSize = set->patternCount;
        }

        /*
         * 快取未命中，掃描該 clue 的所有 patterns。
         */
        for (size_t i = 0;
             i < set->patternCount;
             i++) {

            patternChecks++;

            LinePattern pattern =
                set->patterns[i];

            /*
             * 不可將已知 EMPTY 塗黑。
             */
            if ((pattern & knownEmpty) != 0) {
                continue;
            }

            /*
             * 必須包含所有已知 BLACK。
             */
            if ((pattern & knownBlack) !=
                knownBlack) {
                continue;
            }

            anyBlack |= pattern;
            allBlack &= pattern;
            validCount++;
        }

        /*
         * 即使 validCount == 0，也要快取。
         * 矛盾狀態可能在 probing/backtracking 中重複出現。
         */
        #if ENABLE_LINE_STATE_CACHE
            if (canUseStateCache) {
                StoreLineStateCache(
                    set,
                    knownBlack,
                    knownEmpty,
                    anyBlack,
                    allBlack,
                    validCount);
            }
        #endif
    }

    if (validCount == 0) {
        ReleasePatternSet(&handle);
        return result;
    }

    result.feasible = true;
    result.candidateCount = validCount;

    for (int i = 0; i < BOARD_SIZE; i++) {
        LinePattern bit =
            UINT32_C(1) << i;

        if ((allBlack & bit) != 0) {
            result.cells[i] = BLACK;
        }
        else if ((anyBlack & bit) == 0) {
            result.cells[i] = EMPTY;
        }
        else {
            result.cells[i] = UNKNOWN;
        }
    }

    ReleasePatternSet(&handle);
    return result;
}

// static LineResult SolveLineChecked(
//     const CellState line[BOARD_SIZE],
//     const Clue *clue)
// {
//     LineResult uncached =
//         SolveLinePattern(line, clue);

//     LineResult cached =
//         SolveLine(line, clue);

//     if (!SameLineResult(
//             &uncached,
//             &cached)) {

//         fprintf(
//             stderr,
//             "Cached SolveLine mismatch\n");

//         abort();
//     }

//     return cached;
// }

static bool GetLineCandidateStats(
    const CellState line[BOARD_SIZE],
    const Clue *clue,
    LineCandidateStats *stats)
{
    if (line == NULL ||
        clue == NULL ||
        stats == NULL) {
        return false;
    }

    memset(stats, 0, sizeof(*stats));

    LinePattern knownBlack;
    LinePattern knownEmpty;

    if (!BuildKnownMasks(
            line,
            &knownBlack,
            &knownEmpty)) {
        return false;
    }

    PatternHandle handle;

    if (!AcquirePatternSet(clue, &handle)) {
        return false;
    }

    const PatternSet *set = handle.set;

    for (size_t patternIndex = 0;
         patternIndex < set->patternCount;
         patternIndex++) {

        LinePattern pattern =
            set->patterns[patternIndex];

        /*
         * 不能讓已知 EMPTY 變成 BLACK。
         */
        if ((pattern & knownEmpty) != 0) {
            continue;
        }

        /*
         * 必須包含所有已知 BLACK。
         */
        if ((pattern & knownBlack) != knownBlack) {
            continue;
        }

        stats->validCount++;

        /*
         * 只走 pattern 中為 1 的位置。
         */
        LinePattern blackBits = pattern;

        while (blackBits != 0) {
            int position;

#if defined(__GNUC__) || defined(__clang__)
            position =
                __builtin_ctz((unsigned int)blackBits);
#else
            position = 0;

            while ((blackBits &
                    (UINT32_C(1) << position)) == 0) {
                position++;
            }
#endif

            stats->blackCount[position]++;

            /*
             * 清除最低的 1 bit。
             */
            blackBits &= blackBits - 1;
        }
    }

    ReleasePatternSet(&handle);

    return stats->validCount > 0;
}

static SelectCellStatus SelectUnknownCellMRV(
    const Puzzle *puzzle,
    int *selectedRow,
    int *selectedCol)
{
    if (puzzle == NULL ||
        selectedRow == NULL ||
        selectedCol == NULL) {
        return SELECT_CELL_CONTRADICTION;
    }

    uint32_t rowCandidates[BOARD_SIZE];
    uint32_t colCandidates[BOARD_SIZE];

    bool rowHasUnknown[BOARD_SIZE] = {false};
    bool colHasUnknown[BOARD_SIZE] = {false};

    bool hasAnyUnknown = false;

    CellState line[BOARD_SIZE];

    /*
     * 計算每條 row 的候選數。
     */
    for (int row = 0; row < BOARD_SIZE; row++) {
        CopyRowToLine(puzzle, row, line);

        for (int col = 0; col < BOARD_SIZE; col++) {
            if (line[col] == UNKNOWN) {
                rowHasUnknown[row] = true;
                hasAnyUnknown = true;
                break;
            }
        }

        if (!rowHasUnknown[row]) {
            rowCandidates[row] = 1;
            continue;
        }

        LineResult result = SolveLine(
            line,
            &puzzle->rowClues[row]);

        if (!result.feasible ||
            result.candidateCount == 0) {
            return SELECT_CELL_CONTRADICTION;
        }

        rowCandidates[row] =
            result.candidateCount;
    }

    /*
     * 計算每條 column 的候選數。
     */
    for (int col = 0; col < BOARD_SIZE; col++) {
        CopyColToLine(puzzle, col, line);

        for (int row = 0; row < BOARD_SIZE; row++) {
            if (line[row] == UNKNOWN) {
                colHasUnknown[col] = true;
                break;
            }
        }

        if (!colHasUnknown[col]) {
            colCandidates[col] = 1;
            continue;
        }

        LineResult result = SolveLine(
            line,
            &puzzle->colClues[col]);

        if (!result.feasible ||
            result.candidateCount == 0) {
            return SELECT_CELL_CONTRADICTION;
        }

        colCandidates[col] =
            result.candidateCount;
    }

    if (!hasAnyUnknown) {
        return SELECT_CELL_SOLVED;
    }

    /*
     * 選擇 row 與 column 候選數乘積最小的未知格。
     *
     * 使用 uint64_t，避免乘法溢位。
     */
    uint64_t bestScore = UINT64_MAX;
    int bestRow = -1;
    int bestCol = -1;

    for (int row = 0; row < BOARD_SIZE; row++) {
        if (!rowHasUnknown[row]) {
            continue;
        }

        for (int col = 0; col < BOARD_SIZE; col++) {
            if (puzzle->board[row][col] != UNKNOWN) {
                continue;
            }

            uint64_t score =
                (uint64_t)rowCandidates[row] *
                (uint64_t)colCandidates[col];

            if (score < bestScore) {
                bestScore = score;
                bestRow = row;
                bestCol = col;
            }
        }
    }

    if (bestRow < 0 || bestCol < 0) {
        return SELECT_CELL_CONTRADICTION;
    }

    *selectedRow = bestRow;
    *selectedCol = bestCol;

    return SELECT_CELL_OK;
}

static SelectCellStatus SelectUnknownCellMRVBalanced(
    const Puzzle *puzzle,
    int *selectedRow,
    int *selectedCol,
    CellState *preferredState,
    ValueOrder valueOrder)
{
    if (puzzle == NULL ||
        selectedRow == NULL ||
        selectedCol == NULL ||
        preferredState == NULL) {
        return SELECT_CELL_CONTRADICTION;
    }

    BestLineType bestLineType = BEST_LINE_NONE;
    int bestLineIndex = -1;

    uint32_t bestCandidateCount = UINT32_MAX;

    CellState line[BOARD_SIZE];

    /*
     * 第一階段：找候選數最少的 row。
     */
    for (int row = 0; row < BOARD_SIZE; row++) {
        CopyRowToLine(puzzle, row, line);

        bool hasUnknown = false;

        for (int col = 0; col < BOARD_SIZE; col++) {
            if (line[col] == UNKNOWN) {
                hasUnknown = true;
                break;
            }
        }

        if (!hasUnknown) {
            continue;
        }

        LineResult result = SolveLine(
            line,
            &puzzle->rowClues[row]);

        if (!result.feasible ||
            result.candidateCount == 0) {
            return SELECT_CELL_CONTRADICTION;
        }

        if (result.candidateCount <
            bestCandidateCount) {

            bestCandidateCount =
                result.candidateCount;

            bestLineType = BEST_LINE_ROW;
            bestLineIndex = row;
        }
    }

    /*
     * 第一階段：找候選數最少的 column。
     */
    for (int col = 0; col < BOARD_SIZE; col++) {
        CopyColToLine(puzzle, col, line);

        bool hasUnknown = false;

        for (int row = 0; row < BOARD_SIZE; row++) {
            if (line[row] == UNKNOWN) {
                hasUnknown = true;
                break;
            }
        }

        if (!hasUnknown) {
            continue;
        }

        LineResult result = SolveLine(
            line,
            &puzzle->colClues[col]);

        if (!result.feasible ||
            result.candidateCount == 0) {
            return SELECT_CELL_CONTRADICTION;
        }

        if (result.candidateCount <
            bestCandidateCount) {

            bestCandidateCount =
                result.candidateCount;

            bestLineType = BEST_LINE_COL;
            bestLineIndex = col;
        }
    }

    /*
     * 找不到含 UNKNOWN 的線，代表棋盤已填滿。
     */
    if (bestLineType == BEST_LINE_NONE) {
        return SELECT_CELL_SOLVED;
    }

    /*
     * 取出剛才選中的線。
     */
    const Clue *bestClue = NULL;

    if (bestLineType == BEST_LINE_ROW) {
        CopyRowToLine(
            puzzle,
            bestLineIndex,
            line);

        bestClue =
            &puzzle->rowClues[bestLineIndex];
    }
    else {
        CopyColToLine(
            puzzle,
            bestLineIndex,
            line);

        bestClue =
            &puzzle->colClues[bestLineIndex];
    }

    /*
     * 第二階段：
     * 統計這條線每一格在合法 patterns 中為 BLACK 的次數。
     */
    LineCandidateStats candidateStats;

    if (!GetLineCandidateStats(
            line,
            bestClue,
            &candidateStats)) {
        return SELECT_CELL_CONTRADICTION;
    }

    uint32_t bestDifference = UINT32_MAX;
    int bestPosition = -1;
    CellState bestPreferredState = BLACK;

    for (int position = 0;
         position < BOARD_SIZE;
         position++) {

        if (line[position] != UNKNOWN) {
            continue;
        }

        uint32_t blackCount =
            candidateStats.blackCount[position];

        uint32_t emptyCount =
            candidateStats.validCount -
            blackCount;

        /*
         * 理論上 UNKNOWN 格的兩種狀態都應該可行。
         *
         * 若其中一方是 0，表示 SolveLine 應已把該格確定，
         * 這裡先略過，避免產生極端分支。
         */
        if (blackCount == 0 || emptyCount == 0) {
            continue;
        }

        /*
         * 差值越小，BLACK／EMPTY 分支越接近 50/50。
         */
        uint32_t difference =
            blackCount > emptyCount
                ? blackCount - emptyCount
                : emptyCount - blackCount;

        if (difference < bestDifference) {
            bestDifference = difference;
            bestPosition = position;

            if (valueOrder ==
                VALUE_MOST_COMMON_FIRST) {

                bestPreferredState =
                    blackCount >= emptyCount
                        ? BLACK
                        : EMPTY;
            }
            else {
                bestPreferredState =
                    blackCount <= emptyCount
                        ? BLACK
                        : EMPTY;
            }
        }
    }

    /*
     * 正常情況下應找到一個可以分支的 UNKNOWN。
     *
     * 若因數值不一致沒有找到，退回選第一個 UNKNOWN。
     */
    if (bestPosition < 0) {
        for (int position = 0;
             position < BOARD_SIZE;
             position++) {

            if (line[position] == UNKNOWN) {
                bestPosition = position;
                bestPreferredState = BLACK;
                break;
            }
        }
    }

    if (bestPosition < 0) {
        return SELECT_CELL_CONTRADICTION;
    }

    /*
     * 將線內位置轉成棋盤座標。
     */
    if (bestLineType == BEST_LINE_ROW) {
        *selectedRow = bestLineIndex;
        *selectedCol = bestPosition;
    }
    else {
        *selectedRow = bestPosition;
        *selectedCol = bestLineIndex;
    }

    *preferredState = bestPreferredState;

    return SELECT_CELL_OK;
}

// ------------ [[ propagation ]] ------------

static int RowTask(int row) {
    return row;
}

static int ColTask(int col) {
    return BOARD_SIZE + col;
}

static bool IsRowTask(int task) {
    return task < BOARD_SIZE;
}

static int TaskIndex(int task) {
    if (IsRowTask(task)) {
        return task;
    }

    return task - BOARD_SIZE;
}

static void InitLineQueue(LineQueue *queue) {

    queue->head = 0;
    queue->tail = 0;
    queue->count = 0;

    for (int i = 0; i < LINE_TASK_COUNT; i++) {
        queue->queued[i] = false;
    }
}

static bool IsLineQueueEmpty(const LineQueue *queue) {
    return queue->count == 0;
}

static bool EnqueueLine(LineQueue *queue, int task)
{
    if (task < 0 || task >= LINE_TASK_COUNT) {
        return false;
    }

    /*
     * 已經在佇列中，不需要重複加入。
     */
    if (queue->queued[task]) {
        return true;
    }

    /*
     * 理論上不會滿，因為同一時間最多只有 50 個不同工作。
     */
    if (queue->count >= LINE_TASK_COUNT) {
        return false;
    }

    queue->tasks[queue->tail] = task;
    queue->tail = (queue->tail + 1) % LINE_TASK_COUNT;
    queue->count++;

    queue->queued[task] = true;

    return true;
}

static bool DequeueLine(LineQueue *queue, int *task)
{
    if (queue->count == 0 || task == NULL) {
        return false;
    }

    *task = queue->tasks[queue->head];
    queue->head = (queue->head + 1) % LINE_TASK_COUNT;
    queue->count--;

    /*
     * 已經取出，因此之後可以再次被加入。
     */
    queue->queued[*task] = false;

    return true;
}

static bool IsPuzzleSolved(const Puzzle *puzzle) {

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            if (puzzle->board[row][col] == UNKNOWN) {
                return false;
            }
        }
    }

    return true;
}

static PropagationStatus PropagateQueue(
    Puzzle *puzzle,
    LineQueue *queue)
{
    if (puzzle == NULL || queue == NULL) {
        return PROPAGATION_CONTRADICTION;
    }

    CellState line[BOARD_SIZE];

    while (!IsLineQueueEmpty(queue)) {
        int task;

        if (!DequeueLine(queue, &task)) {
            return PROPAGATION_CONTRADICTION;
        }

        if (IsRowTask(task)) {
            /*
             * 處理 row。
             */
            int row = TaskIndex(task);

            CopyRowToLine(puzzle, row, line);

            LineResult result = SolveLine(
                line,
                &puzzle->rowClues[row]);

            if (!result.feasible) {
                return PROPAGATION_CONTRADICTION;
            }

            for (int col = 0; col < BOARD_SIZE; col++) {
                CellState oldState =
                    puzzle->board[row][col];

                CellState newState =
                    result.cells[col];

                /*
                 * SolveLine 尚無法確定這一格。
                 */
                if (newState == UNKNOWN) {
                    continue;
                }

                /*
                 * 發現新資訊。
                 */
                if (oldState == UNKNOWN) {
                    puzzle->board[row][col] = newState;

                    /*
                     * row 改變一格，只會直接影響對應 column。
                     */
                    if (!EnqueueLine(
                            queue,
                            ColTask(col))) {
                        return PROPAGATION_CONTRADICTION;
                    }
                }
                /*
                 * 已知格和 SolveLine 推導結果衝突。
                 */
                else if (oldState != newState) {
                    return PROPAGATION_CONTRADICTION;
                }
            }
        }
        else {
            /*
             * 處理 column。
             */
            int col = TaskIndex(task);

            CopyColToLine(puzzle, col, line);

            LineResult result = SolveLine(
                line,
                &puzzle->colClues[col]);

            if (!result.feasible) {
                return PROPAGATION_CONTRADICTION;
            }

            for (int row = 0; row < BOARD_SIZE; row++) {
                CellState oldState =
                    puzzle->board[row][col];

                CellState newState =
                    result.cells[row];

                if (newState == UNKNOWN) {
                    continue;
                }

                if (oldState == UNKNOWN) {
                    puzzle->board[row][col] = newState;

                    /*
                     * column 改變一格，只會直接影響對應 row。
                     */
                    if (!EnqueueLine(
                            queue,
                            RowTask(row))) {
                        return PROPAGATION_CONTRADICTION;
                    }
                }
                else if (oldState != newState) {
                    return PROPAGATION_CONTRADICTION;
                }
            }
        }
    }

    /*
     * 佇列為空，代表由這批初始工作引發的傳播
     * 已經全部完成。
     */
    if (IsPuzzleSolved(puzzle)) {
        return PROPAGATION_SOLVED;
    }

    return PROPAGATION_STABLE;
}

// all lines
PropagationStatus Propagate(Puzzle *puzzle) {

    performanceStats.propagateCalls++;

    if (puzzle == NULL) {
        return PROPAGATION_CONTRADICTION;
    }

    LineQueue queue;
    InitLineQueue(&queue);

    /*
     * 完整傳播：全部 25 rows 與 25 columns。
     */
    for (int i = 0; i < BOARD_SIZE; i++) {
        if (!EnqueueLine(&queue, RowTask(i))) {
            return PROPAGATION_CONTRADICTION;
        }

        if (!EnqueueLine(&queue, ColTask(i))) {
            return PROPAGATION_CONTRADICTION;
        }
    }

    return PropagateQueue(puzzle, &queue);
}

// update one cell
PropagationStatus PropagateFromCell(
    Puzzle *puzzle,
    int row,
    int col)
{
    performanceStats.propagateCalls++;

    if (puzzle == NULL) {
        return PROPAGATION_CONTRADICTION;
    }

    if (row < 0 || row >= BOARD_SIZE ||
        col < 0 || col >= BOARD_SIZE) {
        return PROPAGATION_CONTRADICTION;
    }

    LineQueue queue;
    InitLineQueue(&queue);

    /*
     * 修改 board[row][col] 後，
     * 直接受影響的只有所在 row 與 column。
     */
    if (!EnqueueLine(&queue, RowTask(row))) {
        return PROPAGATION_CONTRADICTION;
    }

    if (!EnqueueLine(&queue, ColTask(col))) {
        return PROPAGATION_CONTRADICTION;
    }

    return PropagateQueue(puzzle, &queue);
}

// update multiple cells
PropagationStatus PropagateFromChangedLines(
    Puzzle *puzzle,
    const bool changedRows[BOARD_SIZE],
    const bool changedCols[BOARD_SIZE])
{
    if (puzzle == NULL) {
        return PROPAGATION_CONTRADICTION;
    }

    LineQueue queue;
    InitLineQueue(&queue);

    for (int row = 0; row < BOARD_SIZE; row++) {
        if (changedRows[row]) {
            if (!EnqueueLine(
                    &queue,
                    RowTask(row))) {
                return PROPAGATION_CONTRADICTION;
            }
        }
    }

    for (int col = 0; col < BOARD_SIZE; col++) {
        if (changedCols[col]) {
            if (!EnqueueLine(
                    &queue,
                    ColTask(col))) {
                return PROPAGATION_CONTRADICTION;
            }
        }
    }

    return PropagateQueue(puzzle, &queue);
}

// ------------ [[ fully probing ]] ------------

static ProbeStatus ProbeCell(
    Puzzle *puzzle,
    int probeRow,
    int probeCol)
{
    performanceStats.probeCellCalls++;

    if (puzzle == NULL) {
        return PROBE_CONTRADICTION;
    }

    if (probeRow < 0 || probeRow >= BOARD_SIZE ||
        probeCol < 0 || probeCol >= BOARD_SIZE) {
        return PROBE_CONTRADICTION;
    }

    /*
     * 只有 UNKNOWN 才需要探測。
     */
    if (puzzle->board[probeRow][probeCol] != UNKNOWN) {
        return PROBE_NO_CHANGE;
    }

    /*
     * Puzzle 內部只有固定大小陣列，沒有動態指標，
     * 因此可以直接用 struct assignment 複製。
     */
    Puzzle blackBranch = *puzzle;
    Puzzle emptyBranch = *puzzle;

    blackBranch.board[probeRow][probeCol] = BLACK;
    emptyBranch.board[probeRow][probeCol] = EMPTY;

    PropagationStatus blackStatus =
        PropagateFromCell(
            &blackBranch,
            probeRow,
            probeCol);

    PropagationStatus emptyStatus =
        PropagateFromCell(
            &emptyBranch,
            probeRow,
            probeCol);

    bool blackContradiction =
        blackStatus == PROPAGATION_CONTRADICTION;

    bool emptyContradiction =
        emptyStatus == PROPAGATION_CONTRADICTION;

    /*
     * BLACK 與 EMPTY 都不可行。
     *
     * 一個格子只能是 BLACK 或 EMPTY，
     * 所以兩邊都失敗代表原棋盤無解。
     */
    if (blackContradiction && emptyContradiction) {
        return PROBE_CONTRADICTION;
    }

    /*
     * BLACK 分支矛盾，因此該格必定是 EMPTY。
     *
     * emptyBranch 已經執行過 Propagate()，
     * 可以直接把整個分支複製回原棋盤。
     */
    if (blackContradiction) {
        *puzzle = emptyBranch;

        if (emptyStatus == PROPAGATION_SOLVED) {
            return PROBE_SOLVED;
        }

        return PROBE_CHANGED;
    }

    /*
     * EMPTY 分支矛盾，因此該格必定是 BLACK。
     */
    if (emptyContradiction) {
        *puzzle = blackBranch;

        if (blackStatus == PROPAGATION_SOLVED) {
            return PROBE_SOLVED;
        }

        return PROBE_CHANGED;
    }

    /*
     * 兩個分支都可行。
     *
     * 比較兩個分支的整張棋盤：
     * 若某格在兩邊得到相同的確定狀態，
     * 該狀態不受探測格選擇影響，因此可寫回原棋盤。
     */
    bool changed = false;

    bool changedRows[BOARD_SIZE] = {false};
    bool changedCols[BOARD_SIZE] = {false};

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            CellState blackState =
                blackBranch.board[row][col];

            CellState emptyState =
                emptyBranch.board[row][col];

            if (blackState == emptyState &&
                blackState != UNKNOWN &&
                puzzle->board[row][col] == UNKNOWN) {

                puzzle->board[row][col] = blackState;

                changedRows[row] = true;
                changedCols[col] = true;
                changed = true;
            }
        }
    }

    if (!changed) {
        return PROBE_NO_CHANGE;
    }

    PropagationStatus status =
        PropagateFromChangedLines(
            puzzle,
            changedRows,
            changedCols);

    if (status == PROPAGATION_CONTRADICTION) {
        return PROBE_CONTRADICTION;
    }

    if (status == PROPAGATION_SOLVED) {
        return PROBE_SOLVED;
    }

    return PROBE_CHANGED;
}

PropagationStatus FullyProbe(Puzzle *puzzle)
{
    performanceStats.fullyProbeCalls++;

    if (puzzle == NULL) {
        return PROPAGATION_CONTRADICTION;
    }

    /*
     * 確保開始探測前，棋盤已先傳播到固定點。
     */
    PropagationStatus propagationStatus =
        Propagate(puzzle);

    if (propagationStatus == PROPAGATION_CONTRADICTION) {
        return PROPAGATION_CONTRADICTION;
    }

    if (propagationStatus == PROPAGATION_SOLVED) {
        return PROPAGATION_SOLVED;
    }

    while (true) {
        bool changed = false;

        for (int row = 0; row < BOARD_SIZE; row++) {
            for (int col = 0; col < BOARD_SIZE; col++) {
                if (puzzle->board[row][col] != UNKNOWN) {
                    continue;
                }

                ProbeStatus probeStatus =
                    ProbeCell(puzzle, row, col);

                if (probeStatus == PROBE_CONTRADICTION) {
                    return PROPAGATION_CONTRADICTION;
                }

                if (probeStatus == PROBE_SOLVED) {
                    return PROPAGATION_SOLVED;
                }

                if (probeStatus == PROBE_CHANGED) {
                    changed = true;

                    /*
                     * 棋盤已經改變，先停止這一輪掃描。
                     *
                     * 下一輪重新從 row 0、col 0 開始，
                     * 確保後續所有探測都基於最新棋盤。
                     */
                    
                    break;
                }
            }

            if (changed) {
                break;
            }
        }

        /*
         * 完整掃過所有 UNKNOWN，
         * 但沒有取得新資訊，代表完全探測已到固定點。
         */
        if (!changed) {

            if (SHOULD_PRINT_STEPS) {
                printf("FullyProbe() reached fixed point\n");
            }

            return PROPAGATION_STABLE;
        }
    }
}

// ------------ [[ backtracking ]] ------------

static bool SelectUnknownCell(
    const Puzzle *puzzle,
    int *selectedRow,
    int *selectedCol)
{
    if (puzzle == NULL ||
        selectedRow == NULL ||
        selectedCol == NULL) {
        return false;
    }

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            if (puzzle->board[row][col] == UNKNOWN) {
                *selectedRow = row;
                *selectedCol = col;
                return true;
            }
        }
    }

    return false;
}

static BacktrackingStatus BacktrackRecursive(
    Puzzle *puzzle,
    BacktrackingStats *stats,
    int depth,
    ValueOrder valueOrder)
{
    if (puzzle == NULL) {
        return BACKTRACK_ERROR;
    }

    if (stats != NULL) {
        if (stats->nodeLimit > 0 &&
            stats->nodes >= stats->nodeLimit) {
            return BACKTRACK_CUTOFF;
        }

        stats->nodes++;

        if (depth > stats->maxDepth) {
            stats->maxDepth = depth;
        }
    }

    /*
     * 正常情況下，若沒有 UNKNOWN，
     * 上一層 PropagateFromCell() 應回報 SOLVED。
     * 這裡再檢查一次以提高安全性。
     */
    if (IsPuzzleSolved(puzzle)) {
        return ValidateSolvedPuzzle(puzzle)
            ? BACKTRACK_SOLVED
            : BACKTRACK_NO_SOLUTION;
    }

    int row;
    int col;
    CellState preferredState;

    SelectCellStatus selectStatus =
        SelectUnknownCellMRVBalanced(
            puzzle,
            &row,
            &col,
            &preferredState,
            valueOrder);

    if (selectStatus == SELECT_CELL_SOLVED) {
        return ValidateSolvedPuzzle(puzzle)
            ? BACKTRACK_SOLVED
            : BACKTRACK_NO_SOLUTION;
    }

    if (selectStatus ==
        SELECT_CELL_CONTRADICTION) {

        if (stats != NULL) {
            stats->contradictions++;
        }

        return BACKTRACK_NO_SOLUTION;
    }

    CellState branchStates[2] = {
        preferredState,
        preferredState == BLACK
            ? EMPTY
            : BLACK
    };


    /*
    * 保存目前已傳播至固定點的棋盤。
    */
    Puzzle backup = *puzzle;

    for (int branchIndex = 0;
        branchIndex < 2;
        branchIndex++) {

        /*
        * 每個分支都必須從相同的父節點狀態開始。
        */
        *puzzle = backup;

        if (stats != NULL) {
            stats->branches++;
        }

        puzzle->board[row][col] =
            branchStates[branchIndex];

        /*
        * 父盤面已在固定點，且只改了一格，
        * 因此使用局部傳播。
        */
        PropagationStatus propagationStatus =
            PropagateFromCell(
                puzzle,
                row,
                col);

        if (propagationStatus ==
            PROPAGATION_CONTRADICTION) {

            if (stats != NULL) {
                stats->contradictions++;
            }

            continue;
        }

        if (propagationStatus ==
            PROPAGATION_SOLVED) {

            if (ValidateSolvedPuzzle(puzzle)) {
                return BACKTRACK_SOLVED;
            }

            /*
            * 填滿但不符合 clues，視為分支失敗。
            */
            if (stats != NULL) {
                stats->contradictions++;
            }

            continue;
        }

        /*
        * 傳播到固定點但尚未完成，繼續遞迴。
        */
        BacktrackingStatus recursiveStatus =
            BacktrackRecursive(
                puzzle,
                stats,
                depth + 1,
                valueOrder);

        if (recursiveStatus == BACKTRACK_CUTOFF) {
            *puzzle = backup;
            return BACKTRACK_CUTOFF;
        }

        if (recursiveStatus ==
            BACKTRACK_SOLVED) {
            return BACKTRACK_SOLVED;
        }

        if (recursiveStatus ==
            BACKTRACK_ERROR) {

            *puzzle = backup;
            return BACKTRACK_ERROR;
        }

        /*
        * BACKTRACK_NO_SOLUTION：
        * 進入下一個 branch；迴圈開頭會自動還原 backup。
        */
    }

    /*
    * 兩個分支都失敗，還原父節點狀態。
    */

    if (SHOULD_PRINT_STEPS) {
        printf("Depth %d: Both branches have no solution, backtracking...\n", depth);
    }

    *puzzle = backup;

    return BACKTRACK_NO_SOLUTION;
}

BacktrackingStatus SolveWithBacktracking(
    Puzzle *puzzle,
    BacktrackingStats *stats)
{
    if (puzzle == NULL) {
        return BACKTRACK_ERROR;
    }

    if (stats != NULL) {
        memset(stats, 0, sizeof(*stats));
    }

    Puzzle original = *puzzle;

    /*
     * 只在搜尋樹根節點執行完整探測。
     */
    // int unknownBeforeProbe =
    // CountUnknownCells(puzzle);

    PropagationStatus propagationStatus =
        FullyProbe(puzzle);

    // int unknownAfterProbe =
    //     CountUnknownCells(puzzle);

    // printf("Unknown before probe=%d\n", unknownBeforeProbe);
    // printf("Unknown after probe=%d\n", unknownAfterProbe);

    if (propagationStatus ==
        PROPAGATION_CONTRADICTION) {

        *puzzle = original;
        return BACKTRACK_NO_SOLUTION;
    }

    if (propagationStatus ==
        PROPAGATION_SOLVED) {

        if (ValidateSolvedPuzzle(puzzle)) {
            return BACKTRACK_SOLVED;
        }

        *puzzle = original;
        return BACKTRACK_NO_SOLUTION;
    }

    /*
     * FullyProbe 已到固定點，接著進入純回溯搜尋。
     */
    BacktrackingStatus result =
        BacktrackRecursive(
            puzzle,
            stats,
            0,
            VALUE_LEAST_COMMON_FIRST);

    if (result != BACKTRACK_SOLVED) {
        *puzzle = original;
    }

    return result;
}

BacktrackingStatus SolveWithRestart(
    Puzzle *puzzle,
    BacktrackingStats *finalStats)
{
    if (puzzle == NULL) {
        return BACKTRACK_ERROR;
    }

    Puzzle original = *puzzle;

    /*
     * 根節點的 FullyProbe 只做一次。
     */
    PropagationStatus probeStatus =
        FullyProbe(puzzle);

    if (probeStatus ==
        PROPAGATION_CONTRADICTION) {
        *puzzle = original;
        return BACKTRACK_NO_SOLUTION;
    }

    if (probeStatus ==
        PROPAGATION_SOLVED) {
        return ValidateSolvedPuzzle(puzzle)
            ? BACKTRACK_SOLVED
            : BACKTRACK_NO_SOLUTION;
    }

    Puzzle stableRoot = *puzzle;

    /*
     * 第一階段：少見優先。
     */
    BacktrackingStats rareStats = {0};
    rareStats.nodeLimit = 10000;

    BacktrackingStatus status =
        BacktrackRecursive(
            puzzle,
            &rareStats,
            0,
            VALUE_LEAST_COMMON_FIRST);

    if (status == BACKTRACK_SOLVED) {
        if (finalStats != NULL) {
            *finalStats = rareStats;
        }

        return BACKTRACK_SOLVED;
    }

    if (status == BACKTRACK_ERROR) {
        *puzzle = original;
        return BACKTRACK_ERROR;
    }

    if (status == BACKTRACK_NO_SOLUTION) {
        *puzzle = original;
        return BACKTRACK_NO_SOLUTION;
    }

    /*
     * CUTOFF：改用常見優先重新搜尋。
     */
    *puzzle = stableRoot;

    BacktrackingStats commonStats = {0};
    commonStats.nodeLimit = 0; /* 不限制 */

    status = BacktrackRecursive(
        puzzle,
        &commonStats,
        0,
        VALUE_MOST_COMMON_FIRST);

    if (finalStats != NULL) {
        /*
         * 統計應包含兩次搜尋成本。
         */
        finalStats->nodes =
            rareStats.nodes +
            commonStats.nodes;

        finalStats->branches =
            rareStats.branches +
            commonStats.branches;

        finalStats->contradictions =
            rareStats.contradictions +
            commonStats.contradictions;

        finalStats->maxDepth =
            rareStats.maxDepth >
                    commonStats.maxDepth
                ? rareStats.maxDepth
                : commonStats.maxDepth;

        finalStats->nodeLimit = 0;
    }

    if (status != BACKTRACK_SOLVED) {
        *puzzle = original;
    }

    return status;
}

// ------------ [[ testing ]] ------------

static void FillLine(
    CellState line[BOARD_SIZE],
    CellState state)
{
    for (int i = 0; i < BOARD_SIZE; i++) {
        line[i] = state;
    }
}

static void TestIsLineFixable(void)
{
    CellState line[BOARD_SIZE];
    Clue clue;

    /*
     * 測試一：
     * uuu + 後面全空，提示 [3]
     * 可以是 111000...
     */
    FillLine(line, EMPTY);
    line[0] = UNKNOWN;
    line[1] = UNKNOWN;
    line[2] = UNKNOWN;

    clue.count = 1;
    clue.clue[0] = 3;

    printf("Test 1: %s\n",
           IsLineFixable(line, &clue) ? "PASS" : "FAIL");

    /*
     * 測試二：
     * 101 + 後面全空，提示 [3]
     * 中間已知是 EMPTY，不可能形成連續三格。
     */
    FillLine(line, EMPTY);
    line[0] = BLACK;
    line[1] = EMPTY;
    line[2] = BLACK;

    printf("Test 2: %s\n",
           !IsLineFixable(line, &clue) ? "PASS" : "FAIL");

    /*
     * 測試三：
     * 111 + 後面全空，提示 [3]
     */
    FillLine(line, EMPTY);
    line[0] = BLACK;
    line[1] = BLACK;
    line[2] = BLACK;

    printf("Test 3: %s\n",
           IsLineFixable(line, &clue) ? "PASS" : "FAIL");

    /*
     * 測試四：
     * 1111 + 後面全空，提示 [3]
     * 多出一個 BLACK，因此不可行。
     */
    FillLine(line, EMPTY);
    line[0] = BLACK;
    line[1] = BLACK;
    line[2] = BLACK;
    line[3] = BLACK;

    printf("Test 4: %s\n",
           !IsLineFixable(line, &clue) ? "PASS" : "FAIL");

    /*
     * 測試五：
     * 沒有提示，整條線沒有 BLACK，應可行。
     */
    FillLine(line, UNKNOWN);
    clue.count = 0;

    printf("Test 5: %s\n",
           IsLineFixable(line, &clue) ? "PASS" : "FAIL");

    /*
     * 測試六：
     * 沒有提示，但存在 BLACK，應不可行。
     */
    FillLine(line, UNKNOWN);
    line[10] = BLACK;
    clue.count = 0;

    printf("Test 6: %s\n",
           !IsLineFixable(line, &clue) ? "PASS" : "FAIL");
}

// static void TestSolveLine1(void) {

//     CellState line[BOARD_SIZE];
//     Clue clue = {0};

//     FillLine(line, EMPTY);

//     line[0] = UNKNOWN;
//     line[1] = UNKNOWN;
//     line[2] = UNKNOWN;

//     clue.count = 1;
//     clue.clue[0] = 3;

//     LineResult result = SolveLine(line, &clue);

//     printf("Test SolveLine 1\n");
//     printf("Input:  ");
//     PrintLine(line);

//     printf("Result: ");

//     if (result.feasible) {
//         PrintLine(result.cells);
//     }
//     else {
//         printf("not feasible\n");
//     }
// }

// static void TestSolveLine2(void) {

//     CellState line[BOARD_SIZE];
//     Clue clue = {0};

//     FillLine(line, UNKNOWN);

//     clue.count = 1;
//     clue.clue[0] = 24;

//     LineResult result = SolveLine(line, &clue);

//     printf("Test SolveLine 2\n");
//     printf("Input:  ");
//     PrintLine(line);

//     printf("Result: ");

//     if (result.feasible) {
//         PrintLine(result.cells);
//     }
//     else {
//         printf("not feasible\n");
//     }
// }

// static void TestSolveLine3(void) {

//     CellState line[BOARD_SIZE];
//     Clue clue = {0};

//     FillLine(line, UNKNOWN);

//     clue.count = 0;

//     LineResult result = SolveLine(line, &clue);

//     printf("Test SolveLine 3\n");
//     printf("Input:  ");
//     PrintLine(line);

//     printf("Result: ");

//     if (result.feasible) {
//         PrintLine(result.cells);
//     }
//     else {
//         printf("not feasible\n");
//     }
// }

// static void TestSolveLine4(void) {
    
//     CellState line[BOARD_SIZE];
//     Clue clue = {0};

//     FillLine(line, EMPTY);

//     line[0] = BLACK;
//     line[1] = EMPTY;
//     line[2] = BLACK;

//     clue.count = 1;
//     clue.clue[0] = 3;

//     LineResult result = SolveLine(line, &clue);

//     printf("Test SolveLine 4: %s\n",
//            result.feasible
//                ? "FAIL"
//                : "PASS");
// }

// static void TestSolveLine(void) {
//     TestSolveLine1();
//     TestSolveLine2();
//     TestSolveLine3();
//     TestSolveLine4();
// }

void PrintLineResult(const LineResult *result) {
    
    if (result == NULL) {
        return;
    }

    if (!result->feasible) {
        printf("not feasible\n");
        return;
    }

    PrintLine(result->cells);
}

static void InitializeUnknownBoard(Puzzle *puzzle) {

    memset(puzzle, 0, sizeof(*puzzle));

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            puzzle->board[row][col] = UNKNOWN;
        }
    }
}

static void TestPropagationSolved(void) {

    Puzzle puzzle;
    InitializeUnknownBoard(&puzzle);

    /*
     * row 0 = [25]
     */
    puzzle.rowClues[0].count = 1;
    puzzle.rowClues[0].clue[0] = 25;

    /*
     * row 1～24 沒有提示。
     * memset 後 count 已經是 0。
     */

    /*
     * 每一條 column 都是 [1]。
     */
    for (int col = 0; col < BOARD_SIZE; col++) {
        puzzle.colClues[col].count = 1;
        puzzle.colClues[col].clue[0] = 1;
    }

    PropagationStatus status = Propagate(&puzzle);

    printf("TestPropagationSolved: ");

    if (status == PROPAGATION_SOLVED) {
        printf("PASS\n");
    }
    else {
        printf("FAIL, status = %d\n", status);
    }

    PrintBoard(&puzzle);
}

static void TestPropagationStable(void) {

    Puzzle puzzle;
    InitializeUnknownBoard(&puzzle);

    for (int i = 0; i < BOARD_SIZE; i++) {
        puzzle.rowClues[i].count = 1;
        puzzle.rowClues[i].clue[0] = 1;

        puzzle.colClues[i].count = 1;
        puzzle.colClues[i].clue[0] = 1;
    }

    PropagationStatus status = Propagate(&puzzle);

    printf("TestPropagationStable: ");

    if (status == PROPAGATION_STABLE) {
        printf("PASS\n");
    }
    else {
        printf("FAIL, status = %d\n", status);
    }

    PrintBoard(&puzzle);
}

static void TestPropagationContradiction(void) {
    Puzzle puzzle;
    InitializeUnknownBoard(&puzzle);

    /*
     * 所有 clue count 都是 0。
     */
    puzzle.board[0][0] = BLACK;

    PropagationStatus status = Propagate(&puzzle);

    printf("TestPropagationContradiction: ");

    if (status == PROPAGATION_CONTRADICTION) {
        printf("PASS\n");
    }
    else {
        printf("FAIL, status = %d\n", status);
    }
}

static void TestPropagation(void) {
    TestPropagationSolved();
    TestPropagationStable();
    TestPropagationContradiction();
}

static void TestFullyProbeSolved(void) {

    Puzzle puzzle;
    InitializeUnknownBoard(&puzzle);

    puzzle.rowClues[0].count = 1;
    puzzle.rowClues[0].clue[0] = 25;

    for (int col = 0; col < BOARD_SIZE; col++) {
        puzzle.colClues[col].count = 1;
        puzzle.colClues[col].clue[0] = 1;
    }

    PropagationStatus status = FullyProbe(&puzzle);

    printf("TestFullyProbeSolved: %s\n",
           status == PROPAGATION_SOLVED
               ? "PASS"
               : "FAIL");
}

static void TestFullyProbeStable(void) {

    Puzzle puzzle;
    InitializeUnknownBoard(&puzzle);

    for (int i = 0; i < BOARD_SIZE; i++) {
        puzzle.rowClues[i].count = 1;
        puzzle.rowClues[i].clue[0] = 1;

        puzzle.colClues[i].count = 1;
        puzzle.colClues[i].clue[0] = 1;
    }

    PropagationStatus status = FullyProbe(&puzzle);

    printf("TestFullyProbeStable: %s\n",
           status == PROPAGATION_STABLE
               ? "PASS"
               : "FAIL");
}

static void TestFullyProbeContradiction(void) {

    Puzzle puzzle;
    InitializeUnknownBoard(&puzzle);

    /*
     * 所有提示都是空，但棋盤上已有 BLACK。
     */
    puzzle.board[0][0] = BLACK;

    PropagationStatus status = FullyProbe(&puzzle);

    printf("TestFullyProbeContradiction: %s\n",
           status == PROPAGATION_CONTRADICTION
               ? "PASS"
               : "FAIL");
}

static void TestFullyProbe(void) {
    TestFullyProbeSolved();
    TestFullyProbeStable();
    TestFullyProbeContradiction();
}

static void TestBacktrackingRequired(void)
{
    Puzzle puzzle;
    InitializeUnknownBoard(&puzzle);

    puzzle.rowClues[0].count = 1;
    puzzle.rowClues[0].clue[0] = 1;

    puzzle.rowClues[1].count = 1;
    puzzle.rowClues[1].clue[0] = 1;

    puzzle.colClues[0].count = 1;
    puzzle.colClues[0].clue[0] = 1;

    puzzle.colClues[1].count = 1;
    puzzle.colClues[1].clue[0] = 1;

    Puzzle afterProbe = puzzle;

    PropagationStatus probeStatus =
        FullyProbe(&afterProbe);

    BacktrackingStats stats;

    BacktrackingStatus solveStatus =
        SolveWithBacktracking(&puzzle, &stats);

    bool passed =
        probeStatus == PROPAGATION_STABLE &&
        solveStatus == BACKTRACK_SOLVED &&
        stats.branches > 0;

    printf(
        "TestBacktrackingRequired: %s\n",
        passed ? "PASS" : "FAIL");

    if (solveStatus == BACKTRACK_SOLVED) {
        PrintBoard(&puzzle);
    }
}

static void TestBacktrackingNoSolution(void)
{
    Puzzle puzzle;
    InitializeUnknownBoard(&puzzle);

    puzzle.rowClues[0].count = 1;
    puzzle.rowClues[0].clue[0] = 1;

    /*
     * 所有 column clue count 都是 0。
     */

    BacktrackingStats stats;

    BacktrackingStatus status =
        SolveWithBacktracking(&puzzle, &stats);

    printf(
        "TestBacktrackingNoSolution: %s\n",
        status == BACKTRACK_NO_SOLUTION
            ? "PASS"
            : "FAIL");
}

static void TestBacktrackingAlreadySolvable(void)
{
    Puzzle puzzle;
    InitializeUnknownBoard(&puzzle);

    puzzle.rowClues[0].count = 1;
    puzzle.rowClues[0].clue[0] = BOARD_SIZE;

    for (int col = 0; col < BOARD_SIZE; col++) {
        puzzle.colClues[col].count = 1;
        puzzle.colClues[col].clue[0] = 1;
    }

    BacktrackingStats stats;

    BacktrackingStatus status =
        SolveWithBacktracking(&puzzle, &stats);

    bool passed =
        status == BACKTRACK_SOLVED &&
        stats.branches == 0;

    printf(
        "TestBacktrackingAlreadySolvable: %s\n",
        passed ? "PASS" : "FAIL");
}

static void TestBacktracking(void)
{
    TestBacktrackingRequired();
    TestBacktrackingNoSolution();
    TestBacktrackingAlreadySolvable();
}

static bool SameBoard(
    const Puzzle *a,
    const Puzzle *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            if (a->board[row][col] !=
                b->board[row][col]) {
                return false;
            }
        }
    }

    return true;
}

static void TestLocalPropagation(
    const Puzzle *stablePuzzle)
{
    if (stablePuzzle == NULL) {
        printf("TestLocalPropagation: invalid input\n");
        return;
    }

    int testRow = -1;
    int testCol = -1;

    /*
     * 找一個 UNKNOWN 格子。
     */
    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            if (stablePuzzle->board[row][col] == UNKNOWN) {
                testRow = row;
                testCol = col;
                break;
            }
        }

        if (testRow >= 0) {
            break;
        }
    }

    if (testRow < 0) {
        printf(
            "TestLocalPropagation: "
            "board is already solved\n");

        return;
    }

    Puzzle full = *stablePuzzle;
    Puzzle local = *stablePuzzle;

    full.board[testRow][testCol] = BLACK;
    local.board[testRow][testCol] = BLACK;

    PropagationStatus fullStatus =
        Propagate(&full);

    PropagationStatus localStatus =
        PropagateFromCell(
            &local,
            testRow,
            testCol);

    bool passed =
        fullStatus == localStatus &&
        SameBoard(&full, &local);

    printf(
        "TestLocalPropagation BLACK (%d, %d): %s\n",
        testRow,
        testCol,
        passed ? "PASS" : "FAIL");

    /*
     * 再測試 EMPTY 分支。
     */
    full = *stablePuzzle;
    local = *stablePuzzle;

    full.board[testRow][testCol] = EMPTY;
    local.board[testRow][testCol] = EMPTY;

    fullStatus = Propagate(&full);

    localStatus = PropagateFromCell(
        &local,
        testRow,
        testCol);

    passed =
        fullStatus == localStatus &&
        SameBoard(&full, &local);

    printf(
        "TestLocalPropagation EMPTY (%d, %d): %s\n",
        testRow,
        testCol,
        passed ? "PASS" : "FAIL");
}

// ------------------------- [[ main function ]] -------------------------

int main(void) {

    input = fopen("nonogram_input.txt", "r");
    
    if (input == NULL) {
        printf("error opening file\n");
        return EXIT_FAILURE;
    }

    if (!InitializeLineStateCache()) {
        fprintf(
            stderr,
            "Warning: failed to initialize "
            "line-state cache; continuing without it.\n");
    }

    // FILE *output = fopen("nonogram_output.txt", "w");

    // if (output == NULL) {
    //     fprintf(stderr, "error opening nonogram_output.txt\n");
    //     fclose(input);
    //     return EXIT_FAILURE;
    // }

    // fclose(output);

    clock_t totalStart = clock();

    int puzzleCount = LAST_PUZZLE - FIRST_PUZZLE + 1;

    int solvedCount = 0;
    int noSolutionCount = 0;
    int errorCount = 0;

    double slowestTime = 0.0;
    int slowestPuzzle = -1;

    for (int puzzleNum = FIRST_PUZZLE; puzzleNum <= LAST_PUZZLE; puzzleNum++) {

        printf("Puzzle %4d ", puzzleNum);

        clock_t start = clock();
        Puzzle *puzzle = CreatePuzzle();

        if (puzzle == NULL) {
            fprintf(
                stderr,
                "Puzzle %d: failed to allocate puzzle\n",
                puzzleNum);

            errorCount++;
            break;
        }

        // TestIsLineFixable();

        // bool fixable = IsLineFixable(
        //     line,
        //     &puzzle->rowClues[0]);

        // printf("row 0 is %s\n",
        //     fixable ? "fixable" : "not fixable");

        // TestSolveLine();
        // TestPropagation();
        // TestFullyProbe();
        // TestBacktracking();

        ReadClues(puzzleNum, puzzle);

        // Puzzle testPuzzle = *puzzle;

        // PropagationStatus initialStatus =
        //     Propagate(&testPuzzle);

        // if (initialStatus == PROPAGATION_STABLE) {
        //     TestLocalPropagation(&testPuzzle);
        // }

        // int puzzleNum = 3;

        memset(&performanceStats, 0, sizeof(performanceStats));

        CacheStatsSnapshot before = TakeCacheStatsSnapshot();

        BacktrackingStats stats;
        BacktrackingStatus status = SolveWithRestart(puzzle, &stats);

        // if (status == BACKTRACK_SOLVED) {
        //     if (!ValidateSolvedPuzzle(puzzle)) {
        //         fprintf(
        //             stderr,
        //             "internal error: invalid solved puzzle\n");

        //         status = BACKTRACK_ERROR;
        //     }
        // }

        clock_t end = clock();

        double puzzleSeconds = (double)(end - start) / CLOCKS_PER_SEC;
        double cumulativeSeconds = (double)(end - totalStart) / CLOCKS_PER_SEC;

        if (puzzleSeconds > slowestTime) {
            slowestTime = puzzleSeconds;
            slowestPuzzle = puzzleNum;
        }

        switch (status) {
            case BACKTRACK_SOLVED:
                printf("SOLVED      ");
                solvedCount++;
                break;

            case BACKTRACK_NO_SOLUTION:
                printf("NO SOLUTION ");
                noSolutionCount++;
                break;

            case BACKTRACK_ERROR:
                printf("ERROR       ");
                errorCount++;
                break;
        }

        CacheStatsSnapshot after =
            TakeCacheStatsSnapshot();

        unsigned long long puzzleLineHits =
            after.lineHits - before.lineHits;

        unsigned long long puzzleLineMisses =
            after.lineMisses - before.lineMisses;

        unsigned long long puzzleReplacements =
            after.lineReplacements -
            before.lineReplacements;

        unsigned long long puzzleScanCalls =
            after.patternScanCalls -
            before.patternScanCalls;

        unsigned long long puzzlePatternChecks =
            after.patternChecks -
            before.patternChecks;

        printf(
            "| puzzle: %9.3f s"
            " | cumulative: %10.3f s\n",
            puzzleSeconds,
            cumulativeSeconds);
        
        printf(
            "FixDP=%llu, IsLineFixable=%llu, SolveLine=%llu, "
            "Propagate=%llu, Probe=%llu, FullyProbe=%llu\n",
            performanceStats.fixDPCalls,
            performanceStats.isLineFixableCalls,
            performanceStats.solveLineCalls,
            performanceStats.propagateCalls,
            performanceStats.probeCellCalls,
            performanceStats.fullyProbeCalls);

        printf(
            "Backtracking: nodes=%llu, branches=%llu, "
            "contradictions=%llu, maxDepth=%d\n",
            stats.nodes,
            stats.branches,
            stats.contradictions,
            stats.maxDepth);
    
        free(puzzle);

    }

    clock_t totalEnd = clock();

    printf("\nPattern cache statistics:\n");
    printf(
        "entries          = %zu\n",
        patternCache.entryCount);

    printf(
        "patterns         = %zu\n",
        patternCache.patternCount);

    printf(
        "memory           = %.2f MB\n",
        (double)patternCache.memoryBytes /
            (1024.0 * 1024.0));

    printf(
        "hits             = %llu\n",
        patternCache.hits);

    printf(
        "misses           = %llu\n",
        patternCache.misses);

    printf(
        "uncached builds  = %llu\n",
        patternCache.uncachedBuilds);

    unsigned long long totalLookups =
        patternCache.hits +
        patternCache.misses;

    if (totalLookups > 0) {
        printf(
            "hit rate         = %.2f%%\n",
            100.0 *
            (double)patternCache.hits /
            (double)totalLookups);
    }

    PrintLineStateCacheStats();

    DestroyLineStateCache();
    DestroyPatternCache();

    printf("\nPattern scan statistics:\n");
    printf("scan calls       = %llu\n", patternScanCalls);
    printf("pattern checks   = %llu\n", patternChecks);
    printf("largest set      = %zu\n", maximumPatternSetSize);

    if (patternScanCalls > 0) {
        printf(
            "average checks  = %.2f\n",
            (double)patternChecks /
                (double)patternScanCalls);
    }

    // PrintBoard(puzzle);
    // ShowExeTime(start, end);
    // WritePuzzleAnswer("nonogram_output.txt", puzzle, puzzleNum);

    double totalSeconds =
        (double)(totalEnd - totalStart) /
        CLOCKS_PER_SEC;

    printf("\n");
    printf("========================================\n\n");
    printf("Finished %d puzzles\n", puzzleCount);
    printf("Solved          : %d\n", solvedCount);
    printf("No solution     : %d\n", noSolutionCount);
    printf("Errors          : %d\n", errorCount);
    printf("Total time      : %.3f s\n", totalSeconds);
    printf("Slowest puzzle  : %d (%.3f s)\n", slowestPuzzle, slowestTime);
    fclose(input);
    
    return solvedCount == BACKTRACK_SOLVED ? EXIT_SUCCESS : EXIT_FAILURE;

}