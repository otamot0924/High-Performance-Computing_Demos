// 25x25 nonogram solver

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>

#define BOARD_SIZE 25
#define MAX_CLUES (BOARD_SIZE + 1) / 2 // 1 1 1 1 ... 1 = 13 * 1s
#define PUZZLE_COUNT 1000
#define MEMO_UNVISITED -1
#define MEMO_FALSE 0
#define MEMO_TRUE 1

typedef enum {
    EMPTY = 0,
    BLACK = 1,
    UNKNOWN = 2
} CellState;

typedef struct {
    int count; // r = number of black segments in the line
    int clue[MAX_CLUES]; // d = lengths of the ith black segments
} Clue; // description

typedef struct {
    bool feasible; // has answer or not
    CellState cells[BOARD_SIZE]; // what it looks
} LineResult;

typedef struct {
    CellState board[BOARD_SIZE][BOARD_SIZE]; // i = row, j = col

    Clue rowClues[BOARD_SIZE];
    Clue colClues[BOARD_SIZE];
} Puzzle;

FILE *input;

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

LineResult SolveLine(
    const CellState line[BOARD_SIZE],
    const Clue *clue)
{

    LineResult result;

    /*
     * 先初始化成不可行。
     * 若中途發現錯誤或矛盾，就可以直接回傳。
     */
    result.feasible = false;

    for (int i = 0; i < BOARD_SIZE; i++) {
        result.cells[i] = UNKNOWN;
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

Puzzle *CreatePuzzle() {

    Puzzle *puzzle = malloc(sizeof(*puzzle));

    // init board to unknown
    for (int row = 0; row < BOARD_SIZE; row++) {

        for (int col = 0; col < BOARD_SIZE; col++) {
            puzzle->board[row][col] = UNKNOWN;
        }

    }

    printf("puzzle created\n");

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

void CopyRowToLine(Puzzle *puzzle, int row, CellState line[BOARD_SIZE]) {

    for (int col = 0; col < BOARD_SIZE; col++) {
        line[col] = puzzle->board[row][col];
    }

}

void CopyColToLine(Puzzle *puzzle, int col, CellState line[BOARD_SIZE]) {

    for (int row = 0; row < BOARD_SIZE; row++) {
        line[row] = puzzle->board[row][col];
    }
    
}

// read clues for current puzzle, former 25 = row clues, later 25 = col clues
void ReadClues(int puzzleNum, Puzzle *puzzle) {

    printf("reading clues for puzzle number: %d\n", puzzleNum);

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

                    printf("clues read successfully for puzzle number: %d\n", puzzleNum);
                    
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

void Propagate(int *G) {

}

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

static void TestSolveLine1(void) {

    CellState line[BOARD_SIZE];
    Clue clue = {0};

    FillLine(line, EMPTY);

    line[0] = UNKNOWN;
    line[1] = UNKNOWN;
    line[2] = UNKNOWN;

    clue.count = 1;
    clue.clue[0] = 3;

    LineResult result = SolveLine(line, &clue);

    printf("Test SolveLine 1\n");
    printf("Input:  ");
    PrintLine(line);

    printf("Result: ");

    if (result.feasible) {
        PrintLine(result.cells);
    }
    else {
        printf("not feasible\n");
    }
}

static void TestSolveLine2(void) {

    CellState line[BOARD_SIZE];
    Clue clue = {0};

    FillLine(line, UNKNOWN);

    clue.count = 1;
    clue.clue[0] = 24;

    LineResult result = SolveLine(line, &clue);

    printf("Test SolveLine 2\n");
    printf("Input:  ");
    PrintLine(line);

    printf("Result: ");

    if (result.feasible) {
        PrintLine(result.cells);
    }
    else {
        printf("not feasible\n");
    }
}

static void TestSolveLine3(void) {

    CellState line[BOARD_SIZE];
    Clue clue = {0};

    FillLine(line, UNKNOWN);

    clue.count = 0;

    LineResult result = SolveLine(line, &clue);

    printf("Test SolveLine 3\n");
    printf("Input:  ");
    PrintLine(line);

    printf("Result: ");

    if (result.feasible) {
        PrintLine(result.cells);
    }
    else {
        printf("not feasible\n");
    }
}

static void TestSolveLine4(void) {
    
    CellState line[BOARD_SIZE];
    Clue clue = {0};

    FillLine(line, EMPTY);

    line[0] = BLACK;
    line[1] = EMPTY;
    line[2] = BLACK;

    clue.count = 1;
    clue.clue[0] = 3;

    LineResult result = SolveLine(line, &clue);

    printf("Test SolveLine 4: %s\n",
           result.feasible
               ? "FAIL"
               : "PASS");
}

static void TestSolveLine(void) {
    TestSolveLine1();
    TestSolveLine2();
    TestSolveLine3();
    TestSolveLine4();
}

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

int main(void) {

    input = fopen("nonogram_input.txt", "r");
    
    if (input == NULL) {
        printf("error opening file\n");
        return EXIT_FAILURE;
    }

    clock_t start = clock();

    Puzzle *puzzle = CreatePuzzle();

    if (puzzle == NULL) {
        fprintf(stderr, "failed to allocate puzzle\n");
        fclose(input);
        return EXIT_FAILURE;
    }
    CellState line[BOARD_SIZE];

    // TestIsLineFixable();

    // bool fixable = IsLineFixable(
    //     line,
    //     &puzzle->rowClues[0]);

    // printf("row 0 is %s\n",
    //     fixable ? "fixable" : "not fixable");

    TestSolveLine();

    clock_t end = clock();

    ShowExeTime(start, end);

    
    fclose(input);
    return EXIT_SUCCESS;

}