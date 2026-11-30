#ifndef BOARD_H
#define BOARD_H

#include <cstdint>

constexpr int BOARD_SIZE = 25;

constexpr std::uint64_t BIT_ZERO = 0;
constexpr std::uint64_t BIT_ONE = 1;
constexpr std::uint64_t BIT_UNKNOWN = 2;

class Board {
public:
    std::uint64_t cells[BOARD_SIZE][BOARD_SIZE];

    Board()
    {
        for (int row = 0; row < BOARD_SIZE; row++) {
            for (int col = 0; col < BOARD_SIZE; col++) {
                cells[row][col] = BIT_UNKNOWN;
            }
        }
    }
};

inline std::uint64_t getBit(
    const Board& board,
    int row,
    int col)
{
    return board.cells[row][col];
}

inline void setBit(
    Board& board,
    int row,
    int col,
    std::uint64_t value)
{
    board.cells[row][col] = value;
}

#endif