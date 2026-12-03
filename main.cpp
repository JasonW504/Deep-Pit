// ---------------------------------------------------------------------------
//  THE DEEP PIT  -  a medieval prison-mine metroidvania (SDL2, C++17)
//
//  Everything is drawn with primitives and every sound is synthesised, so the
//  project has no asset files.  See README.md for controls.
// ---------------------------------------------------------------------------
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "audio.h"
#include "levels.h"

namespace {

constexpr int   T = 32;                 // tile size
constexpr int   VW = 960, VH = 544;     // logical resolution (30 x 17 tiles)
constexpr float PI = 3.14159265f;
constexpr float GRAV = 1500.f;
constexpr float MAXFALL = 900.f;
constexpr float FEET_SKIN = 16.f;       // bottom strip ignored by side collisions (lets us walk ramps)

inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline uint32_t hash2(int x, int y, int s = 0) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)s * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline float frand() { return (float)(rand() & 0xFFFF) / 65535.f; }

struct Col { Uint8 r, g, b, a = 255; };

// ===========================================================================
//  Data
// ===========================================================================
struct Body {
    float x = 0, y = 0, w = 20, h = 40, vx = 0, vy = 0;
    bool ground = false, hitWall = false;
    float cx() const { return x + w * 0.5f; }
    float feet() const { return y + h; }
};

enum class WType { Fists, Stick, Pickaxe, Baton, Torch, Count };
struct WDef { const char* name; char icon; float dmg, stam, reach, windup, active, recover, knock; };
const WDef WD[5] = {
    //  name       icon  dmg  stam reach windup active recover knock
    {"FISTS",   'F',   8.f, 10.f, 30.f, 0.07f, 0.09f, 0.16f, 150.f},
    {"STICK",   'S',  13.f, 14.f, 44.f, 0.10f, 0.10f, 0.21f, 200.f},
    {"PICKAXE", 'P',  32.f, 30.f, 50.f, 0.30f, 0.12f, 0.45f, 360.f},
    {"BATON",   'B',  19.f, 17.f, 46.f, 0.12f, 0.10f, 0.25f, 270.f},
    {"TORCH",   'T',  11.f, 18.f, 42.f, 0.14f, 0.12f, 0.30f, 190.f},
};

enum class IKind { Weapon, Key, Bread };
struct Item {
    IKind kind = IKind::Weapon;
    WType w = WType::Fists;
    int dur = 0;
    Body b;
    bool taken = false;
};

struct WallTorch { float x, y; bool pickable; bool taken = false; float phase; };

enum class EKind { Prisoner, Guard, Captain };
enum class EState { Patrol, Chase, Windup, Strike, Recover, Stagger };
struct Enemy {
    EKind kind = EKind::Prisoner;
    WType weapon = WType::Stick;
    Body b;
    float hp = 30, maxHp = 30, speed = 60, dmg = 8, windup = 0.4f, reach = 40, sight = 220;
    int facing = 1;
    EState st = EState::Patrol;
    float stT = 0, flash = 0, burn = 0, animT = 0, cooldown = 0, homeX = 0, lostT = 0, turnT = 0, deadT = 0;
    bool dead = false, hasKey = false, struck = false;
    int lastHitId = -1;
    int stickDur = 8;
};

struct Level {
    std::string name;
    int w = 0, h = 0;
    std::vector<std::string> g;
    std::vector<Enemy> enemies;
    std::vector<Item> items;
    std::vector<WallTorch> torches;
    float spawnX = 0, spawnY = 0;
    bool hasBack = false, hasExit = false, gateOpen = false;
    float backX = 0, backY = 0, exitX = 0, exitY = 0;

    char at(int tx, int ty) const {
        if (tx < 0 || ty < 0 || tx >= w || ty >= h) return '#';
        return g[ty][tx];
    }
    bool solid(int tx, int ty) const { char c = at(tx, ty); return c == '#' || c == 'G'; }
    bool slope(int tx, int ty) const { char c = at(tx, ty); return c == '/' || c == '\\' || c == '>' || c == '<'; }
    bool ladder(int tx, int ty) const { return at(tx, ty) == 'H'; }
    bool oneWay(int tx, int ty) const {
        char c = at(tx, ty);
        return c == '=' || (c == 'H' && at(tx, ty - 1) != 'H');
    }
    float slopeY(int tx, int ty, float fx) const {
        char c = at(tx, ty);
        float local = fx - tx * T;
        if (c == '/' || c == '>') return ty * T + T - local;
        return ty * T + local;
    }
};

struct Player {
    Body b;
    int facing = 1;
    float hp = 100, maxHp = 100, hpChip = 100;
    float stam = 100, maxStam = 100, stamDelay = 0, stamFlash = 0;
    WType cur = WType::Fists;
    bool have[5] = {true, false, false, false, false};
    int stickDur = 0;
    float torchFuel = 0;
    int keys = 0;
    int atk = 0;               // 0 none, 1 windup, 2 active, 3 recover
    float atkT = 0;
    int atkId = 0;
    WType atkW = WType::Fists;
    float invuln = 0, dodgeT = 0, hurtT = 0, animT = 0, stepT = 0;
    bool blocking = false, climbing = false, wasGround = false;
    float coyote = 0, jumpBuf = 0, dropT = 0;
};

struct Particle {
    float x, y, vx, vy, life, maxLife, size, grav;
    Uint8 r, g, b;
    bool add;
};

// ===========================================================================
//  Level loading
// ===========================================================================
Enemy makeEnemy(char c, float cx, float feet) {
    Enemy e;
    switch (c) {
    case 'p': e.kind = EKind::Prisoner; e.weapon = WType::Stick;   e.maxHp = 34;  e.speed = 58; e.dmg = 7;  e.windup = 0.42f; e.reach = 40; e.sight = 210; break;
    case 'q': e.kind = EKind::Prisoner; e.weapon = WType::Pickaxe; e.maxHp = 44;  e.speed = 46; e.dmg = 15; e.windup = 0.62f; e.reach = 48; e.sight = 200; break;
    case 'g': e.kind = EKind::Guard;    e.weapon = WType::Baton;   e.maxHp = 66;  e.speed = 88; e.dmg = 12; e.windup = 0.32f; e.reach = 44; e.sight = 290; break;
    default:  e.kind = EKind::Captain;  e.weapon = WType::Baton;   e.maxHp = 115; e.speed = 98; e.dmg = 18; e.windup = 0.27f; e.reach = 50; e.sight = 340; e.hasKey = true; break;
    }
    e.hp = e.maxHp;
    e.stickDur = 6 + rand() % 7;
    e.b.w = (e.kind == EKind::Captain) ? 22.f : 20.f;
    e.b.h = (e.kind == EKind::Captain) ? 42.f : 40.f;
    e.b.x = cx - e.b.w * 0.5f;
    e.b.y = feet - e.b.h;
    e.homeX = cx;
    e.facing = (rand() & 1) ? 1 : -1;
    return e;
}

Level loadLevel(const LevelDef& d) {
    Level L;
    L.name = d.name; L.w = d.w; L.h = d.h; L.g = d.rows;
    for (int ty = 0; ty < L.h; ++ty) {
        for (int tx = 0; tx < L.w; ++tx) {
            char c = L.g[ty][tx];
            float cx = tx * T + T * 0.5f, feet = (ty + 1) * T;
            switch (c) {
            case 'P': L.spawnX = cx; L.spawnY = feet; L.g[ty][tx] = '.'; break;
            case 'B': L.hasBack = true; L.backX = cx; L.backY = feet; break;   // kept for drawing
            case 'X': L.hasExit = true; L.exitX = cx; L.exitY = feet; break;   // kept for drawing
            case 'T': L.torches.push_back({cx, ty * T + T * 0.5f, false, false, frand() * 6.28f}); L.g[ty][tx] = '.'; break;
            case 't': L.torches.push_back({cx, ty * T + T * 0.5f, true,  false, frand() * 6.28f}); L.g[ty][tx] = '.'; break;
            case 'p': case 'q': case 'g': case 'c':
                L.enemies.push_back(makeEnemy(c, cx, feet)); L.g[ty][tx] = '.'; break;
            case 'h': {
                Item it; it.kind = IKind::Bread; it.b.w = 14; it.b.h = 10;
                it.b.x = cx - 7; it.b.y = feet - 10; L.items.push_back(it); L.g[ty][tx] = '.'; break; }
            default: break;
            }
        }
    }
    if (!L.hasBack) { L.backX = L.spawnX; L.backY = L.spawnY; }
    if (L.hasBack) { L.spawnX = L.backX + 28; L.spawnY = L.backY; }
    return L;
}

// ===========================================================================
//  Physics
// ===========================================================================
void moveX(const Level& L, Body& b, float dx) {
    b.hitWall = false;
    b.x += dx;
    int x0 = (int)std::floor(b.x / T), x1 = (int)std::floor((b.x + b.w - 0.01f) / T);
    int y0 = (int)std::floor(b.y / T), y1 = (int)std::floor((b.y + b.h - FEET_SKIN - 0.01f) / T);
    for (int ty = y0; ty <= y1; ++ty)
        for (int tx = x0; tx <= x1; ++tx)
            if (L.solid(tx, ty)) {
                if (dx > 0) b.x = std::min(b.x, tx * (float)T - b.w);
                else if (dx < 0) b.x = std::max(b.x, (tx + 1) * (float)T);
                b.vx = 0; b.hitWall = true;
            }
}

void moveY(const Level& L, Body& b, float dy, bool ignoreOneWay) {
    float prevFeet = b.feet(), prevTop = b.y;
    b.y += dy;
    b.ground = false;
    int x0 = (int)std::floor(b.x / T), x1 = (int)std::floor((b.x + b.w - 0.01f) / T);
    if (dy >= 0) {
        float feet = b.feet();
        int rf = (int)std::floor(feet / T);
        for (int c = x0; c <= x1; ++c) {
            bool land = false;
            if (L.solid(c, rf) && !L.solid(c, rf - 1)) {
                if (feet - rf * T <= dy + 12.f) land = true;
            } else if (!ignoreOneWay && L.oneWay(c, rf) && prevFeet <= rf * T + 0.5f && feet >= rf * T) {
                land = true;
            }
            if (land) { b.y = rf * (float)T - b.h; b.vy = 0; b.ground = true; break; }
        }
    } else {
        int rt = (int)std::floor(b.y / T);
        for (int c = x0; c <= x1; ++c)
            if (L.solid(c, rt) && prevTop >= (rt + 1) * T - 0.5f) { b.y = (rt + 1) * (float)T; b.vy = 0; break; }
    }
}

