/* lazy include */
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "board.h"
using namespace std;

// Board::Board()
// {
//     for( int i = 0 ; i < 50 ; ++i )
// 	{
//         data[i] = ( ( 0x1LL << 50 ) - 0x1LL );
// 		oldData[i] = 0;
// 	}
	
//     size = 0;
// }

int checkAns( Board& board , int data[] )
{
    for( int i = 0 ; i < 25 ; ++i )
    {
        int n=0, c=0;
        for( int j = 0 ; j < 25 ; ++j )
        {
            uint64_t val = getBit(board,i,j);
            if(!(val==BIT_ONE
                        || val==BIT_ZERO ))
            { 	
                printf("Pixel illegal(%" PRIu64 ").\n",val); 
                return 0; 
            }

            if( val==BIT_ONE )
                n++;
            else if( val==BIT_ZERO || j == 24 )
            {
                if( n != 0 )
                {
                    if( data[(i)*14+c+1] != n )
                    {
                        printf("Error answer\n");
                        return 0;
                    }
                    else
                    {
                        n = 0;
                        c++;
                    }
                }
            }
            else
            {
                printf("WTF");
                return 0;
            }
        }
    }

    for( int j = 0 ; j < 25 ; ++j )
    {
        int n = 0 , c = 0;
        for( int i = 0 ; i < 25 ; ++i )
        {
            uint64_t val = getBit(board,i,j);
            if( val==BIT_ONE )
                n++;
            else if( val==BIT_ZERO || i == 24 )
            {
                if( n != 0 )
                {
                    if( data[(j+25)*14+c+1] != n )
                    {
                        printf("Error ans\n");
                        return 0;
                    }
                    else
                    {
                        n=0;
                        c++;
                    }
                }
            }
            else
            {
                printf("WTF");
                return 0;
            }
        }
    }

    return 1;

}

void printBoard(
    const char *fileName,
    const Board& board,
    int probN)
{
    FILE *out = std::fopen(fileName, "a");

    if (out == nullptr) {
        std::perror("fopen");
        return;
    }

    std::fprintf(out, "$%d\n", probN);

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            std::uint64_t value =
                getBit(board, row, col);

            if (value == BIT_ZERO) {
                std::fprintf(out, "0");
            }
            else if (value == BIT_ONE) {
                std::fprintf(out, "1");
            }
            else {
                std::fprintf(out, "?");
            }

            if (col == BOARD_SIZE - 1) {
                std::fprintf(out, "\n");
            }
            else {
                std::fprintf(out, "\t");
            }
        }
    }

    std::fclose(out);
}

#ifdef DEBUG
    puts("================================");

    puts("MAP=============================");
    for( int i = 0 ; i < 25 ; ++i )
    {
        for( int j = 0 ; j < 25 ; ++j )
        {
            uint64_t val = __GET( board.data[i+25] , j );
            if( BIT_ZERO == val )
                putchar('O');
            if( BIT_ONE == val )
                putchar('@');
            if( BIT_UNKNOWN == val )
                putchar('_');
        }
        putchar('\n');
    }
    puts("================================");
    printf("\n\n");
#endif

void debugBoard(const Board& board)
{
    std::puts("================================");

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            std::uint64_t value =
                getBit(board, row, col);

            if (value == BIT_ZERO) {
                std::putchar('O');
            }
            else if (value == BIT_ONE) {
                std::putchar('@');
            }
            else if (value == BIT_UNKNOWN) {
                std::putchar('_');
            }
            else {
                std::putchar('?');
            }
        }

        std::putchar('\n');
    }

    std::puts("================================");
}

