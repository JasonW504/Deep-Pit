#pragma once
// ---------------------------------------------------------------------------
//  levels.h  -  hand-built levels for "The Deep Pit"
//
//  Tile legend
//    #  solid dirt/rock            =  one-way wood plank (drop with S + Space)
//    H  ladder                     /  \  smooth ramps (rise right / rise left)
//    >  <  stairs (rise right / rise left, same physics as ramps)
//    T  wall torch (decoration)    t  wall torch you can take (press E)
//    P  player start               B  stairs back to previous level
//    X  way up to the next level   G  locked gate (needs the captain's key)
//    p  prisoner with a stick      q  prisoner with a pickaxe
//    g  guard (baton)              c  guard captain (baton + gate key)
//    h  bread (heals)              .  air
// ---------------------------------------------------------------------------
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

struct LevelDef {
    std::string name;
    int w = 0, h = 0;
    std::vector<std::string> rows;
};

namespace levelgen {

struct Canvas {
    int w, h;
    std::vector<std::string> g;
    Canvas(int W, int H) : w(W), h(H), g(H, std::string(W, '.')) {}

    void put(int x, int y, char c) {          // always write
        if (x >= 0 && y >= 0 && x < w && y < h) g[y][x] = c;
    }
    void putAir(int x, int y, char c) {       // only write into empty space
        if (x >= 0 && y >= 0 && x < w && y < h && g[y][x] == '.') g[y][x] = c;
    }
    void rect(int x0, int y0, int x1, int y1, char c) {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) put(x, y, c);
    }
    void border() {
        rect(0, 0, w - 1, 0, '#');
        rect(0, h - 1, w - 1, h - 1, '#');
        rect(0, 0, 0, h - 1, '#');
        rect(w - 1, 0, w - 1, h - 1, '#');
    }
    // floorRow = row index of the first solid row of the cave floor
    void floor(int floorRow) { rect(1, floorRow, w - 2, h - 2, '#'); }

    // A diagonal run of n tiles starting at (x0,y0).
    //  riseRight: tiles go up as x increases  -> (x0+i, y0-i)
    //  otherwise: tiles go down as x increases -> (x0+i, y0+i)
    // Dirt is packed underneath so it looks like a hill.
    void slope(int x0, int y0, int n, bool riseRight, char ch, int fillToRow) {
        for (int i = 0; i < n; ++i) {
            int x = x0 + i;
            int y = riseRight ? y0 - i : y0 + i;
            put(x, y, ch);
            for (int yy = y + 1; yy <= fillToRow; ++yy) put(x, yy, '#');
        }
    }
    void ladder(int x, int y0, int y1) { rect(x, y0, x, y1, 'H'); }
    void planks(int x0, int x1, int y) { rect(x0, y, x1, y, '='); }
    void torches(std::initializer_list<std::pair<int,int>> l, char c = 'T') {
        for (auto& p : l) putAir(p.first, p.second, c);
    }
    void gate(int x) { rect(x, 1, x, h - 3, 'G'); }
    LevelDef done(const std::string& name) { return LevelDef{name, w, h, g}; }
};

inline LevelDef level1() {
    Canvas c(72, 17);
    c.border();
    c.floor(15);                                   // floor top = row 15

    // --- west cave: a ladder up to a wooden ledge with bread -------------
    c.planks(8, 13, 11);
    c.ladder(14, 11, 14);
    c.put(10, 10, 'h');
    c.put(3, 14, 'P');
    c.put(9, 14, 'p');                             // first prisoner (stick)
    c.put(17, 14, 'p');

    // --- ramp up onto a dirt shelf, stairs back down ----------------------
    c.slope(21, 14, 4, true, '/', 14);             // (21,14)..(24,11)
    c.rect(25, 11, 35, 14, '#');
    c.slope(36, 11, 4, false, '<', 14);            // (36,11)..(39,14)  stairs
    c.put(30, 10, 'g');                            // guard on the shelf
    c.put(33, 9, 't');                             // take this torch!

    // --- upper deck with the captain (and the key) ------------------------
    c.ladder(26, 7, 10);
    c.planks(27, 36, 7);
    c.put(32, 6, 'c');
    c.put(28, 5, 't');

    // --- east cave, gate, way out -----------------------------------------
    c.put(46, 14, 'p');
    c.put(50, 14, 'q');
    c.put(54, 14, 'g');
    c.put(45, 14, 'h');
    c.gate(60);
    c.put(65, 14, 'g');
    c.put(69, 14, 'X');

    c.torches({{6,6},{16,6},{30,3},{44,6},{56,6},{64,6},{68,9}});
    return c.done("LEVEL 1 - THE LOWER PITS");
}