void slopeSnap(const Level& L, Body& b, bool wasGround) {
    if (b.vy < 0) return;
    float fx = b.cx(), fy = b.feet();
    int c = (int)std::floor(fx / T);
    int rBase = (int)std::floor((fy - 0.01f) / T);
    for (int r = rBase; r <= rBase + 1; ++r) {
        if (!L.slope(c, r)) continue;
        float sy = L.slopeY(c, r, fx);
        bool pen = fy > sy;
        bool glue = wasGround && !pen && (sy - fy) <= 12.f;
        if (pen || glue) { b.y = sy - b.h; b.vy = 0; b.ground = true; return; }
    }
}

void physicsStep(const Level& L, Body& b, float dt, bool ignoreOneWay = false, bool gravity = true) {
    bool was = b.ground;
    moveX(L, b, b.vx * dt);
    if (gravity) b.vy = std::min(b.vy + GRAV * dt, MAXFALL);
    moveY(L, b, b.vy * dt, ignoreOneWay);
    slopeSnap(L, b, was);
}

bool floorAhead(const Level& L, const Body& b, int dir) {
    float px = b.cx() + dir * (b.w * 0.5f + 8.f);
    int tx = (int)std::floor(px / T);
    int ty = (int)std::floor((b.feet() + 6.f) / T);
    int tyHere = (int)std::floor((b.feet() - 1.f) / T);
    return L.solid(tx, ty) || L.oneWay(tx, ty) || L.slope(tx, ty) || L.slope(tx, tyHere);
}

bool lineOfSight(const Level& L, float x0, float y0, float x1, float y1) {
    float dx = x1 - x0, dy = y1 - y0;
    int n = (int)(std::sqrt(dx * dx + dy * dy) / 12.f) + 1;
    for (int i = 1; i < n; ++i) {
        float t = (float)i / n;
        if (L.solid((int)std::floor((x0 + dx * t) / T), (int)std::floor((y0 + dy * t) / T))) return false;
    }
    return true;
}

// ===========================================================================
//  5x7 bitmap font
// ===========================================================================
const char* FONT_CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:!/-,'";
const uint8_t FONT[][7] = {
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
    {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},{0x11,0x11,0x11,0x1F,0x11,0x11,0x11},{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},{0x11,0x12,0x14,0x18,0x14,0x12,0x11},{0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},{0x11,0x19,0x15,0x13,0x11,0x11,0x11},{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},{0x1F,0x04,0x04,0x04,0x04,0x04,0x04},{0x11,0x11,0x11,0x11,0x11,0x11,0x0E},
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},{0x11,0x11,0x11,0x15,0x15,0x15,0x0A},{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
    {0x11,0x11,0x11,0x0A,0x04,0x04,0x04},{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},{0x1F,0x01,0x02,0x04,0x08,0x08,0x08},{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C},{0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00},{0x04,0x04,0x04,0x04,0x04,0x00,0x04},
    {0x01,0x01,0x02,0x04,0x08,0x10,0x10},{0x00,0x00,0x00,0x1F,0x00,0x00,0x00},{0x00,0x00,0x00,0x00,0x0C,0x04,0x08},
    {0x0C,0x04,0x08,0x00,0x00,0x00,0x00},
};

// ===========================================================================
//  Game
// ===========================================================================
struct Look { Col skin, shirt, pants, hair, accent; bool helmet, plume, shackles; };

enum class State { Title, Play, Dead, Win };

class Game {
public:
    bool init();
    void run();
    void shutdown();

private:
    SDL_Window* win_ = nullptr;
    SDL_Renderer* ren_ = nullptr;
    SDL_Texture* mask_ = nullptr;
    SDL_Texture* lightTex_ = nullptr;
    Audio audio_;

    std::vector<Level> levels_;
    int cur_ = 0;
    Player p_;
    std::vector<Particle> parts_;
    State state_ = State::Title;

    const Uint8* ks_ = nullptr;
    Uint8 prevKs_[SDL_NUM_SCANCODES] = {};
    Uint32 mouse_ = 0, prevMouse_ = 0;

    float camX_ = 0, shake_ = 0, time_ = 0, deathT_ = 0, playTime_ = 0;
    int ox_ = 0, oy_ = 0;
    std::string msg_;
    float msgT_ = 0;
    int kills_ = 0;

    int pendingLevel_ = -1;
    bool pendingBack_ = false;
    float fade_ = 0;           // 0..1 black overlay
    int fadeDir_ = 0;

    std::string prompt_;
    int promptKind_ = 0, promptIdx_ = 0;   // 1 item, 2 torch, 3 exit, 4 back

    // ---- input helpers ----
    bool down(SDL_Scancode s) const { return ks_[s] != 0; }
    bool pressed(SDL_Scancode s) const { return ks_[s] && !prevKs_[s]; }
    bool mouseDown(int b) const { return (mouse_ & SDL_BUTTON(b)) != 0; }
    bool mousePressed(int b) const { return (mouse_ & SDL_BUTTON(b)) && !(prevMouse_ & SDL_BUTTON(b)); }

    Level& L() { return levels_[cur_]; }

    // ---- logic ----
    void newGame();
    void enterLevel(int idx, bool atExit);
    void say(const std::string& s, float t = 3.f) { msg_ = s; msgT_ = t; }
    float panFor(float wx) const { return clampf((wx - camX_ - VW * 0.5f) / (VW * 0.5f), -1.f, 1.f) * 0.8f; }
    void update(float dt);
    void updatePlayer(float dt);
    void updateEnemy(Enemy& e, float dt);
    void updateItems(float dt);
    void updateParticles(float dt);
    void playerAttackStart();
    void playerAttackHits();
    void hurtPlayer(float dmg, float fromX, float knock);
    void killEnemy(Enemy& e);
    void damageEnemy(Enemy& e, float dmg, float knock, int dir);
    void findInteract();
    void doInteract();
    void spawnItem(IKind k, WType w, int dur, float cx, float feet);
    void burst(float x, float y, int n, Uint8 r, Uint8 g, Uint8 b, float speed, float grav, bool add = false);
    bool equip(WType w);
    void cycleWeapon();

    // ---- drawing ----
    void draw();
    void fillW(float x, float y, float w, float h, Col c);
    void fillS(int x, int y, int w, int h, Col c);
    void lineW(float x0, float y0, float x1, float y1, Col c, int thick = 1);
    void text(const std::string& s, int x, int y, int scale, Col c, bool shadow = true);
    int textW(const std::string& s, int scale) const { return (int)s.size() * 6 * scale - scale; }
    void drawBackground();
    void drawFrames();
    void drawTiles();
    void drawTile(int tx, int ty, char c);
    void drawTorchProp(const WallTorch& t);
    void drawFlame(float x, float y, float s);
    void drawFigure(const Body& b, int facing, const Look& lk, float animT, float moving,
                    int atkPhase, float atkProg, WType w, float flash, bool blocking, bool climbing);
    void drawWeapon(float hx, float hy, float ang, int facing, WType w);
    void drawItems();
    void drawEnemies();
    void drawPlayer();
    void drawParticles();
    void buildMask();
    void drawLighting();
    void drawHUD();
    void drawTitle();
    void makeLightTexture();
};

// ---------------------------------------------------------------------------
bool Game::init() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }
    win_ = SDL_CreateWindow("THE DEEP PIT", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                            1280, 725, SDL_WINDOW_RESIZABLE);
    if (!win_) return false;
    ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);
    if (!ren_) ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_SOFTWARE);
    if (!ren_) return false;
    SDL_RenderSetLogicalSize(ren_, VW, VH);
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);

    mask_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, VW, VH);
    makeLightTexture();

    if (!audio_.init()) std::fprintf(stderr, "Audio unavailable: %s\n", SDL_GetError());

    for (auto& d : levelgen::all()) levels_.push_back(loadLevel(d));
    ks_ = SDL_GetKeyboardState(nullptr);
    std::srand(1337);
    return true;
}

void Game::shutdown() {
    audio_.shutdown();
    if (lightTex_) SDL_DestroyTexture(lightTex_);
    if (mask_) SDL_DestroyTexture(mask_);
    if (ren_) SDL_DestroyRenderer(ren_);
    if (win_) SDL_DestroyWindow(win_);
    SDL_Quit();
}

void Game::makeLightTexture() {
    const int S = 256;
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, S, S, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!s) return;
    Uint32* px = (Uint32*)s->pixels;
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            float dx = (x + 0.5f - S / 2) / (S / 2), dy = (y + 0.5f - S / 2) / (S / 2);
            float d = std::sqrt(dx * dx + dy * dy);
            float a = clampf(1.f - d, 0.f, 1.f);
            a = std::pow(a, 1.35f);
            px[y * (s->pitch / 4) + x] = ((Uint32)(a * 255) << 24) | 0x00FFFFFFu;
        }
    lightTex_ = SDL_CreateTextureFromSurface(ren_, s);
    SDL_FreeSurface(s);
}

void Game::newGame() {
    levels_.clear();
    for (auto& d : levelgen::all()) levels_.push_back(loadLevel(d));
    p_ = Player();
    parts_.clear();
    kills_ = 0; playTime_ = 0;
    cur_ = 0;
    enterLevel(0, false);
    state_ = State::Play;
    say("FIND THE CAPTAIN'S KEY. CLIMB OUT.", 5.f);
}

void Game::enterLevel(int idx, bool atExit) {
    cur_ = idx;
    Level& lv = L();
    float cx, feet;
    if (atExit && lv.hasExit) { cx = lv.exitX - 26; feet = lv.exitY; }
    else { cx = lv.spawnX; feet = lv.spawnY; }
    p_.b.x = cx - p_.b.w * 0.5f;
    p_.b.y = feet - p_.b.h;
    p_.b.vx = p_.b.vy = 0;
    p_.climbing = false;
    p_.atk = 0;
    camX_ = clampf(cx - VW * 0.5f, 0.f, (float)(lv.w * T - VW));
    audio_.setDepth(idx);
}

// ---------------------------------------------------------------------------
//  Items / weapons
// ---------------------------------------------------------------------------
void Game::spawnItem(IKind k, WType w, int dur, float cx, float feet) {
    Item it; it.kind = k; it.w = w; it.dur = dur;
    it.b.w = 22; it.b.h = 12;
    it.b.x = cx - 11; it.b.y = feet - 40;
    it.b.vy = -180; it.b.vx = (frand() - 0.5f) * 120.f;
    L().items.push_back(it);
}