bool ReadAnswer(
    const char *fileName,
    int expectedPuzzleNumber,
    Board& board)
{
    std::ifstream input(fileName);

    if (!input) {
        std::fprintf(
            stderr,
            "Cannot open answer file: %s\n",
            fileName);

        return false;
    }

    std::string token;
    bool found = false;

    while (input >> token) {
        if (!token.empty() && token[0] == '$') {
            char *end = nullptr;

            long puzzleNumber = std::strtol(
                token.c_str() + 1,
                &end,
                10);

            if (end != token.c_str() + 1 &&
                *end == '\0' &&
                puzzleNumber == expectedPuzzleNumber) {
                found = true;
                break;
            }
        }
    }

    if (!found) {
        std::fprintf(
            stderr,
            "Puzzle $%d not found in answer file.\n",
            expectedPuzzleNumber);

        return false;
    }

    for (int row = 0; row < BOARD_SIZE; row++) {
        for (int col = 0; col < BOARD_SIZE; col++) {
            int value;

            if (!(input >> value)) {
                std::fprintf(
                    stderr,
                    "Missing answer value at (%d, %d).\n",
                    row,
                    col);

                return false;
            }

            if (value == 1) {
                setBit(board, row, col, BIT_ONE);
            }
            else if (value == 0) {
                setBit(board, row, col, BIT_ZERO);
            }
            else {
                std::fprintf(
                    stderr,
                    "Illegal answer value %d at (%d, %d).\n",
                    value,
                    row,
                    col);

                return false;
            }
        }
    }

    return true;
}

bool ReadClueData(
    const char *fileName,
    int expectedPuzzleNumber,
    int data[50 * 14])
{
    std::ifstream input(fileName);

    if (!input) {
        std::fprintf(
            stderr,
            "Cannot open clue file: %s\n",
            fileName);

        return false;
    }

    std::memset(data, 0, sizeof(int) * 50 * 14);

    std::string line;
    bool found = false;

    while (std::getline(input, line)) {
        if (!line.empty() && line[0] == '$') {
            char *end = nullptr;

            long puzzleNumber = std::strtol(
                line.c_str() + 1,
                &end,
                10);

            if (end != line.c_str() + 1 &&
                puzzleNumber == expectedPuzzleNumber) {
                found = true;
                break;
            }
        }
    }

    if (!found) {
        std::fprintf(
            stderr,
            "Puzzle $%d not found in clue file.\n",
            expectedPuzzleNumber);

        return false;
    }

    /*
     * 依照目前格式：
     * 前 25 行是 row clues；
     * 後 25 行是 column clues。
     */
    for (int lineIndex = 0; lineIndex < 50; lineIndex++) {
        if (!std::getline(input, line)) {
            std::fprintf(
                stderr,
                "Missing clue line %d.\n",
                lineIndex);

            return false;
        }

        /*
         * 處理 Windows 的 \r\n。
         */
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        std::istringstream parser(line);

        int clueValue;
        int clueCount = 0;
        int base = lineIndex * 14;

        while (parser >> clueValue) {
            /*
             * 若檔案以單一 0 表示沒有提示，
             * 先暫存，稍後轉成 count == 0。
             */
            if (clueCount >= 13) {
                std::fprintf(
                    stderr,
                    "Too many clues on line %d.\n",
                    lineIndex);

                return false;
            }

            data[base + clueCount + 1] = clueValue;
            clueCount++;
        }

        /*
         * 空行表示沒有 clue。
         */
        if (clueCount == 0) {
            data[base] = 0;
            continue;
        }

        /*
         * 單獨一個 0 也視為沒有 clue。
         */
        if (clueCount == 1 &&
            data[base + 1] == 0) {
            data[base] = 0;
            data[base + 1] = 0;
            continue;
        }

        for (int i = 0; i < clueCount; i++) {
            if (data[base + i + 1] <= 0 ||
                data[base + i + 1] > BOARD_SIZE) {
                std::fprintf(
                    stderr,
                    "Illegal clue value on line %d.\n",
                    lineIndex);

                return false;
            }
        }

        data[base] = clueCount;
    }

    return true;
}

int main()
{
    constexpr int puzzleNumber = 3;

    Board board;

    if (!ReadAnswer(
            "nonogram_output.txt",
            puzzleNumber,
            board)) {
        std::fprintf(
            stderr,
            "Failed to read answer.\n");

        return EXIT_FAILURE;
    }

    int clueData[50 * 14];

    if (!ReadClueData(
            "nonogram_input.txt",
            puzzleNumber,
            clueData)) {
        std::fprintf(
            stderr,
            "Failed to read clue data.\n");

        return EXIT_FAILURE;
    }

    debugBoard(board);

    if (checkAns(board, clueData)) {
        std::printf("Accepted\n");
        return EXIT_SUCCESS;
    }

    std::printf("Wrong answer\n");
    return EXIT_FAILURE;
}