inline LevelDef level2() {
    Canvas c(78, 17);
    c.border();
    c.floor(15);

    c.put(2, 14, 'B');
    c.put(4, 14, 'P');

    // --- stairs up a big dirt hill, ramp down the other side --------------
    c.slope(8, 14, 4, true, '>', 14);              // (8,14)..(11,11) stairs
    c.rect(12, 11, 30, 14, '#');
    c.slope(31, 11, 4, false, '\\', 14);           // (31,11)..(34,14) ramp
    c.put(15, 10, 'p');
    c.put(22, 10, 'g');
    c.put(27, 10, 'q');
    c.put(20, 9, 't');
    c.put(25, 10, 'h');

    // --- the long hall ----------------------------------------------------
    c.put(38, 14, 'p');
    c.put(42, 14, 'q');
    c.put(47, 14, 'g');
    c.put(36, 14, 'h');

    // --- ladder to the guards' walkway (captain + key) --------------------
    c.ladder(52, 6, 14);
    c.planks(44, 51, 6);
    c.planks(53, 70, 6);
    c.put(58, 5, 'g');
    c.put(66, 5, 'c');
    c.put(56, 4, 't');
    c.put(62, 14, 'q');

    // --- gate and exit ----------------------------------------------------
    c.gate(72);
    c.put(74, 14, 'g');
    c.put(75, 14, 'X');

    c.torches({{5,5},{14,5},{24,5},{36,5},{40,10},{48,10},{60,3},{68,3},{70,11},{74,9}});
    return c.done("LEVEL 2 - THE LONG HALL");
}

inline LevelDef level3() {
    Canvas c(84, 17);
    c.border();
    c.floor(15);

    c.put(2, 14, 'B');
    c.put(4, 14, 'P');

    // --- prisoners' corridor with a ladder to the captain -----------------
    c.put(9, 14, 'p');
    c.put(14, 14, 'q');
    c.put(18, 14, 'g');
    c.put(11, 14, 'h');
    c.ladder(22, 7, 14);
    c.planks(23, 34, 7);
    c.planks(14, 21, 7);
    c.put(26, 6, 'g');
    c.put(31, 6, 'c');
    c.put(24, 5, 't');
    c.put(16, 6, 'q');
    c.put(33, 14, 'g');
    c.put(29, 14, 'p');

    c.gate(38);

    // --- the long ramp up to the surface ----------------------------------
    c.slope(40, 14, 8, true, '/', 14);             // (40,14)..(47,7)
    c.rect(48, 7, 82, 14, '#');
    c.put(54, 6, 'g');
    c.put(60, 6, 'q');
    c.put(66, 6, 'g');
    c.put(72, 6, 'c');                             // elite guard
    c.put(50, 5, 't');
    c.put(78, 6, 'h');
    c.put(81, 6, 'X');

    c.torches({{6,6},{16,10},{28,3},{36,6},{44,3},{52,3},{62,3},{70,3},{77,3}});
    return c.done("LEVEL 3 - THE WAY TO THE SURFACE");
}

inline std::vector<LevelDef> all() { return {level1(), level2(), level3()}; }

} // namespace levelgen