bool Game::equip(WType w) {
    if (!p_.have[(int)w]) return false;
    p_.cur = w;
    return true;
}

void Game::cycleWeapon() {
    for (int i = 1; i <= 5; ++i) {
        int n = ((int)p_.cur + i) % 5;
        if (p_.have[n]) { p_.cur = (WType)n; return; }
    }
}

void Game::burst(float x, float y, int n, Uint8 r, Uint8 g, Uint8 b, float speed, float grav, bool add) {
    for (int i = 0; i < n; ++i) {
        float a = frand() * 6.283f, s = speed * (0.3f + frand() * 0.7f);
        Particle pt{x, y, std::cos(a) * s, std::sin(a) * s - speed * 0.3f, 0.4f + frand() * 0.4f, 0.8f,
                    1.5f + frand() * 2.5f, grav, r, g, b, add};
        pt.maxLife = pt.life;
        parts_.push_back(pt);
    }
    if (parts_.size() > 600) parts_.erase(parts_.begin(), parts_.begin() + 100);
}

// ---------------------------------------------------------------------------
//  Combat
// ---------------------------------------------------------------------------
void Game::hurtPlayer(float dmg, float fromX, float knock) {
    if (p_.invuln > 0 || p_.hp <= 0) return;
    int dir = (p_.b.cx() < fromX) ? -1 : 1;
    bool facingAttacker = (p_.facing == -dir);
    if (p_.blocking && facingAttacker && p_.stam > 4.f) {
        dmg *= 0.2f;
        p_.stam = std::max(0.f, p_.stam - 14.f);
        p_.stamDelay = 0.8f;
        knock *= 0.35f;
        audio_.play(Sfx::Block, panFor(p_.b.cx()));
        burst(p_.b.cx() + p_.facing * 14, p_.b.y + 18, 8, 255, 220, 120, 220, 600, true);
    } else {
        audio_.play(Sfx::Hurt, panFor(p_.b.cx()));
        burst(p_.b.cx(), p_.b.y + 16, 10, 170, 20, 20, 200, 700);
        p_.atk = 0;
        p_.hurtT = 0.25f;
    }
    p_.hp -= dmg;
    p_.invuln = 0.55f;
    p_.b.vx = dir * knock;
    p_.b.vy = -160.f;
    p_.climbing = false;
    shake_ = std::max(shake_, 6.f);
    if (p_.hp <= 0) {
        p_.hp = 0;
        state_ = State::Dead;
        deathT_ = 0;
        audio_.play(Sfx::Death, panFor(p_.b.cx()));
    }
}

void Game::killEnemy(Enemy& e) {
    e.dead = true; e.hp = 0; e.deadT = 0;
    ++kills_;
    audio_.play(Sfx::Death, panFor(e.b.cx()), 0.6f);
    burst(e.b.cx(), e.b.y + 20, 18, 150, 20, 20, 240, 700);
    if (e.kind == EKind::Prisoner) {
        if (e.weapon == WType::Pickaxe) spawnItem(IKind::Weapon, WType::Pickaxe, 0, e.b.cx(), e.b.feet());
        else spawnItem(IKind::Weapon, WType::Stick, e.stickDur, e.b.cx(), e.b.feet());
    } else {
        spawnItem(IKind::Weapon, WType::Baton, 0, e.b.cx(), e.b.feet());
        if (e.hasKey) { spawnItem(IKind::Key, WType::Fists, 0, e.b.cx() + 10, e.b.feet()); say("THE CAPTAIN DROPPED A KEY!"); }
    }
}

void Game::damageEnemy(Enemy& e, float dmg, float knock, int dir) {
    if (e.dead) return;
    e.hp -= dmg;
    e.flash = 0.14f;
    e.b.vx = dir * knock;
    e.b.vy = -110.f;
    if (e.st != EState::Stagger) { e.st = EState::Stagger; }
    e.stT = (knock > 300.f) ? 0.45f : 0.25f;
    e.lostT = 0;
    burst(e.b.cx(), e.b.y + 16, 8, 160, 25, 25, 200, 700);
    audio_.play(Sfx::Hit, panFor(e.b.cx()));
    shake_ = std::max(shake_, 3.f + dmg * 0.1f);
    if (e.hp <= 0) killEnemy(e);
}

void Game::playerAttackStart() {
    const WDef& d = WD[(int)p_.cur];
    if (p_.stam < d.stam) { p_.stamFlash = 0.35f; return; }
    p_.stam -= d.stam;
    p_.stamDelay = 0.75f;
    p_.atk = 1;
    p_.atkT = d.windup;
    p_.atkW = p_.cur;
    ++p_.atkId;
}

void Game::playerAttackHits() {
    const WDef& d = WD[(int)p_.atkW];
    float x0 = p_.facing > 0 ? p_.b.cx() - 4 : p_.b.cx() - d.reach - 4;
    float x1 = x0 + d.reach + 8;
    float y0 = p_.b.y - 4, y1 = p_.b.y + p_.b.h;
    for (Enemy& e : L().enemies) {
        if (e.dead || e.lastHitId == p_.atkId) continue;
        if (e.b.x + e.b.w < x0 || e.b.x > x1 || e.b.y + e.b.h < y0 || e.b.y > y1) continue;
        e.lastHitId = p_.atkId;
        float dmg = d.dmg * (0.9f + frand() * 0.2f);
        damageEnemy(e, dmg, d.knock, p_.facing);
        if (p_.atkW == WType::Torch) { e.burn = 3.5f; burst(e.b.cx(), e.b.y + 10, 8, 255, 140, 30, 160, -200, true); }
        if (p_.atkW == WType::Stick && --p_.stickDur <= 0) {
            p_.have[(int)WType::Stick] = false;
            p_.cur = WType::Fists;
            say("YOUR STICK SNAPPED!");
            burst(p_.b.cx() + p_.facing * 20, p_.b.y + 14, 10, 150, 110, 60, 200, 700);
        }
    }
}

