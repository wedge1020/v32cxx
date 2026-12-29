// #tilemap: the layers of a Tiled map in ROM (CSV and Base64+zlib data, a named layer), read as NAME[y][x]
// from a namespace, a class and main, with NAME_WIDTH ... as constants.  Self-checking: test_errors ends at 0.
#include "video.h"
#include "string.h"

#tilemap MAP    "maps/level.tmx"
#tilemap WALLS  "maps/level.tmx" "walls"    // a named layer
#tilemap PACKED "maps/level64.tmx"
#tilemap CONV   "maps/level.vmap" 4        // converted: the width is given; one flip mark, dropped

int test_errors = -1;

namespace level {
    int walls() {
        int s = 0;
        for (int y = 0; y < WALLS_HEIGHT; y++) {
            const int *row = WALLS[y];
            for (int x = 0; x < WALLS_WIDTH; x++) s += row[x];
        }
        return s;
    }
}

class Adder {
public:
    int sum;
    Adder() : sum(0) {}
    void add() {
        for (int y = 0; y < MAP_HEIGHT; y++)
            for (int x = 0; x < MAP_WIDTH; x++) sum += MAP[y][x];
    }
};

void main() {
    int errors = 0, packed = 0, x = 4;
    Adder a;
    a.add();
    for (int y = 0; y < PACKED_HEIGHT; y++)
        for (int i = 0; i < PACKED_WIDTH; i++) packed += PACKED[y][i];
    if (a.sum != 92) errors++;
    if (packed != 92) errors++;
    if (level::walls() != 8) errors++;
    if (MAP_WIDTH != 5 || MAP_HEIGHT != 3 || MAP_TILE_WIDTH != 16 || MAP_TILE_HEIGHT != 8) errors++;
    if (sizeof(MAP) / sizeof(MAP[0]) != MAP_HEIGHT) errors++;
    int cells[MAP_WIDTH * MAP_HEIGHT];
    cells[MAP_WIDTH * MAP_HEIGHT - 1] = MAP[2][x];
    const int *corner = &MAP[2][x];
    if (cells[14] != 14 || *corner != 14 || MAP[1][0] != 5) errors++;
    if (CONV_WIDTH != 4 || CONV_HEIGHT != 2 || CONV[0][2] != -1 || CONV[0][3] != 5 || CONV[1][3] != 10) errors++;
    int text[20];
    itoa(a.sum, text, 10);
    print_at(0, 0, text);
    test_errors = errors;
}