// ---------------------------------------------------------------------------
//  Player
// ---------------------------------------------------------------------------
void Game::updatePlayer(float dt) {
    Level& lv = L();
    Body& b = p_.b;
    const float walk = 175.f;

    bool left = down(SDL_SCANCODE_A) || down(SDL_SCANCODE_LEFT);
    bool right = down(SDL_SCANCODE_D) || down(SDL_SCANCODE_RIGHT);
    bool up = down(SDL_SCANCODE_W) || down(SDL_SCANCODE_UP);
    bool dn = down(SDL_SCANCODE_S) || down(SDL_SCANCODE_DOWN);
    bool jumpPress = pressed(SDL_SCANCODE_SPACE);
    bool jumpHeld = down(SDL_SCANCODE_SPACE);
    bool atkPress = pressed(SDL_SCANCODE_J) || pressed(SDL_SCANCODE_Z) || mousePressed(1);
    bool dodgePress = pressed(SDL_SCANCODE_L) || pressed(SDL_SCANCODE_X) || pressed(SDL_SCANCODE_LSHIFT);
    bool blockHeld = down(SDL_SCANCODE_K) || down(SDL_SCANCODE_C) || mouseDown(3);

    p_.invuln = std::max(0.f, p_.invuln - dt);
    p_.hurtT = std::max(0.f, p_.hurtT - dt);
    p_.stamFlash = std::max(0.f, p_.stamFlash - dt);
    p_.coyote = b.ground ? 0.1f : std::max(0.f, p_.coyote - dt);
    p_.jumpBuf = jumpPress ? 0.12f : std::max(0.f, p_.jumpBuf - dt);
    p_.dropT = std::max(0.f, p_.dropT - dt);

    // stamina
    p_.stamDelay = std::max(0.f, p_.stamDelay - dt);
    if (p_.stamDelay <= 0 && p_.dodgeT <= 0) {
        float rate = p_.blocking ? 12.f : 32.f;
        p_.stam = std::min(p_.maxStam, p_.stam + rate * dt);
    }
    p_.hpChip = std::max(p_.hp, p_.hpChip - 28.f * dt);

    // weapon switching
    if (pressed(SDL_SCANCODE_Q)) cycleWeapon();
    for (int i = 0; i < 5; ++i)
        if (pressed((SDL_Scancode)(SDL_SCANCODE_1 + i)) && p_.atk == 0) equip((WType)i);

    // torch burns down while held
    if (p_.cur == WType::Torch) {
        p_.torchFuel -= dt;
        if (p_.torchFuel <= 0) { p_.have[(int)WType::Torch] = false; p_.cur = WType::Fists; say("YOUR TORCH BURNED OUT."); }
    }

    bool busy = (p_.atk != 0) || p_.dodgeT > 0 || p_.hurtT > 0;
    p_.blocking = blockHeld && !busy && b.ground && p_.stam > 2.f;

    // ---- ladder logic ------------------------------------------------------
    int cxT = (int)std::floor(b.cx() / T);
    bool ladderBody = lv.ladder(cxT, (int)std::floor((b.y + b.h * 0.5f) / T)) ||
                      lv.ladder(cxT, (int)std::floor((b.feet() - 2.f) / T));
    bool ladderBelow = lv.ladder(cxT, (int)std::floor((b.feet() + 3.f) / T));
    if (!p_.climbing && !busy) {
        if ((up && ladderBody) || (dn && ladderBelow && b.ground)) {
            p_.climbing = true;
            b.vx = b.vy = 0;
            b.x = cxT * (float)T + T * 0.5f - b.w * 0.5f;
            if (!ladderBody) b.y += 6.f;
        }
    }
    if (p_.climbing) {
        b.vx = 0;
        float vy = 0;
        if (up) vy = -150.f;
        if (dn) vy = 150.f;
        b.vy = vy;
        b.y += vy * dt;
        b.ground = false;
        int topRow = (int)std::floor((b.feet() - 1.f) / T);
        if (vy < 0 && lv.ladder(cxT, topRow) && lv.at(cxT, topRow - 1) != 'H' && b.feet() <= topRow * T + 8.f) {
            b.y = topRow * (float)T - b.h;      // step off the top
            p_.climbing = false; b.ground = true; b.vy = 0;
        } else if (vy > 0) {
            int under = (int)std::floor((b.feet() + 1.f) / T);
            if (lv.solid(cxT, under) && !lv.ladder(cxT, under)) { b.y = under * (float)T - b.h; p_.climbing = false; b.ground = true; }
        }
        bool still = lv.ladder(cxT, (int)std::floor((b.y + b.h * 0.5f) / T)) ||
                     lv.ladder(cxT, (int)std::floor((b.feet() - 2.f) / T));
        if (!still) p_.climbing = false;
        if (jumpPress) { p_.climbing = false; b.vy = -380.f; b.vx = (right - left) * 160.f; }
        if (p_.climbing) {
            if (left) p_.facing = -1;
            if (right) p_.facing = 1;
            p_.animT += dt * (vy != 0 ? 1.f : 0.f);
            p_.wasGround = false;
            if (vy != 0 && (int)(p_.animT * 6) != (int)((p_.animT - dt) * 6)) audio_.play(Sfx::Step, panFor(b.cx()), 0.5f);
            return;
        }
    }

    // ---- horizontal movement ---------------------------------------------
    float speedMul = 1.f;
    if (p_.atk) speedMul = 0.35f;
    if (p_.blocking) speedMul = 0.4f;
    float target = 0;
    if (!busy || (p_.atk && p_.dodgeT <= 0 && p_.hurtT <= 0)) {
        if (left) target -= walk * speedMul;
        if (right) target += walk * speedMul;
        if (p_.atk == 0 && (left || right)) p_.facing = right ? 1 : -1;
        if (p_.blocking && (left || right)) p_.facing = right ? 1 : -1;
    }
    if (p_.dodgeT > 0) {
        p_.dodgeT -= dt;
        b.vx = p_.facing * 360.f;
        p_.invuln = std::max(p_.invuln, 0.05f);
    } else if (p_.hurtT <= 0) {
        float accel = b.ground ? 2200.f : 1300.f;
        if (target == 0 && b.ground) accel = 2600.f;
        if (b.vx < target) b.vx = std::min(target, b.vx + accel * dt);
        else if (b.vx > target) b.vx = std::max(target, b.vx - accel * dt);
    } else {
        b.vx *= (1.f - std::min(1.f, 6.f * dt));
    }

    // ---- dodge ------------------------------------------------------------
    if (dodgePress && p_.dodgeT <= 0 && p_.atk == 0 && p_.hurtT <= 0 && b.ground) {
        if (p_.stam >= 22.f) {
            p_.stam -= 22.f; p_.stamDelay = 0.7f;
            p_.dodgeT = 0.26f;
            if (left) p_.facing = -1;
            if (right) p_.facing = 1;
            audio_.play(Sfx::Dodge, panFor(b.cx()));
            burst(b.cx(), b.feet() - 3, 6, 120, 90, 60, 90, 300);
        } else p_.stamFlash = 0.35f;
    }

    // ---- jumping ----------------------------------------------------------
    bool dropping = dn && b.ground && p_.jumpBuf > 0 && lv.oneWay((int)std::floor(b.cx() / T), (int)std::floor((b.feet() + 2.f) / T));
    if (dropping) { p_.dropT = 0.25f; p_.jumpBuf = 0; b.y += 3.f; b.ground = false; }
    else if (p_.jumpBuf > 0 && p_.coyote > 0 && p_.atk == 0 && p_.dodgeT <= 0 && p_.hurtT <= 0) {
        b.vy = -600.f; b.ground = false; p_.coyote = 0; p_.jumpBuf = 0;
        burst(b.cx(), b.feet() - 2, 4, 120, 90, 60, 80, 300);
    }
    if (!jumpHeld && b.vy < -230.f) b.vy = -230.f;       // variable jump height

    // ---- attack state machine ---------------------------------------------
    if (atkPress && p_.atk == 0 && p_.dodgeT <= 0 && p_.hurtT <= 0 && !p_.blocking) {
        playerAttackStart();
        if (p_.atk) audio_.play(Sfx::Swing, panFor(b.cx()));
    }
    if (p_.atk) {
        const WDef& d = WD[(int)p_.atkW];
        p_.atkT -= dt;
        if (p_.atk == 2) playerAttackHits();
        if (p_.atkT <= 0) {
            if (p_.atk == 1)      { p_.atk = 2; p_.atkT = d.active; }
            else if (p_.atk == 2) { p_.atk = 3; p_.atkT = d.recover; }
            else                  { p_.atk = 0; }
        }
    }

    // ---- physics ----------------------------------------------------------
    bool wasGround = b.ground;
    physicsStep(lv, b, dt, p_.dropT > 0);
    if (b.ground && !wasGround && p_.wasGround == false && b.vy == 0) audio_.play(Sfx::Land, panFor(b.cx()), 0.6f);
    p_.wasGround = b.ground;

    // footsteps + animation
    if (b.ground && std::fabs(b.vx) > 40.f) {
        p_.animT += dt * std::fabs(b.vx) / 175.f;
        p_.stepT -= dt;
        if (p_.stepT <= 0) { audio_.play(Sfx::Step, panFor(b.cx())); p_.stepT = 0.30f; }
    } else if (b.ground) p_.animT = 0;

    // fall into the pit / bounds
    if (b.y > lv.h * T + 200) hurtPlayer(9999, b.cx(), 0);
}

// ---------------------------------------------------------------------------
//  Enemies
// ---------------------------------------------------------------------------
void Game::updateEnemy(Enemy& e, float dt) {
    Level& lv = L();
    if (e.dead) {
        e.deadT += dt;
        e.b.vx *= std::max(0.f, 1.f - 8.f * dt);
        physicsStep(lv, e.b, dt);
        return;
    }
    e.cooldown = std::max(0.f, e.cooldown - dt);
    e.flash = std::max(0.f, e.flash - dt);
    e.stT -= dt;
    if (e.burn > 0) {
        e.burn -= dt;
        e.hp -= 5.f * dt;
        if (frand() < 0.4f) burst(e.b.cx(), e.b.y + 6, 1, 255, 150, 40, 60, -120, true);
        if (e.hp <= 0) { killEnemy(e); return; }
    }

    const Body& pb = p_.b;
    float dx = pb.cx() - e.b.cx();
    float dy = pb.feet() - e.b.feet();
    bool playerAlive = (state_ == State::Play) && p_.hp > 0;
    bool sees = playerAlive && std::fabs(dx) < e.sight && std::fabs(dy) < 70.f &&
                lineOfSight(lv, e.b.cx(), e.b.y + 10, pb.cx(), pb.y + 10);
    int toward = dx >= 0 ? 1 : -1;
    float target = 0;

    switch (e.st) {
    case EState::Patrol: {
        if (e.turnT > 0) { e.turnT -= dt; break; }
        float spd = e.speed * 0.45f;
        if (e.b.hitWall || !floorAhead(lv, e.b, e.facing) || std::fabs(e.b.cx() - e.homeX) > 120.f) {
            if (std::fabs(e.b.cx() - e.homeX) > 120.f && (e.b.cx() - e.homeX) * e.facing < 0) { /* already heading home */ }
            else { e.facing = -e.facing; e.turnT = 0.5f + frand() * 0.8f; e.b.hitWall = false; break; }
        }
        target = e.facing * spd;
        if (sees) { e.st = EState::Chase; e.lostT = 0; }
        break; }
    case EState::Chase: {
        e.facing = toward;
        float gap = e.reach * 0.8f;
        if (std::fabs(dx) > gap && floorAhead(lv, e.b, toward)) target = toward * e.speed;
        if (sees) e.lostT = 0; else e.lostT += dt;
        if (e.lostT > 2.5f) { e.st = EState::Patrol; e.homeX = e.b.cx(); break; }
        if (std::fabs(dx) < e.reach * 0.95f && std::fabs(dy) < 46.f && e.cooldown <= 0 && playerAlive) {
            e.st = EState::Windup; e.stT = e.windup; e.struck = false;
        }
        break; }
    case EState::Windup:
        if (e.stT <= 0) { e.st = EState::Strike; e.stT = 0.12f; e.struck = false; audio_.play(Sfx::Swing, panFor(e.b.cx()), 0.7f); }
        break;
    case EState::Strike: {
        target = e.facing * 90.f;
        if (!e.struck && playerAlive) {
            float reach = e.reach + 12.f;
            if (std::fabs(dx) <= reach && dx * e.facing > -6.f && std::fabs(dy) < 56.f) {
                e.struck = true;
                hurtPlayer(e.dmg, e.b.cx(), 250.f + e.dmg * 6.f);
            }
        }
        if (e.stT <= 0) { e.st = EState::Recover; e.stT = 0.35f; e.cooldown = 0.55f + frand() * 0.4f; }
        break; }
    case EState::Recover:
        if (e.stT <= 0) e.st = EState::Chase;
        break;
    case EState::Stagger:
        if (e.stT <= 0) { e.st = EState::Chase; e.lostT = 0; }
        break;
    }

    if (e.st == EState::Stagger) e.b.vx *= std::max(0.f, 1.f - 5.f * dt);
    else if (e.st == EState::Strike) e.b.vx = target;
    else {
        float acc = 1800.f * dt;
        if (e.b.vx < target) e.b.vx = std::min(target, e.b.vx + acc);
        else if (e.b.vx > target) e.b.vx = std::max(target, e.b.vx - acc);
    }
    physicsStep(lv, e.b, dt);
    if (std::fabs(e.b.vx) > 5.f) e.animT += dt * std::fabs(e.b.vx) / 60.f;
}

// ---------------------------------------------------------------------------
//  Items, interaction, particles
// ---------------------------------------------------------------------------
void Game::updateItems(float dt) {
    Level& lv = L();
    (void)dt;
    for (Item& it : lv.items) {
        if (it.taken) continue;
        it.b.vx *= std::max(0.f, 1.f - 5.f * dt);
        physicsStep(lv, it.b, dt);
        // auto pickups
        float px0 = p_.b.x - 4, px1 = p_.b.x + p_.b.w + 4, py0 = p_.b.y, py1 = p_.b.feet();
        bool touch = !(it.b.x + it.b.w < px0 || it.b.x > px1 || it.b.y + it.b.h < py0 || it.b.y > py1);
        if (!touch) continue;
        if (it.kind == IKind::Key) {
            it.taken = true; ++p_.keys; audio_.play(Sfx::Pickup, panFor(it.b.x));
            say("YOU TOOK THE GATE KEY.");
        } else if (it.kind == IKind::Bread && p_.hp < p_.maxHp) {
            it.taken = true; p_.hp = std::min(p_.maxHp, p_.hp + 35.f);
            audio_.play(Sfx::Pickup, panFor(it.b.x), 0.8f);
            say("STALE BREAD. IT HELPS.", 2.f);
        }
    }
    // gate: walk into it with a key
    if (p_.keys > 0) {
        int x0 = (int)std::floor((p_.b.x - 6) / T), x1 = (int)std::floor((p_.b.x + p_.b.w + 6) / T);
        int y0 = (int)std::floor(p_.b.y / T), y1 = (int)std::floor((p_.b.feet() - 1) / T);
        bool near = false;
        for (int ty = y0; ty <= y1; ++ty) for (int tx = x0; tx <= x1; ++tx) if (lv.at(tx, ty) == 'G') near = true;
        if (near) {
            for (auto& row : lv.g) for (char& ch : row) if (ch == 'G') ch = '.';
            lv.gateOpen = true; --p_.keys;
            audio_.play(Sfx::Gate, panFor(p_.b.cx()));
            shake_ = 8.f;
            say("THE GATE SWINGS OPEN.");
        }
    }
}

void Game::findInteract() {
    Level& lv = L();
    prompt_.clear(); promptKind_ = 0;
    float px = p_.b.cx(), py = p_.b.y + p_.b.h * 0.5f;
    float best = 1e9f;
    for (size_t i = 0; i < lv.items.size(); ++i) {
        Item& it = lv.items[i];
        if (it.taken || it.kind != IKind::Weapon) continue;
        float d = std::hypot(it.b.x + it.b.w * 0.5f - px, it.b.y + it.b.h * 0.5f - py);
        bool allowed = !p_.have[(int)it.w] || it.w == WType::Stick;
        if (d < 46.f && d < best) {
            best = d; promptKind_ = 1; promptIdx_ = (int)i;
            prompt_ = allowed ? std::string("E - TAKE ") + WD[(int)it.w].name : std::string("YOU ALREADY CARRY A ") + WD[(int)it.w].name;
            if (!allowed) promptKind_ = 0;
        }
    }
    for (size_t i = 0; i < lv.torches.size(); ++i) {
        WallTorch& t = lv.torches[i];
        if (!t.pickable || t.taken) continue;
        float d = std::hypot(t.x - px, t.y - py);
        if (d < 48.f && d < best) { best = d; promptKind_ = 2; promptIdx_ = (int)i; prompt_ = "E - TAKE THE TORCH"; }
    }
    if (best > 1e8f) {
        if (lv.hasExit && std::fabs(lv.exitX - px) < 34.f && std::fabs(lv.exitY - p_.b.feet()) < 30.f) {
            promptKind_ = 3; prompt_ = (cur_ == (int)levels_.size() - 1) ? "E - CLIMB TO THE SURFACE" : "E - GO UP";
        } else if (lv.hasBack && std::fabs(lv.backX - px) < 34.f && std::fabs(lv.backY - p_.b.feet()) < 30.f) {
            promptKind_ = 4; prompt_ = "E - GO BACK DOWN";
        }
    }
}

void Game::doInteract() {
    Level& lv = L();
    switch (promptKind_) {
    case 1: {
        Item& it = lv.items[promptIdx_];
        if (it.kind != IKind::Weapon || it.taken) break;
        it.taken = true;
        p_.have[(int)it.w] = true;
        if (it.w == WType::Stick) p_.stickDur = std::min(24, p_.stickDur + std::max(4, it.dur));
        p_.cur = it.w;
        audio_.play(Sfx::Pickup, panFor(p_.b.cx()));
        say(std::string("YOU TOOK A ") + WD[(int)it.w].name + ".", 2.f);
        break; }
    case 2: {
        WallTorch& t = lv.torches[promptIdx_];
        t.taken = true;
        p_.have[(int)WType::Torch] = true;
        p_.torchFuel = 90.f;
        p_.cur = WType::Torch;
        audio_.play(Sfx::Torch, panFor(p_.b.cx()));
        say("YOU PULLED A TORCH FROM THE WALL.", 2.5f);
        break; }
    case 3:
        pendingLevel_ = cur_ + 1; pendingBack_ = false; fadeDir_ = 1;
        audio_.play(Sfx::Door, panFor(p_.b.cx()));
        break;
    case 4:
        pendingLevel_ = cur_ - 1; pendingBack_ = true; fadeDir_ = 1;
        audio_.play(Sfx::Door, panFor(p_.b.cx()));
        break;
    default: break;
    }
}

void Game::updateParticles(float dt) {
    for (Particle& p : parts_) {
        p.life -= dt;
        p.vy += p.grav * dt;
        p.x += p.vx * dt; p.y += p.vy * dt;
    }
    parts_.erase(std::remove_if(parts_.begin(), parts_.end(), [](const Particle& p) { return p.life <= 0; }), parts_.end());
}

// ---------------------------------------------------------------------------
void Game::update(float dt) {
    time_ += dt;
    msgT_ = std::max(0.f, msgT_ - dt);
    shake_ = std::max(0.f, shake_ - 30.f * dt);

    if (state_ == State::Title) {
        if (pressed(SDL_SCANCODE_RETURN) || pressed(SDL_SCANCODE_SPACE)) newGame();
        return;
    }

    // fade / level transition
    if (fadeDir_ != 0) {
        fade_ += fadeDir_ * dt * 4.f;
        if (fadeDir_ > 0 && fade_ >= 1.f) {
            fade_ = 1.f; fadeDir_ = -1;
            if (pendingLevel_ >= (int)levels_.size()) { state_ = State::Win; }
            else if (pendingLevel_ >= 0) { enterLevel(pendingLevel_, pendingBack_); say(L().name, 3.f); }
            pendingLevel_ = -1;
        } else if (fadeDir_ < 0 && fade_ <= 0.f) { fade_ = 0.f; fadeDir_ = 0; }
    }

    if (state_ == State::Win) {
        if (pressed(SDL_SCANCODE_RETURN) || pressed(SDL_SCANCODE_R)) { state_ = State::Title; }
        return;
    }

    if (state_ == State::Play) {
        playTime_ += dt;
        if (fadeDir_ <= 0) {
            findInteract();
            if (pressed(SDL_SCANCODE_E) && promptKind_) doInteract();
            updatePlayer(dt);
        }
    } else if (state_ == State::Dead) {
        deathT_ += dt;
        p_.b.vx *= 0.9f;
        physicsStep(L(), p_.b, dt);
        if (pressed(SDL_SCANCODE_R) || pressed(SDL_SCANCODE_RETURN)) {
            p_.hp = p_.hpChip = p_.maxHp; p_.stam = p_.maxStam; p_.atk = 0; p_.invuln = 1.f;
            enterLevel(cur_, false);
            state_ = State::Play;
            for (Enemy& e : L().enemies) if (!e.dead) { e.st = EState::Patrol; e.hp = e.maxHp; }
        }
    }

    int hunters = 0;
    for (Enemy& e : L().enemies) {
        updateEnemy(e, dt);
        if (!e.dead && (e.st == EState::Chase || e.st == EState::Windup || e.st == EState::Strike)) ++hunters;
    }
    audio_.setTension(state_ == State::Play ? std::min(1.f, hunters * 0.4f) : 0.f);
    updateItems(dt);
    updateParticles(dt);

    // torch embers
    for (WallTorch& t : L().torches)
        if (!t.taken && frand() < 0.08f) {
            Particle pt{t.x + (frand() - 0.5f) * 6, t.y - 12, (frand() - 0.5f) * 14, -30 - frand() * 25, 1.f, 1.f, 1.5f, -4.f, 255, 160, 50, true};
            pt.maxLife = pt.life = 0.8f + frand() * 0.8f;
            parts_.push_back(pt);
        }

    // camera
    Level& lv = L();
    float want = clampf(p_.b.cx() + p_.facing * 40.f - VW * 0.5f, 0.f, (float)(lv.w * T - VW));
    camX_ += (want - camX_) * std::min(1.f, dt * 6.f);
    if (pressed(SDL_SCANCODE_M)) audio_.setMuted(!audio_.muted());
}

// ===========================================================================
//  Drawing helpers
// ===========================================================================
void Game::fillW(float x, float y, float w, float h, Col c) {
    SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, c.a);
    SDL_Rect r{(int)std::lround(x) - ox_, (int)std::lround(y) - oy_, std::max(1, (int)std::lround(w)), std::max(1, (int)std::lround(h))};
    SDL_RenderFillRect(ren_, &r);
}
void Game::fillS(int x, int y, int w, int h, Col c) {
    SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, c.a);
    SDL_Rect r{x, y, w, h};
    SDL_RenderFillRect(ren_, &r);
}
void Game::lineW(float x0, float y0, float x1, float y1, Col c, int thick) {
    SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, c.a);
    float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
    float nx = len > 0 ? -dy / len : 0, ny = len > 0 ? dx / len : 0;
    for (int i = 0; i < thick; ++i) {
        float o = i - (thick - 1) * 0.5f;
        SDL_RenderDrawLine(ren_, (int)std::lround(x0 + nx * o) - ox_, (int)std::lround(y0 + ny * o) - oy_,
                                 (int)std::lround(x1 + nx * o) - ox_, (int)std::lround(y1 + ny * o) - oy_);
    }
}
void Game::text(const std::string& s, int x, int y, int scale, Col c, bool shadow) {
    for (int pass = shadow ? 0 : 1; pass < 2; ++pass) {
        int cx = x;
        Col col = pass == 0 ? Col{0, 0, 0, 200} : c;
        int off = pass == 0 ? scale : 0;
        for (char ch : s) {
            char u = (char)std::toupper((unsigned char)ch);
            const char* f = std::strchr(FONT_CHARS, u);
            if (f && u != 0) {
                int idx = (int)(f - FONT_CHARS);
                for (int row = 0; row < 7; ++row)
                    for (int col2 = 0; col2 < 5; ++col2)
                        if (FONT[idx][row] & (1 << (4 - col2)))
                            fillS(cx + col2 * scale + off, y + row * scale + off, scale, scale, col);
            }
            cx += 6 * scale;
        }
    }
}

// ===========================================================================
//  World drawing
// ===========================================================================
void Game::drawBackground() {
    Level& lv = L();
    // deep dirt colour, with speckled "back wall" per tile
    fillS(0, 0, VW, VH, {38, 26, 18});
    int t0 = std::max(0, ox_ / T), t1 = std::min(lv.w - 1, (ox_ + VW) / T);
    for (int ty = 0; ty < lv.h; ++ty)
        for (int tx = t0; tx <= t1; ++tx) {
            uint32_t h = hash2(tx, ty, 7);
            int v = (int)(h & 15);
            fillW(tx * T, ty * T, T, T, {(Uint8)(48 + v), (Uint8)(33 + v / 2), (Uint8)(22 + v / 3)});
            for (int k = 0; k < 4; ++k) {
                uint32_t hh = hash2(tx, ty, 11 + k);
                int px = hh & 31, py = (hh >> 5) & 31, sz = 2 + ((hh >> 10) & 3);
                bool dark = (hh >> 13) & 1;
                fillW(tx * T + px, ty * T + py, sz, sz, dark ? Col{34, 23, 15} : Col{66, 48, 33});
            }
        }
}

void Game::drawFrames() {
    Level& lv = L();
    // wooden mine supports every 9 tiles: two posts, a cross beam, and corner braces
    const Col beam{98, 63, 31}, beamHi{128, 88, 46}, beamLo{66, 41, 20};
    float floorY = (lv.h - 2) * T;
    for (int f = 6; f < lv.w - 4; f += 9) {
        float xl = f * T, xr = (f + 3) * T;
        for (float x : {xl, xr}) {
            fillW(x, T, 14, floorY - T, beam);
            fillW(x, T, 3, floorY - T, beamHi);
            fillW(x + 11, T, 3, floorY - T, beamLo);
            for (int k = 0; k < (int)((floorY - T) / 48); ++k) fillW(x + 2, T + 30 + k * 48, 10, 2, beamLo);
        }
        fillW(xl - 10, T, xr - xl + 34, 18, beam);
        fillW(xl - 10, T, xr - xl + 34, 3, beamHi);
        fillW(xl - 10, T + 15, xr - xl + 34, 3, beamLo);
        lineW(xl + 14, T + 18, xl + 14 + 34, T + 18 + 34, beamLo, 6);
        lineW(xr, T + 18, xr - 34, T + 18 + 34, beamLo, 6);
    }
}

void Game::drawTile(int tx, int ty, char c) {
    Level& lv = L();
    float x = (float)tx * T, y = (float)ty * T;
    uint32_t h = hash2(tx, ty);
    switch (c) {
    case '#': {
        int v = (int)(h & 15);
        fillW(x, y, T, T, {(Uint8)(104 + v), (Uint8)(72 + v / 2), (Uint8)(46 + v / 3)});
        for (int k = 0; k < 6; ++k) {
            uint32_t hh = hash2(tx, ty, 3 + k);
            int px = hh & 31, py = (hh >> 5) & 31, sz = 2 + ((hh >> 10) & 4);
            Col cc = ((hh >> 14) & 1) ? Col{84, 57, 36} : Col{128, 92, 60};
            fillW(x + std::min(px, T - sz), y + std::min(py, T - sz), sz, sz, cc);
        }
        if (!lv.solid(tx, ty - 1)) { fillW(x, y, T, 4, {138, 100, 62}); fillW(x, y + 4, T, 2, {88, 60, 38}); }
        if (!lv.solid(tx - 1, ty) && !lv.slope(tx - 1, ty)) fillW(x, y, 3, T, {70, 47, 30});
        if (!lv.solid(tx + 1, ty) && !lv.slope(tx + 1, ty)) fillW(x + T - 3, y, 3, T, {70, 47, 30});
        if (!lv.solid(tx, ty + 1)) fillW(x, y + T - 4, T, 4, {62, 40, 26});
        break; }
    case '=': {
        fillW(x, y, T, 9, {150, 104, 54});
        fillW(x, y, T, 2, {182, 134, 76});
        fillW(x, y + 7, T, 2, {92, 60, 30});
        fillW(x + 3, y + 3, 2, 2, {50, 40, 34});
        fillW(x + T - 5, y + 3, 2, 2, {50, 40, 34});
        fillW(x + 14, y + 9, 4, 6, {92, 60, 30});
        break; }
    case 'H': {
        fillW(x + 5, y, 4, T, {128, 86, 44});
        fillW(x + T - 9, y, 4, T, {128, 86, 44});
        for (int k = 0; k < 4; ++k) fillW(x + 5, y + 3 + k * 8, T - 10, 4, {156, 108, 56});
        break; }
    case 'G': {
        for (int k = 0; k < 4; ++k) fillW(x + 2 + k * 8, y, 5, T, {78, 80, 90});
        for (int k = 0; k < 4; ++k) fillW(x + 2 + k * 8, y, 1, T, {130, 132, 144});
        if (ty % 4 == 1) fillW(x, y + 12, T, 5, {56, 58, 66});
        if (ty % 4 == 3) fillW(x, y + 12, T, 5, {56, 58, 66});
        break; }
    case '/': case '\\': {
        for (int px = 0; px < T; ++px) {
            float top = (c == '/') ? (float)(T - px - 1) : (float)px;
            float hgt = T - top;
            fillW(x + px, y + top, 1, hgt, {(Uint8)(108 + (px & 3)), 75, 48});
            fillW(x + px, y + top, 1, 3, {140, 102, 64});
        }
        break; }
    case '>': case '<': {
        for (int i = 0; i < 8; ++i) {
            float local = i * 4 + 2;
            float top = (c == '>') ? T - local : local;
            float px = (c == '>') ? i * 4.f : (float)(T - (i + 1) * 4);
            float hgt = T - top;
            fillW(x + px, y + top, 4, hgt, {120, 86, 56});
            fillW(x + px, y + top, 4, 2, {160, 122, 80});
            fillW(x + px + (c == '>' ? 3 : 0), y + top, 1, hgt, {82, 56, 36});
        }
        break; }
    default: break;
    }
}

void Game::drawTiles() {
    Level& lv = L();
    int t0 = std::max(0, ox_ / T), t1 = std::min(lv.w - 1, (ox_ + VW) / T);
    for (int ty = 0; ty < lv.h; ++ty)
        for (int tx = t0; tx <= t1; ++tx) {
            char c = lv.g[ty][tx];
            if (c != '.' && c != 'X' && c != 'B') drawTile(tx, ty, c);
        }
    // doors (stairs up / down), drawn as archways with steps
    auto door = [&](float cx, float feet, bool up) {
        float x = cx - 24, y = feet - 70;
        fillW(x - 4, y - 6, 56, 76, {58, 44, 34});
        fillW(x, y, 48, 70, {14, 10, 12});
        for (int i = 0; i < 6; ++i) {
            float sx = x + 4 + i * 7, sy = up ? feet - 8 - i * 8 : feet - 8 - (5 - i) * 8;
            fillW(sx, sy, 8, 5, {90, 84, 78});
            fillW(sx, sy, 8, 1, {140, 134, 126});
        }
        fillW(x - 6, y - 10, 60, 8, {120, 82, 42});
        float pulse = 0.5f + 0.5f * std::sin(time_ * 3.f);
        Uint8 a = (Uint8)(110 + 100 * pulse);
        text(up ? "UP" : "DOWN", (int)(cx - ox_) - (up ? 12 : 24), (int)(y - oy_) - 26, 2, {255, 214, 120, a});
    };
    if (lv.hasExit) door(lv.exitX, lv.exitY, true);
    if (lv.hasBack) door(lv.backX, lv.backY, false);
}

void Game::drawFlame(float x, float y, float s) {
    float f1 = std::sin(time_ * 17.f + x) * 1.5f, f2 = std::sin(time_ * 23.f + y * 0.3f) * 1.5f;
    fillW(x - 4 * s + f1, y - 4 * s, 8 * s, 6 * s, {214, 70, 20, 230});
    fillW(x - 3 * s + f2, y - 9 * s, 6 * s, 8 * s, {250, 140, 30, 240});
    fillW(x - 2 * s + f1, y - 13 * s, 4 * s, 7 * s, {255, 200, 70, 245});
    fillW(x - 1 * s, y - 7 * s, 2 * s, 4 * s, {255, 245, 190});
}

void Game::drawTorchProp(const WallTorch& t) {
    if (t.taken) {
        fillW(t.x - 5, t.y + 2, 10, 4, {50, 36, 26});            // empty sconce
        fillW(t.x - 2, t.y - 4, 4, 8, {60, 44, 30});
        return;
    }
    fillW(t.x - 6, t.y + 4, 12, 4, {60, 60, 66});                // iron bracket
    fillW(t.x - 3, t.y - 6, 6, 14, {96, 62, 30});                // handle
    fillW(t.x - 5, t.y - 10, 10, 5, {70, 70, 76});               // cup
    drawFlame(t.x, t.y - 9, 1.f);
    if (t.pickable) {                                            // a faint sparkle marks removable torches
        float a = 0.5f + 0.5f * std::sin(time_ * 4.f + t.phase);
        fillW(t.x + 8, t.y - 16 - a * 3, 2, 2, {255, 240, 180, (Uint8)(120 + 120 * a)});
    }
}

void Game::drawWeapon(float hx, float hy, float ang, int facing, WType w) {
    float dx = std::cos(ang) * facing, dy = std::sin(ang);
    float len = 0;
    switch (w) { case WType::Stick: len = 24; break; case WType::Pickaxe: len = 30; break;
                 case WType::Baton: len = 21; break; case WType::Torch: len = 22; break; default: break; }
    if (len == 0) { fillW(hx - 3, hy - 3, 6, 6, {206, 160, 126}); return; }      // fist
    float ex = hx + dx * len, ey = hy + dy * len;
    switch (w) {
    case WType::Stick:   lineW(hx, hy, ex, ey, {126, 88, 48}, 3); break;
    case WType::Baton:   lineW(hx, hy, ex, ey, {72, 48, 30}, 4); lineW(ex - dx * 5, ey - dy * 5, ex, ey, {170, 170, 180}, 4); break;
    case WType::Pickaxe: {
        lineW(hx, hy, ex, ey, {110, 76, 40}, 3);
        float px = -dy, py = dx;
        lineW(ex - px * 9, ey - py * 9, ex + px * 9, ey + py * 9, {150, 152, 164}, 3);
        lineW(ex + px * 9, ey + py * 9, ex + px * 11 + dx * 3, ey + py * 11 + dy * 3, {190, 192, 204}, 2);
        break; }
    case WType::Torch:   lineW(hx, hy, ex, ey, {100, 66, 34}, 4); drawFlame(ex, ey - 2, 0.9f); break;
    default: break;
    }
}

void Game::drawFigure(const Body& b, int facing, const Look& lk, float animT, float moving,
                      int atkPhase, float atkProg, WType w, float flash, bool blocking, bool climbing) {
    float cx = b.cx(), feet = b.feet();
    auto tint = [&](Col c) { if (flash > 0) return Col{255, 255, 255, c.a}; return c; };
    float swing = moving > 0 ? std::sin(animT * 9.f) * 5.f : 0.f;
    bool air = !b.ground && !climbing;
    if (climbing) swing = std::sin(animT * 9.f) * 5.f;
    // legs
    float l1 = air ? -3 : swing, l2 = air ? 4 : -swing;
    fillW(cx - 7 + l1, feet - 14, 5, 14, tint(lk.pants));
    fillW(cx + 2 + l2, feet - 14, 5, 14, tint(lk.pants));
    fillW(cx - 8 + l1, feet - 3, 7, 3, tint({40, 30, 24}));
    fillW(cx + 1 + l2, feet - 3, 7, 3, tint({40, 30, 24}));
    if (lk.shackles) {
        fillW(cx - 8 + l1, feet - 6, 7, 2, {110, 112, 120});
        fillW(cx + 1 + l2, feet - 6, 7, 2, {110, 112, 120});
        fillW(cx - 3, feet - 5, 6, 1, {110, 112, 120});
    }
    // torso
    float bob = (b.ground && moving > 0) ? std::fabs(std::sin(animT * 9.f)) * 1.2f : 0.f;
    fillW(cx - 8, feet - 31 - bob, 16, 18, tint(lk.shirt));
    fillW(cx - 8, feet - 16 - bob, 16, 3, tint(lk.accent));                  // belt / rope
    // back arm
    fillW(cx - facing * 9 - 2, feet - 29 - bob, 4, 12, tint(lk.skin));
    // head
    fillW(cx - 6, feet - 43 - bob, 12, 12, tint(lk.skin));
    fillW(cx + facing * 2, feet - 39 - bob, 2, 2, {20, 14, 12});             // eye
    if (lk.helmet) {
        fillW(cx - 7, feet - 46 - bob, 14, 7, tint({140, 144, 156}));
        fillW(cx - 7, feet - 46 - bob, 14, 2, tint({188, 192, 204}));
        fillW(cx + facing * 4, feet - 42 - bob, 2, 6, tint({120, 124, 136}));
        if (lk.plume) { fillW(cx - 2, feet - 54 - bob, 4, 9, tint({190, 30, 30})); fillW(cx - 4, feet - 52 - bob, 3, 6, tint({160, 24, 24})); }
    } else {
        fillW(cx - 7, feet - 46 - bob, 14, 5, tint(lk.hair));
        fillW(cx - 7 - (facing > 0 ? 0 : 0), feet - 42 - bob, 3, 6, tint(lk.hair));
    }
    // front arm + weapon
    float sx = cx + facing * 4, sy = feet - 28 - bob;
    float ang = -0.7f;
    if (climbing) ang = -1.6f;
    if (atkPhase == 1) ang = lerpf(-0.7f, -2.3f, atkProg);
    else if (atkPhase == 2) ang = lerpf(-2.3f, 0.7f, atkProg);
    else if (atkPhase == 3) ang = lerpf(0.7f, -0.7f, atkProg);
    if (blocking) ang = -1.25f;
    float hx = sx + std::cos(ang) * facing * 11.f, hy = sy + std::sin(ang) * 11.f;
    lineW(sx, sy, hx, hy, tint(lk.skin), 4);
    drawWeapon(hx, hy, ang + (blocking ? 0.f : 0.f), facing, w);
    if (blocking) {
        // raise the weapon crosswise as a guard
        fillW(cx + facing * 8 - 2, feet - 38, 4, 20, {150, 152, 164, 140});
    }
    if (atkPhase == 2) {   // swing arc
        float a0 = lerpf(-2.3f, 0.7f, atkProg);
        float r = 34.f;
        for (int i = 0; i < 5; ++i) {
            float aa = a0 - 0.18f * i;
            fillW(sx + std::cos(aa) * facing * r - 1, sy + std::sin(aa) * r - 1, 3, 3, {255, 255, 255, (Uint8)(150 - i * 28)});
        }
    }
}

void Game::drawItems() {
    for (Item& it : L().items) {
        if (it.taken) continue;
        float bob = std::sin(time_ * 3.f + it.b.x) * 1.5f;
        float x = it.b.x, y = it.b.y + bob;
        float glow = 0.5f + 0.5f * std::sin(time_ * 5.f + it.b.x);
        if (it.kind == IKind::Key) {
            fillW(x + 2, y, 8, 8, {236, 200, 70}); fillW(x + 4, y + 2, 4, 4, {60, 44, 20});
            fillW(x + 9, y + 3, 12, 3, {236, 200, 70}); fillW(x + 17, y + 3, 3, 7, {236, 200, 70});
        } else if (it.kind == IKind::Bread) {
            fillW(x, y + 2, 14, 8, {176, 124, 66}); fillW(x + 2, y, 10, 3, {200, 150, 84});
            fillW(x + 3, y + 4, 2, 2, {136, 92, 48}); fillW(x + 8, y + 5, 2, 2, {136, 92, 48});
        } else {
            drawWeapon(x + 2, y + 6, 0.0f, 1, it.w);
            fillW(x + 8, y - 8 - glow * 3, 2, 2, {255, 240, 180, (Uint8)(120 + 120 * glow)});
        }
    }
    for (WallTorch& t : L().torches) drawTorchProp(t);
}

void Game::drawEnemies() {
    for (Enemy& e : L().enemies) {
        if (e.dead) {      // corpse: slumped on the floor
            float x = e.b.cx(), f = e.b.feet();
            Col shirt = e.kind == EKind::Prisoner ? Col{120, 108, 90} : (e.kind == EKind::Guard ? Col{70, 84, 112} : Col{120, 40, 40});
            fillW(x - 16, f - 9, 32, 9, {(Uint8)(shirt.r / 2), (Uint8)(shirt.g / 2), (Uint8)(shirt.b / 2)});
            fillW(x + 12, f - 12, 11, 11, {150, 118, 96});
            fillW(x - 22, f - 5, 8, 5, {40, 30, 24});
            continue;
        }
        Look lk;
        if (e.kind == EKind::Prisoner)
            lk = {{196, 150, 120}, {124, 110, 88}, {88, 80, 66}, {60, 44, 32}, {90, 70, 50}, false, false, true};
        else if (e.kind == EKind::Guard)
            lk = {{206, 160, 130}, {72, 90, 126}, {54, 60, 74}, {50, 40, 30}, {40, 30, 24}, true, false, false};
        else
            lk = {{206, 160, 130}, {132, 36, 36}, {50, 40, 50}, {50, 40, 30}, {212, 170, 60}, true, true, false};

        int phase = 0; float prog = 0;
        if (e.st == EState::Windup) { phase = 1; prog = clampf(1.f - e.stT / e.windup, 0, 1); }
        else if (e.st == EState::Strike) { phase = 2; prog = clampf(1.f - e.stT / 0.12f, 0, 1); }
        else if (e.st == EState::Recover) { phase = 3; prog = clampf(1.f - e.stT / 0.35f, 0, 1); }
        drawFigure(e.b, e.facing, lk, e.animT, std::fabs(e.b.vx) > 5 ? 1.f : 0.f, phase, prog, e.weapon,
                   e.flash, false, false);
        if (e.st == EState::Windup)    // telegraph
            text("!", (int)(e.b.cx() - ox_) - 3, (int)(e.b.y - oy_) - 30, 3, {255, 60, 40});
        // health bar when wounded
        if (e.hp < e.maxHp) {
            fillW(e.b.cx() - 14, e.b.y - 16, 28, 4, {20, 10, 10});
            fillW(e.b.cx() - 13, e.b.y - 15, 26 * (e.hp / e.maxHp), 2, {200, 40, 40});
        }
    }
}

void Game::drawPlayer() {
    if (state_ == State::Dead && deathT_ > 0.15f) {
        float x = p_.b.cx(), f = p_.b.feet();
        fillW(x - 17, f - 9, 34, 9, {90, 80, 70});
        fillW(x + 13, f - 12, 11, 11, {206, 160, 126});
        return;
    }
    if (p_.invuln > 0 && p_.dodgeT <= 0 && ((int)(time_ * 30)) % 2 == 0) return;   // hit blink
    Look lk{{206, 160, 126}, {132, 118, 96}, {94, 82, 68}, {70, 46, 30}, {160, 130, 60}, false, false, true};
    float prog = 0;
    if (p_.atk) {
        const WDef& d = WD[(int)p_.atkW];
        float total = p_.atk == 1 ? d.windup : (p_.atk == 2 ? d.active : d.recover);
        prog = clampf(1.f - p_.atkT / total, 0.f, 1.f);
    }
    Body vis = p_.b;
    if (p_.dodgeT > 0) {                                // roll = crouch
        vis.h = 26; vis.y = p_.b.feet() - 26;
    }
    drawFigure(vis, p_.facing, lk, p_.animT, std::fabs(p_.b.vx) > 40 ? 1.f : 0.f, p_.atk, prog, p_.cur,
               p_.hurtT > 0.15f ? 1.f : 0.f, p_.blocking, p_.climbing);
}

void Game::drawParticles() {
    for (Particle& p : parts_) {
        float a = clampf(p.life / p.maxLife, 0.f, 1.f);
        if (p.add) SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_ADD);
        fillW(p.x, p.y, p.size, p.size, {p.r, p.g, p.b, (Uint8)(255 * a)});
        if (p.add) SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
    }
}

// ---------------------------------------------------------------------------
//  Lighting: a dark mask with soft holes cut for every torch
// ---------------------------------------------------------------------------
void Game::buildMask() {
    Level& lv = L();
    if (!mask_ || !lightTex_) return;
    SDL_SetRenderTarget(ren_, mask_);
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(ren_, 6, 4, 10, 226);
    SDL_RenderClear(ren_);
    SDL_BlendMode cut = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
                                                   SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
    SDL_SetTextureBlendMode(lightTex_, cut);
    auto light = [&](float wx, float wy, float radius, float strength) {
        int sx = (int)(wx - ox_), sy = (int)(wy - oy_);
        if (sx < -radius || sx > VW + radius) return;
        SDL_Rect dst{sx - (int)radius, sy - (int)radius, (int)radius * 2, (int)radius * 2};
        SDL_SetTextureAlphaMod(lightTex_, (Uint8)clampf(strength * 255.f, 0.f, 255.f));
        SDL_RenderCopy(ren_, lightTex_, nullptr, &dst);
    };
    for (WallTorch& t : lv.torches) {
        if (t.taken) continue;
        float fl = 0.93f + 0.07f * std::sin(time_ * 13.f + t.phase) + 0.03f * std::sin(time_ * 31.f + t.phase * 2);
        light(t.x, t.y - 8, 190 * fl, 0.98f);
    }
    // the player always carries a dim glow; a torch in hand lights up a lot more
    float pr = 120.f, ps = 0.55f;
    if (p_.cur == WType::Torch && p_.have[(int)WType::Torch]) {
        float fl = 0.93f + 0.07f * std::sin(time_ * 15.f);
        pr = 230.f * fl; ps = 0.98f;
    }
    light(p_.b.cx(), p_.b.y + 14, pr, ps);
    if (lv.hasExit) light(lv.exitX, lv.exitY - 30, 120, 0.8f);
    if (lv.hasBack) light(lv.backX, lv.backY - 30, 90, 0.6f);
    for (Enemy& e : lv.enemies)
        if (!e.dead && e.burn > 0) light(e.b.cx(), e.b.y + 12, 90, 0.9f);
    SDL_SetRenderTarget(ren_, nullptr);
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
}

void Game::drawLighting() {
    if (!mask_) return;
    SDL_SetTextureBlendMode(mask_, SDL_BLENDMODE_BLEND);
    SDL_RenderCopy(ren_, mask_, nullptr, nullptr);
    // warm additive glow over the top
    if (lightTex_) {
        SDL_SetTextureBlendMode(lightTex_, SDL_BLENDMODE_ADD);
        SDL_SetTextureColorMod(lightTex_, 255, 140, 50);
        for (WallTorch& t : L().torches) {
            if (t.taken) continue;
            float fl = 0.9f + 0.1f * std::sin(time_ * 11.f + t.phase);
            int r = (int)(110 * fl);
            SDL_Rect dst{(int)(t.x - ox_) - r, (int)(t.y - 8 - oy_) - r, r * 2, r * 2};
            SDL_SetTextureAlphaMod(lightTex_, 70);
            SDL_RenderCopy(ren_, lightTex_, nullptr, &dst);
        }
        SDL_SetTextureColorMod(lightTex_, 255, 255, 255);
    }
}

// ---------------------------------------------------------------------------
//  HUD
// ---------------------------------------------------------------------------
void Game::drawHUD() {
    // health
    fillS(14, 12, 228, 22, {10, 6, 6, 220});
    fillS(18, 16, 220, 14, {60, 14, 14});
    fillS(18, 16, (int)(220 * clampf(p_.hpChip / p_.maxHp, 0, 1)), 14, {220, 200, 190});
    fillS(18, 16, (int)(220 * clampf(p_.hp / p_.maxHp, 0, 1)), 14, {196, 30, 34});
    fillS(18, 16, (int)(220 * clampf(p_.hp / p_.maxHp, 0, 1)), 4, {240, 90, 90});
    text("HEALTH", 22, 19, 1, {255, 235, 230});
    // stamina
    bool flash = p_.stamFlash > 0 && ((int)(time_ * 20) % 2 == 0);
    fillS(14, 38, 228, 18, {10, 6, 6, 220});
    fillS(18, 42, 220, 10, {38, 44, 16});
    fillS(18, 42, (int)(220 * clampf(p_.stam / p_.maxStam, 0, 1)), 10, flash ? Col{230, 60, 50} : Col{150, 200, 60});
    fillS(18, 42, (int)(220 * clampf(p_.stam / p_.maxStam, 0, 1)), 3, flash ? Col{255, 120, 100} : Col{200, 240, 110});
    text("STAMINA", 22, 43, 1, {240, 255, 220});

    // weapon slots
    for (int i = 0; i < 5; ++i) {
        int x = 16 + i * 46, y = VH - 56;
        bool has = p_.have[i], sel = (int)p_.cur == i;
        fillS(x, y, 40, 40, sel ? Col{120, 90, 40, 230} : Col{12, 8, 8, 200});
        fillS(x + 2, y + 2, 36, 36, has ? Col{50, 38, 30, 230} : Col{24, 18, 16, 200});
        std::string s(1, WD[i].icon);
        text(s, x + 14, y + 10, 3, has ? Col{255, 232, 180} : Col{80, 66, 56});
        text(std::to_string(i + 1), x + 3, y + 3, 1, {200, 180, 140});
        if (has && i == (int)WType::Stick) text(std::to_string(p_.stickDur), x + 28, y + 30, 1, {255, 230, 180});
        if (has && i == (int)WType::Torch) text(std::to_string((int)p_.torchFuel), x + 24, y + 30, 1, {255, 200, 120});
    }
    text(WD[(int)p_.cur].name, 16, VH - 76, 2, {255, 230, 190});
    if (p_.keys > 0) text("KEY", 16 + 5 * 46 + 6, VH - 40, 2, {255, 220, 90});

    // level name + message + prompt
    text(L().name, VW - 16 - textW(L().name, 1), 14, 1, {220, 200, 170});
    if (msgT_ > 0) {
        Uint8 a = (Uint8)(255 * clampf(msgT_ / 0.6f, 0.f, 1.f));
        text(msg_, VW / 2 - textW(msg_, 2) / 2, 70, 2, {255, 236, 190, a});
    }
    if (!prompt_.empty() && state_ == State::Play) {
        int px = (int)(p_.b.cx() - ox_) - textW(prompt_, 1) / 2, py = (int)(p_.b.y - oy_) - 22;
        text(prompt_, px, py, 1, {255, 240, 190});
    }
}

void Game::drawTitle() {
    fillS(0, 0, VW, VH, {14, 9, 8});
    for (int i = 0; i < 14; ++i) {                       // flickering torch row
        float x = 40 + i * 66.f, y = 120 + (i % 2) * 8;
        fillS((int)x - 3, (int)y, 6, 22, {96, 62, 30});
        float f = std::sin(time_ * 12.f + i) * 2;
        fillS((int)(x - 5 + f), (int)y - 14, 10, 14, {250, 140, 30});
        fillS((int)(x - 2 + f), (int)y - 20, 5, 8, {255, 210, 90});
    }
    text("THE DEEP PIT", VW / 2 - textW("THE DEEP PIT", 7) / 2, 170, 7, {232, 190, 120});
    text("A PRISON MINE ESCAPE", VW / 2 - textW("A PRISON MINE ESCAPE", 2) / 2, 240, 2, {180, 150, 110});
    const char* lines[] = {
        "A D / ARROWS - MOVE         SPACE - JUMP         S + SPACE - DROP THROUGH PLANKS",
        "W / S - CLIMB LADDERS       E - TAKE / USE DOORS   Q OR 1-5 - SWITCH WEAPON",
        "J / CLICK - ATTACK (USES STAMINA)   L - ROLL   K / RIGHT CLICK - BLOCK   M - MUTE"};
    for (int i = 0; i < 3; ++i)
        text(lines[i], VW / 2 - textW(lines[i], 1) / 2, 300 + i * 18, 1, {210, 190, 160});
    if ((int)(time_ * 2) % 2 == 0)
        text("PRESS ENTER", VW / 2 - textW("PRESS ENTER", 3) / 2, 400, 3, {255, 240, 190});
}

// ---------------------------------------------------------------------------
void Game::draw() {
    if (state_ == State::Title) { drawTitle(); return; }

    float sx = 0, sy = 0;
    if (shake_ > 0.1f) { sx = (frand() - 0.5f) * shake_; sy = (frand() - 0.5f) * shake_; }
    ox_ = (int)std::lround(camX_ + sx);
    oy_ = (int)std::lround(sy);

    buildMask();
    drawBackground();
    drawFrames();
    drawTiles();
    drawItems();
    drawEnemies();
    drawPlayer();
    drawParticles();
    drawLighting();
    ox_ = oy_ = 0;
    drawHUD();

    if (state_ == State::Dead) {
        Uint8 a = (Uint8)(clampf(deathT_ / 1.2f, 0.f, 1.f) * 190);
        fillS(0, 0, VW, VH, {40, 0, 0, a});
        if (deathT_ > 0.8f) {
            text("YOU DIED", VW / 2 - textW("YOU DIED", 8) / 2, 190, 8, {220, 40, 40});
            text("PRESS R TO RISE AGAIN", VW / 2 - textW("PRESS R TO RISE AGAIN", 2) / 2, 290, 2, {240, 210, 190});
        }
    }
    if (state_ == State::Win) {
        fillS(0, 0, VW, VH, {236, 224, 190});
        text("YOU ESCAPED", VW / 2 - textW("YOU ESCAPED", 8) / 2, 150, 8, {60, 44, 20}, false);
        text("THE SUN. THE WIND. FREEDOM.", VW / 2 - textW("THE SUN. THE WIND. FREEDOM.", 2) / 2, 240, 2, {90, 70, 40}, false);
        int m = (int)playTime_ / 60, s = (int)playTime_ % 60;
        std::string st = "TIME " + std::to_string(m) + ":" + (s < 10 ? "0" : "") + std::to_string(s) + "   FOES FELLED " + std::to_string(kills_);
        text(st, VW / 2 - textW(st, 2) / 2, 290, 2, {90, 70, 40}, false);
        text("PRESS ENTER", VW / 2 - textW("PRESS ENTER", 2) / 2, 360, 2, {90, 70, 40}, false);
    }
    if (fade_ > 0) fillS(0, 0, VW, VH, {0, 0, 0, (Uint8)(255 * clampf(fade_, 0.f, 1.f))});
}

void Game::run() {
    bool quit = false;
    Uint32 last = SDL_GetTicks();
    while (!quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) quit = true;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE) quit = true;
        }
        Uint32 now = SDL_GetTicks();
        float dt = std::min(0.033f, (now - last) / 1000.f);
        last = now;

        int mx, my;
        mouse_ = SDL_GetMouseState(&mx, &my);
        update(dt);
        std::memcpy(prevKs_, ks_, SDL_NUM_SCANCODES);
        prevMouse_ = mouse_;

        SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
        SDL_RenderClear(ren_);
        draw();
        SDL_RenderPresent(ren_);
    }
}

} // namespace

int main(int, char**) {
    Game game;
    if (!game.init()) {
        std::fprintf(stderr, "Failed to start: %s\n", SDL_GetError());
        return 1;
    }
    game.run();
    game.shutdown();
    return 0;
}

