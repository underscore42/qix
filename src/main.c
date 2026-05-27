/* main.c - Sidewinder
 * NGPC homebrew side-scrolling shooter
 * Single-file C89 architecture for cc900 compiler
 */

#define CARTHDR_IMPL
#include "carthdr.h"
#include "library.h"
#include "tiles.h"

/* ============================================================
 * Hardware pointers (non-volatile per cc900 requirement)
 * ============================================================ */

/* NGPC RGB macro: r|(g<<4)|(b<<8) - each 0-15 */
#define NGPC_RGB(r,g,b) ((u16)((r)|((g)<<4)|((b)<<8)))

/* ============================================================
 * Constants
 * ============================================================ */
#define TILE_W        20
#define TILE_H        19

/* Game states */
#define STATE_TITLE   0
#define STATE_PLAY    1
#define STATE_DEAD    2
#define STATE_GAMEOVER 3
#define STATE_PAUSED  4
#define STATE_COMPLETE 5

/* Boss */
#define BOSS_COL        240
#define BOSS_MAX_HP     20
#define BOSS_W          3
#define BOSS_H          3
#define SPR_BOSS_BASE   32

/* Player */
#define PLAYER_SPEED    2
#define PLAYER_XMIN     4
#define PLAYER_XMAX     144
#define PLAYER_YMIN     8
#define PLAYER_YMAX     136

/* Bullets */
#define MAX_BULLETS     6
#define BULLET_SPEED    4

/* Enemies */
#define MAX_ENEMIES     8
#define ENEMY_SPEED     1

/* Explosions */
#define MAX_EXPLOSIONS  4
#define EXPL_FRAMES     4
#define EXPL_TICKS      6

/* Power-ups */
#define MAX_POWERUPS    2
#define POWERUP_SPEED   1

/* Sprite allocation */
#define SPR_SHIP_TL     0
#define SPR_SHIP_TR     1
#define SPR_SHIP_BL     2
#define SPR_SHIP_BR     3
#define SPR_THRUST      4
#define SPR_BULLET_BASE 5
#define SPR_ENEMY_BASE  (SPR_BULLET_BASE + MAX_BULLETS)
#define SPR_EXPL_BASE   (SPR_ENEMY_BASE + MAX_ENEMIES)
#define SPR_POWER_BASE  (SPR_EXPL_BASE + MAX_EXPLOSIONS)

/* Level data */
#define LEVEL_COLS      256
#define NUM_LEVELS      3

/* ============================================================
 * Structures
 * ============================================================ */
typedef struct {
    s16 x, y;
    u8 active;
} Bullet;

typedef struct {
    s16 x, y;
    s16 vx, vy;
    u8 type;     /* 0=grunt, 1=wave, 2=dive */
    u8 hp;
    u8 active;
    u16 timer;
} Enemy;

typedef struct {
    s16 x, y;
    u8 frame;
    u8 timer;
    u8 active;
} Explosion;

typedef struct {
    s16 x, y;
    u8 type;    /* 0=speed, 1=double, 2=triple */
    u8 active;
} Powerup;

/* ============================================================
 * Globals
 * ============================================================ */
u8 game_state;
u8 joy, joy_prev, joy_edge;

/* Player */
s16 player_x, player_y;
u8  player_lives;
u8  player_power;       /* 0=single, 1=double, 2=triple */
u8  player_speed;       /* base speed + power-ups */
u8  ship_frame;         /* 0=level, 1=up, 2=down */
u8  thrust_anim;
u8  fire_cooldown;
u8  invuln_timer;

/* Score */
u32 score;
u32 hiscore;

/* Arrays */
Bullet    bullets[MAX_BULLETS];
Enemy     enemies[MAX_ENEMIES];
Explosion explosions[MAX_EXPLOSIONS];
Powerup   powerups[MAX_POWERUPS];

/* Scrolling */
u16 scroll_x;           /* pixel scroll position */
u16 scroll_speed;
u16 bg_scroll_x;        /* parallax background */

/* Level */
u8 current_level;
u16 level_col;          /* current column in level data */
u8 spawn_timer;

/* Boss */
u8  boss_active;
u8  boss_hp;
s16 boss_x, boss_y;
u8  boss_phase;
u16 boss_timer;
u8  boss_fire_cd;
u8  boss_hit_flash;

/* Frame counter */
u16 frame_count;

/* Wall map: top and bottom wall height per column (in tiles) */
/* Level terrain data: each byte = top_wall_height | (bottom_wall_height << 4) */
static const u8 level1_terrain[LEVEL_COLS] = {
    /* Open space — no walls for first 32 columns */
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    /* Gentle walls appear */
    0x11,0x11,0x11,0x11,0x11,0x11,0x11,0x11,
    0x11,0x11,0x22,0x22,0x22,0x22,0x22,0x22,
    0x22,0x22,0x22,0x22,0x11,0x11,0x11,0x11,
    0x11,0x11,0x00,0x00,0x00,0x00,0x00,0x00,
    /* Narrow corridor */
    0x00,0x00,0x11,0x22,0x33,0x33,0x44,0x44,
    0x44,0x44,0x44,0x44,0x33,0x33,0x22,0x11,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    /* Asteroid field (irregular walls) */
    0x10,0x20,0x30,0x20,0x10,0x01,0x02,0x03,
    0x02,0x01,0x21,0x12,0x31,0x13,0x22,0x22,
    0x11,0x00,0x00,0x11,0x22,0x33,0x22,0x11,
    0x00,0x00,0x10,0x20,0x10,0x00,0x01,0x02,
    /* Continue open */
    0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    /* Approach station — heavy walls */
    0x22,0x22,0x33,0x33,0x44,0x44,0x44,0x44,
    0x33,0x33,0x22,0x22,0x22,0x33,0x44,0x55,
    0x55,0x55,0x55,0x44,0x33,0x22,0x11,0x00,
    0x00,0x00,0x11,0x22,0x33,0x44,0x44,0x33,
    /* Final stretch */
    0x22,0x11,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
};

/* Enemy spawn data: column, type, y_pos */
typedef struct {
    u8 col;
    u8 type;
    u8 y;
} SpawnEntry;

static const SpawnEntry level1_spawns[] = {
    { 20, 0, 40}, { 22, 0, 80}, { 24, 0, 60},
    { 35, 1, 30}, { 36, 1, 50}, { 37, 1, 70},
    { 50, 0, 40}, { 52, 2, 76}, { 54, 0, 100},
    { 65, 1, 20}, { 66, 1, 50}, { 67, 1, 80}, { 68, 1, 110},
    { 80, 2, 40}, { 82, 2, 80}, { 84, 0, 60},
    { 95, 0, 30}, { 96, 0, 60}, { 97, 0, 90}, { 98, 0, 120},
    {110, 1, 50}, {112, 2, 76}, {114, 1, 100},
    {130, 0, 40}, {132, 0, 80}, {134, 2, 60},
    {140, 1, 30}, {141, 1, 50}, {142, 1, 70}, {143, 1, 90},
    {160, 0, 40}, {162, 0, 80}, {164, 0, 60}, {166, 0, 100},
    {180, 2, 30}, {182, 2, 60}, {184, 2, 90},
    {200, 0, 50}, {202, 1, 76}, {204, 0, 100},
    {220, 0, 30}, {222, 0, 50}, {224, 0, 70}, {226, 0, 90},
    {228, 0, 110},
    {255, 0, 0}  /* sentinel */
};

static u8 spawn_index;

/* ============================================================
 * Forward declarations
 * ============================================================ */
void init_palettes(void);
void init_tiles(void);
void init_starfield(void);
void draw_hud(void);
void update_hud(void);
void title_screen(void);
void start_game(void);
void start_level(void);
void update_player(void);
void update_bullets(void);
void update_enemies(void);
void update_explosions(void);
void update_powerups(void);
void check_collisions(void);
void scroll_level(void);
void spawn_enemy(u8 type, s16 x, s16 y);
void spawn_explosion(s16 x, s16 y);
void spawn_powerup(s16 x, s16 y, u8 type);
void fire_bullet(void);
void draw_ship(void);
void draw_number(u8 x, u8 y, u32 val, u8 digits);
void kill_player(void);
void spawn_boss(void);
void update_boss(void);
void draw_boss(void);
void level_complete(void);

/* ============================================================
 * Palette setup
 * ============================================================ */
void init_palettes(void)
{
    /* Sprite palettes */
    /* Pal 0 - Ship: transparent, dark_blue, light_blue, white */
    SetPalette(SPRITE_PLANE, 0, NGPC_RGB(0,0,0),
               NGPC_RGB(2,3,7), NGPC_RGB(5,8,13), NGPC_RGB(14,14,15));

    /* Pal 1 - Thrust/explosion: transparent, dark_orange, orange, yellow */
    SetPalette(SPRITE_PLANE, 1, NGPC_RGB(0,0,0),
               NGPC_RGB(8,3,0), NGPC_RGB(12,6,0), NGPC_RGB(15,13,3));

    /* Pal 2 - Bullets: transparent, dark_red, red, white */
    SetPalette(SPRITE_PLANE, 2, NGPC_RGB(0,0,0),
               NGPC_RGB(8,0,0), NGPC_RGB(15,2,2), NGPC_RGB(15,15,15));

    /* Pal 3 - Enemies: transparent, dark_green, green, white */
    SetPalette(SPRITE_PLANE, 3, NGPC_RGB(0,0,0),
               NGPC_RGB(1,5,1), NGPC_RGB(3,10,3), NGPC_RGB(12,15,12));

    /* Pal 4 - Powerup: transparent, dark_green, bright_green, white */
    SetPalette(SPRITE_PLANE, 4, NGPC_RGB(0,0,0),
               NGPC_RGB(0,6,2), NGPC_RGB(2,12,4), NGPC_RGB(15,15,15));

    /* Scroll 1 palettes (terrain) */
    /* Pal 0 - Walls: black, dark_grey, grey, light_grey */
    SetPalette(SCR_1_PLANE, 0, NGPC_RGB(0,0,0),
               NGPC_RGB(3,3,4), NGPC_RGB(6,6,7), NGPC_RGB(10,10,11));

    /* Scroll 2 palettes (starfield) */
    /* Pal 0 - Stars: black(bg), dim_star, bright_star, white */
    SetPalette(SCR_2_PLANE, 0, NGPC_RGB(0,0,1),
               NGPC_RGB(7,7,10), NGPC_RGB(12,12,15), NGPC_RGB(15,15,15));

    /* Pal 1 - HUD text */
    SetPalette(SCR_1_PLANE, 1, NGPC_RGB(0,0,0),
               NGPC_RGB(8,8,10), NGPC_RGB(12,12,14), NGPC_RGB(15,15,15));

    /* Background color: deep space blue-black */
    SetBackgroundColour(NGPC_RGB(0,0,1));
    BG_COL = 0x80;
}

/* ============================================================
 * Tile installation
 * ============================================================ */
void init_tiles(void)
{
    /* Install all sprite/tile data starting at TILE_SHIP_LEVEL */
    InstallTileSetAt(all_tiles, TILE_COUNT * 8, TILE_SHIP_LEVEL);
}

/* ============================================================
 * Starfield on scroll plane 2
 * ============================================================ */
void init_starfield(void)
{
    u8 x, y;
    u16 rng;

    ClearScreen(SCR_2_PLANE);

    /* Fill every tile with a star pattern - vary tile choice */
    rng = 0xACE1;
    for (y = 0; y < 19; y++) {
        for (x = 0; x < 32; x++) {
            rng ^= rng << 7;
            rng ^= rng >> 9;
            rng ^= rng << 8;
            if ((rng & 0x0F) < 2) {
                PutTile(SCR_2_PLANE, 0, x, y, TILE_STAR_1 + (rng >> 4) % 3);
            }
        }
    }
}

/* ============================================================
 * HUD (uses scroll plane 1, rows 0-1)
 * ============================================================ */
void draw_hud(void)
{
    PrintString(SCR_1_PLANE, 1, 0, 0, "SCORE");
    PrintString(SCR_1_PLANE, 1, 14, 0, "HI");
    PrintString(SCR_1_PLANE, 1, 0, 1, "LIVES");
    PrintString(SCR_1_PLANE, 1, 10, 1, "POW");
    PrintString(SCR_1_PLANE, 1, 16, 1, "LVL");
}

void draw_number(u8 x, u8 y, u32 val, u8 digits)
{
    u8 i;
    u8 buf[8];
    u32 v;

    v = val;
    for (i = 0; i < digits; i++) {
        buf[digits - 1 - i] = (u8)(v % 10);
        v = v / 10;
    }
    for (i = 0; i < digits; i++) {
        PrintString(SCR_1_PLANE, 1, x + i, y,
                    buf[i] == 0 ? "0" :
                    buf[i] == 1 ? "1" :
                    buf[i] == 2 ? "2" :
                    buf[i] == 3 ? "3" :
                    buf[i] == 4 ? "4" :
                    buf[i] == 5 ? "5" :
                    buf[i] == 6 ? "6" :
                    buf[i] == 7 ? "7" :
                    buf[i] == 8 ? "8" : "9");
    }
}

void update_hud(void)
{
    draw_number(6, 0, score, 7);
    draw_number(17, 0, hiscore, 6);
    draw_number(6, 1, (u32)player_lives, 2);
    draw_number(14, 1, (u32)player_power, 1);
    draw_number(20, 1, (u32)current_level, 2);
}

/* ============================================================
 * Title screen
 * ============================================================ */
void title_screen(void)
{
    u8 blink;

    ClearScreen(SCR_1_PLANE);
    ClearScreen(SCR_2_PLANE);

    /* Disable all sprites */
    {
        u8 i;
        for (i = 0; i < 64; i++) {
            UnsetSprite(i);
        }
    }

    /* Reset scroll */
    ShiftScroll(SCR_1_PLANE, 0, 0);
    ShiftScroll(SCR_2_PLANE, 0, 0);

    SysSetSystemFont();
    init_palettes();

    /* Title text */
    PrintString(SCR_1_PLANE, 1, 4, 3, "<SIDEWINDER>");
    PrintString(SCR_1_PLANE, 1, 4, 5, "");
    PrintString(SCR_1_PLANE, 1, 4, 6, " So!Kansai");

    PrintString(SCR_1_PLANE, 1, 4, 10,"(c)2026");

    blink = 0;
    while (1) {
        WaitVsync();
        blink++;

        /* Blink "PRESS A" */
        if ((blink & 0x20) == 0) {
            PrintString(SCR_1_PLANE, 1, 4, 14, "PRESS START");
        } else {
            PrintString(SCR_1_PLANE, 1, 4, 14, "           ");
        }

        joy = JOYPAD & 0x7F;
        if (joy & J_A ) {
            break;
        }
    }
}

/* ============================================================
 * Game init
 * ============================================================ */
void start_game(void)
{
    u8 i;

    ClearScreen(SCR_1_PLANE);
    ClearScreen(SCR_2_PLANE);

    SysSetSystemFont();
    init_palettes();
    init_tiles();
    init_starfield();

    /* Player */
    player_x = 20;
    player_y = 68;
    player_lives = 3;
    player_power = 0;
    player_speed = PLAYER_SPEED;
    ship_frame = 0;
    thrust_anim = 0;
    fire_cooldown = 0;
    invuln_timer = 0;

    /* Score */
    score = 0;

    /* Bullets */
    for (i = 0; i < MAX_BULLETS; i++) {
        bullets[i].active = 0;
    }

    /* Enemies */
    for (i = 0; i < MAX_ENEMIES; i++) {
        enemies[i].active = 0;
    }

    /* Explosions */
    for (i = 0; i < MAX_EXPLOSIONS; i++) {
        explosions[i].active = 0;
    }

    /* Powerups */
    for (i = 0; i < MAX_POWERUPS; i++) {
        powerups[i].active = 0;
    }

    /* Scrolling */
    scroll_x = 0;
    scroll_speed = 1;
    bg_scroll_x = 0;

    /* Level */
    current_level = 1;
    level_col = 0;
    spawn_timer = 0;
    spawn_index = 0;

    /* Boss */
    boss_active = 0;
    boss_hp = 0;
    boss_x = 0;
    boss_y = 0;
    boss_phase = 0;
    boss_timer = 0;
    boss_fire_cd = 0;
    boss_hit_flash = 0;

    /* HUD */
    draw_hud();

    game_state = STATE_PLAY;
    frame_count = 0;
}

/* ============================================================
 * Start level
 * ============================================================ */
void start_level(void)
{
    u8 i;

//    init_palettes();
//    init_tiles();
//    init_starfield();

    /* Enemies */
    for (i = 0; i < MAX_ENEMIES; i++) {
        enemies[i].active = 0;
    }

    /* Explosions */
    for (i = 0; i < MAX_EXPLOSIONS; i++) {
        explosions[i].active = 0;
    }

    /* Powerups */
    for (i = 0; i < MAX_POWERUPS; i++) {
        powerups[i].active = 0;
    }

    /* Scrolling */
    scroll_x = 0;
    scroll_speed = current_level;
    bg_scroll_x = 0;

    /* Level */
    current_level = current_level + 1;
    level_col = 0;
    spawn_timer = 0;
    spawn_index = 0;

    /* Boss */
    boss_active = 0;
    boss_hp = 0;
    boss_x = 0;
    boss_y = 0;
    boss_phase = 0;
    boss_timer = 0;
    boss_fire_cd = 0;
    boss_hit_flash = 0;

    /* HUD */
    draw_hud();

    game_state = STATE_PLAY;
    frame_count = 0;
}

/* ============================================================
 * Player update
 * ============================================================ */
void update_player(void)
{
    u8 moved_vert;

    moved_vert = 0;

    /* Movement */
    if (joy & J_UP) {
        if (player_y > PLAYER_YMIN) {
            player_y -= player_speed;
        }
        moved_vert = 1;
        ship_frame = 1; /* up tilt */
    }
    if (joy & J_DOWN) {
        if (player_y < PLAYER_YMAX) {
            player_y += player_speed;
        }
        moved_vert = 2;
        ship_frame = 2; /* down tilt */
    }
    if (!moved_vert) {
        ship_frame = 0; /* level */
    }
    if (joy & J_LEFT) {
        if (player_x > PLAYER_XMIN) {
            player_x -= player_speed;
        }
    }
    if (joy & J_RIGHT) {
        if (player_x < PLAYER_XMAX) {
            player_x += player_speed;
        }
    }

    /* Fire */
    if (fire_cooldown > 0) {
        fire_cooldown--;
    }
    if ((joy & J_A) && fire_cooldown == 0) {
        fire_bullet();
        fire_cooldown = 8;
    }

    /* Thrust animation */
    thrust_anim++;

    /* Invulnerability countdown */
    if (invuln_timer > 0) {
        invuln_timer--;
    }
}

/* ============================================================
 * Fire bullet
 * ============================================================ */
void fire_bullet(void)
{
    u8 i;
    u8 count;

    count = 0;
    for (i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active && count <= player_power) {
            bullets[i].x = player_x + 14;
            bullets[i].y = player_y + 4;

            /* Spread for double/triple */
            if (player_power >= 1 && count == 1) {
                bullets[i].y = player_y;
            }
            if (player_power >= 2 && count == 2) {
                bullets[i].y = player_y + 8;
            }

            bullets[i].active = 1;
            count++;

            if (count > player_power) {
                break;
            }
        }
    }
}

/* ============================================================
 * Bullet update
 * ============================================================ */
void update_bullets(void)
{
    u8 i;

    for (i = 0; i < MAX_BULLETS; i++) {
        if (bullets[i].active) {
            bullets[i].x += BULLET_SPEED;
            if (bullets[i].x > SCRN_W) {
                bullets[i].active = 0;
                UnsetSprite(SPR_BULLET_BASE + i);
            } else {
                SetSprite(SPR_BULLET_BASE + i, TILE_BULLET, 0,
                          (u8)bullets[i].x, (u8)bullets[i].y, 2);
            }
        }
    }
}

/* ============================================================
 * Enemy management
 * ============================================================ */
void spawn_enemy(u8 type, s16 x, s16 y)
{
    u8 i;

    for (i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) {
            enemies[i].x = x;
            enemies[i].y = y;
            enemies[i].type = type;
            enemies[i].active = 1;
            enemies[i].timer = 0;
            enemies[i].vx = -ENEMY_SPEED;
            enemies[i].vy = 0;

            /* HP by type */
            if (type == 0) {
                enemies[i].hp = 1;
            } else if (type == 1) {
                enemies[i].hp = 1;
            } else {
                enemies[i].hp = 2;
            }
            break;
        }
    }
}

void update_enemies(void)
{
    u8 i;
    u8 tile;

    for (i = 0; i < MAX_ENEMIES; i++) {
        if (!enemies[i].active) {
            UnsetSprite(SPR_ENEMY_BASE + i);
            continue;
        }

        enemies[i].timer++;

        /* Movement patterns by type */
        switch (enemies[i].type) {
        case 0: /* grunt - straight left */
            enemies[i].x -= 1;
            break;

        case 1: /* wave - sine pattern */
            enemies[i].x -= 1;
            /* Approximate sine with a simple back-and-forth */
            if ((enemies[i].timer & 0x1F) < 16) {
                enemies[i].y += 1;
            } else {
                enemies[i].y -= 1;
            }
            break;

        case 2: /* dive - aims at player */
            enemies[i].x -= 1;
            if (enemies[i].y < player_y) {
                enemies[i].y += 1;
            } else if (enemies[i].y > player_y) {
                enemies[i].y -= 1;
            }
            break;
        }

        /* Off-screen removal */
        if (enemies[i].x < -8) {
            enemies[i].active = 0;
            UnsetSprite(SPR_ENEMY_BASE + i);
            continue;
        }

        /* Clamp to screen */
        if (enemies[i].y < 8) enemies[i].y = 8;
        if (enemies[i].y > 140) enemies[i].y = 140;

        /* Select tile by type */
        if (enemies[i].type == 0) {
            tile = TILE_ENEMY_GRUNT;
        } else if (enemies[i].type == 1) {
            tile = TILE_ENEMY_WAVE;
        } else {
            tile = TILE_ENEMY_DIVE;
        }

        SetSprite(SPR_ENEMY_BASE + i, tile, 0,
                  (u8)enemies[i].x, (u8)enemies[i].y, 3);
    }
}

/* ============================================================
 * Explosions
 * ============================================================ */
void spawn_explosion(s16 x, s16 y)
{
    u8 i;

    for (i = 0; i < MAX_EXPLOSIONS; i++) {
        if (!explosions[i].active) {
            explosions[i].x = x;
            explosions[i].y = y;
            explosions[i].frame = 0;
            explosions[i].timer = 0;
            explosions[i].active = 1;
            break;
        }
    }
}

void update_explosions(void)
{
    u8 i;
    u8 tile;

    for (i = 0; i < MAX_EXPLOSIONS; i++) {
        if (!explosions[i].active) {
            UnsetSprite(SPR_EXPL_BASE + i);
            continue;
        }

        explosions[i].timer++;
        if (explosions[i].timer >= EXPL_TICKS) {
            explosions[i].timer = 0;
            explosions[i].frame++;
            if (explosions[i].frame >= EXPL_FRAMES) {
                explosions[i].active = 0;
                UnsetSprite(SPR_EXPL_BASE + i);
                continue;
            }
        }

        tile = TILE_EXPLOSION_F1 + explosions[i].frame;
        SetSprite(SPR_EXPL_BASE + i, tile, 0,
                  (u8)explosions[i].x, (u8)explosions[i].y, 1);
    }
}

/* ============================================================
 * Powerups
 * ============================================================ */
void spawn_powerup(s16 x, s16 y, u8 type)
{
    u8 i;

    for (i = 0; i < MAX_POWERUPS; i++) {
        if (!powerups[i].active) {
            powerups[i].x = x;
            powerups[i].y = y;
            powerups[i].type = type;
            powerups[i].active = 1;
            break;
        }
    }
}

void update_powerups(void)
{
    u8 i;

    for (i = 0; i < MAX_POWERUPS; i++) {
        if (!powerups[i].active) {
            UnsetSprite(SPR_POWER_BASE + i);
            continue;
        }

        powerups[i].x -= POWERUP_SPEED;
        if (powerups[i].x < -8) {
            powerups[i].active = 0;
            UnsetSprite(SPR_POWER_BASE + i);
            continue;
        }

        SetSprite(SPR_POWER_BASE + i, TILE_POWERUP, 0,
                  (u8)powerups[i].x, (u8)powerups[i].y, 4);
    }
}

/* ============================================================
 * Collision detection
 * ============================================================ */
void check_collisions(void)
{
    u8 i, j;
    s16 dx, dy;

    /* Bullet vs enemy */
    for (i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) continue;
        for (j = 0; j < MAX_ENEMIES; j++) {
            if (!enemies[j].active) continue;

            dx = bullets[i].x - enemies[j].x;
            dy = bullets[i].y - enemies[j].y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;

            if (dx < 8 && dy < 8) {
                /* Hit! */
                bullets[i].active = 0;
                UnsetSprite(SPR_BULLET_BASE + i);

                enemies[j].hp--;
                if (enemies[j].hp == 0) {
                    spawn_explosion(enemies[j].x, enemies[j].y);
                    enemies[j].active = 0;
                    UnsetSprite(SPR_ENEMY_BASE + j);

                    /* Score by enemy type */
                    if (enemies[j].type == 0) {
                        score += 100;
                    } else if (enemies[j].type == 1) {
                        score += 200;
                    } else {
                        score += 300;
                    }

                    /* Maybe drop powerup */
                    if (enemies[j].type == 2) {
                        spawn_powerup(enemies[j].x, enemies[j].y,
                                      (u8)(frame_count % 3));
                    }
                }
                break;
            }
        }
    }

    /* Player vs enemy */
    if (invuln_timer == 0) {
        for (j = 0; j < MAX_ENEMIES; j++) {
            if (!enemies[j].active) continue;

            dx = player_x + 8 - enemies[j].x;
            dy = player_y + 4 - enemies[j].y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;

            if (dx < 10 && dy < 8) {
                kill_player();
                spawn_explosion(enemies[j].x, enemies[j].y);
                enemies[j].active = 0;
                UnsetSprite(SPR_ENEMY_BASE + j);
                break;
            }
        }
    }

    /* Player vs powerup */
    for (i = 0; i < MAX_POWERUPS; i++) {
        if (!powerups[i].active) continue;

        dx = player_x + 8 - powerups[i].x;
        dy = player_y + 4 - powerups[i].y;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;

        if (dx < 10 && dy < 8) {
            /* Collect powerup */
            if (powerups[i].type == 0) {
                /* Speed */
                if (player_speed < 4) player_speed++;
            } else {
                /* Weapon upgrade */
                if (player_power < 2) player_power++;
            }
            score += 50;
            powerups[i].active = 0;
            UnsetSprite(SPR_POWER_BASE + i);
        }
    }
}

/* ============================================================
 * Player death
 * ============================================================ */
void kill_player(void)
{
    spawn_explosion(player_x + 4, player_y + 4);
    player_lives--;
    player_power = 0;
    player_speed = PLAYER_SPEED;
    invuln_timer = 90; /* 1.5 seconds at 60fps */

    if (player_lives == 0) {
        game_state = STATE_DEAD;
    } else {
        /* Reset position */
        player_x = 20;
        player_y = 68;
    }
}

/* ============================================================
 * Draw ship (4 sprites for 2x2 tile, plus thrust)
 * ============================================================ */
void draw_ship(void)
{
    u16 base_tile;
    u8 visible;

    /* Flash when invulnerable */
    visible = 1;
    if (invuln_timer > 0 && (frame_count & 0x04)) {
        visible = 0;
    }

    /* Select frame */
    if (ship_frame == 1) {
        base_tile = SHIP_TILE_UP;
    } else if (ship_frame == 2) {
        base_tile = SHIP_TILE_DOWN;
    } else {
        base_tile = SHIP_TILE_LEVEL;
    }

    if (visible) {
        /* Top-left */
        SetSprite(SPR_SHIP_TL, base_tile, 1, (u8)player_x, (u8)player_y, 0);
        /* Top-right (chained) */
        SetSprite(SPR_SHIP_TR, base_tile + 1, 0, (u8)(player_x + 8), (u8)player_y, 0);
        /* Bottom-left (chained) */
        SetSprite(SPR_SHIP_BL, base_tile + 2, 0, (u8)player_x, (u8)(player_y + 8), 0);
        /* Bottom-right (chained) */
        SetSprite(SPR_SHIP_BR, base_tile + 3, 1, (u8)(player_x + 8), (u8)(player_y + 8), 0);

        /* Thrust flame */
        if ((thrust_anim & 0x04) != 0) {
            SetSprite(SPR_THRUST, TILE_THRUST_F1, 0, (u8)(player_x - 6), (u8)(player_y + 1), 1);
        } else {
            SetSprite(SPR_THRUST, TILE_THRUST_F2, 0, (u8)(player_x - 8), (u8)(player_y + 1), 1);
        }
    } else {
        UnsetSprite(SPR_SHIP_TL);
        UnsetSprite(SPR_SHIP_TR);
        UnsetSprite(SPR_SHIP_BL);
        UnsetSprite(SPR_SHIP_BR);
        UnsetSprite(SPR_THRUST);
    }
}

/* ============================================================
 * Level scrolling and terrain
 * ============================================================ */
void scroll_level(void)
{
    u8 new_col;
    u8 terrain;
    u8 top_h, bot_h;
    u8 y;

    /* Auto-scroll */
    scroll_x += scroll_speed;
    bg_scroll_x += 1; /* slower parallax */

    ShiftScroll(SCR_1_PLANE, (s16)scroll_x, 0);
    ShiftScroll(SCR_2_PLANE, (s16)(bg_scroll_x >> 1), 0);

    /* Draw new terrain column every 8 pixels */
    if ((scroll_x & 0x07) == 0) {
        new_col = (u8)((scroll_x >> 3) + TILE_W) & 0x1F; /* wrap in 32-col map */
        level_col = (scroll_x >> 3);

        if (level_col < LEVEL_COLS) {
            terrain = level1_terrain[level_col];
        } else {
            terrain = 0;
        }

        top_h = terrain & 0x0F;
        bot_h = (terrain >> 4) & 0x0F;

        /* Draw column: HUD in rows 0-1, playfield rows 2-18 */
        for (y = 2; y < TILE_H; y++) {
            if (y - 2 < top_h) {
                /* Top wall */
                if (y - 2 == top_h - 1) {
                    PutTile(SCR_1_PLANE, 0, new_col, y, TILE_WALL_TOP);
                } else {
                    PutTile(SCR_1_PLANE, 0, new_col, y, TILE_WALL_SOLID);
                }
            } else if ((u8)(TILE_H - 1 - y) < bot_h) {
                /* Bottom wall */
                if ((u8)(TILE_H - 1 - y) == bot_h - 1) {
                    PutTile(SCR_1_PLANE, 0, new_col, y, TILE_WALL_BOTTOM);
                } else {
                    PutTile(SCR_1_PLANE, 0, new_col, y, TILE_WALL_SOLID);
                }
            } else {
                /* Open space */
                PutTile(SCR_1_PLANE, 0, new_col, y, TILE_WALL_OPEN);
            }
        }

        /* Check enemy spawns */
        while (level1_spawns[spawn_index].col <= level_col &&
               level1_spawns[spawn_index].col != 255) {
            if (level1_spawns[spawn_index].col == level_col) {
                spawn_enemy(level1_spawns[spawn_index].type,
                            SCRN_W + 8,
                            (s16)level1_spawns[spawn_index].y);
            }
            spawn_index++;
        }

        /* Spawn boss when we reach BOSS_COL */
        if (level_col == BOSS_COL && !boss_active) {
            spawn_boss();
        }
    }

    /* Stop scrolling during boss fight */
    if (boss_active) {
        scroll_speed = 0;
    }
}

/* ============================================================
 * Boss - Station Defence Cannon
 * 3x3 tile sprite (9 hardware sprites), moves up/down,
 * fires at player. Uses enemy palette (pal 3).
 * ============================================================ */
void spawn_boss(void)
{
    boss_active = 1;
    boss_hp = BOSS_MAX_HP;
    boss_x = SCRN_W - 4;
    boss_y = 50;
    boss_phase = 0;
    boss_timer = 0;
    boss_fire_cd = 60;
    boss_hit_flash = 0;

    PrintString(SCR_1_PLANE, 1, 6, 9, "WARNING");
}

void update_boss(void)
{
    u8 i;
    s16 dx, dy;

    if (!boss_active) return;

    boss_timer++;

    /* Clear warning text after 90 frames */
    if (boss_timer == 90) {
        PrintString(SCR_1_PLANE, 1, 6, 9, "       ");
    }

    /* Slide in from right */
    if (boss_x > SCRN_W - 32) {
        boss_x -= 1;
        draw_boss();
        return;
    }

    /* Movement: bob up and down */
    if (boss_phase == 0) {
        boss_y += 1;
        if (boss_y > 100) boss_phase = 1;
    } else {
        boss_y -= 1;
        if (boss_y < 20) boss_phase = 0;
    }

    /* Boss fires at player */
    if (boss_fire_cd > 0) {
        boss_fire_cd--;
    } else {
        /* Spawn an enemy bullet (reuse enemy slot as projectile) */
        for (i = 0; i < MAX_ENEMIES; i++) {
            if (!enemies[i].active) {
                enemies[i].x = boss_x - 4;
                enemies[i].y = boss_y + 12;
                enemies[i].type = 0;
                enemies[i].hp = 1;
                enemies[i].active = 1;
                enemies[i].timer = 0;
                enemies[i].vx = -2;
                enemies[i].vy = 0;
                break;
            }
        }
        boss_fire_cd = 45;
    }

    /* Hit flash countdown */
    if (boss_hit_flash > 0) boss_hit_flash--;

    /* Check bullet vs boss */
    for (i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) continue;

        dx = bullets[i].x - boss_x;
        dy = bullets[i].y - (boss_y + 12);
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;

        if (dx < 16 && dy < 16) {
            bullets[i].active = 0;
            UnsetSprite(SPR_BULLET_BASE + i);
            boss_hp--;
            boss_hit_flash = 4;
            score += 10;

            if (boss_hp == 0) {
                /* Boss destroyed! */
                spawn_explosion(boss_x, boss_y + 4);
                spawn_explosion(boss_x + 8, boss_y + 12);
                spawn_explosion(boss_x, boss_y + 20);
                boss_active = 0;
                score += 5000;

                /* Hide boss sprites */
                {
                    u8 s;
                    for (s = 0; s < BOSS_W * BOSS_H; s++) {
                        UnsetSprite(SPR_BOSS_BASE + s);
                    }
                }

                game_state = STATE_COMPLETE;
                return;
            }
        }
    }

    /* Check player vs boss collision */
    if (invuln_timer == 0) {
        dx = player_x + 8 - (boss_x + 4);
        dy = player_y + 4 - (boss_y + 12);
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;

        if (dx < 14 && dy < 16) {
            kill_player();
        }
    }

    draw_boss();
}

void draw_boss(void)
{
    u8 tx, ty, spr_idx;
    u16 tile;
    u8 pal;

    if (!boss_active) return;

    /* Boss is a 3x3 grid of enemy_dive tiles (gives a big diamond shape)
       with grunt tiles on the edges for variety */
    pal = (boss_hit_flash > 0) ? 2 : 3;

    spr_idx = 0;
    for (ty = 0; ty < BOSS_H; ty++) {
        for (tx = 0; tx < BOSS_W; tx++) {
            /* Center tile is dive (diamond), edges are grunt (circle) */
            if (tx == 1 && ty == 1) {
                tile = TILE_ENEMY_DIVE;
            } else if (tx == 1 || ty == 1) {
                tile = TILE_ENEMY_WAVE;
            } else {
                tile = TILE_ENEMY_GRUNT;
            }

            SetSprite(SPR_BOSS_BASE + spr_idx, tile, 0,
                      (u8)(boss_x + tx * 8),
                      (u8)(boss_y + ty * 8), pal);
            spr_idx++;
        }
    }
}

void level_complete(void)
{
    u8 timer;

    /* Hide boss sprites */
    {
        u8 s;
        for (s = 0; s < BOSS_W * BOSS_H; s++) {
            UnsetSprite(SPR_BOSS_BASE + s);
        }
    }

    PrintString(SCR_1_PLANE, 1, 3, 8, "STAGE CLEAR!");
    PrintString(SCR_1_PLANE, 1, 4, 10, "WELL DONE");

    start_level();
    timer = 0;
    while (timer < 20) {
        WaitVsync();
        timer++;
//        init_palettes();
        update_hud();
    }

    /* Update high score */
    if (score > hiscore) {
        hiscore = score;
    }
}

/* ============================================================
 * Game over screen
 * ============================================================ */
void game_over_screen(void)
{
    u8 timer;

    /* Update high score */
    if (score > hiscore) {
        hiscore = score;
    }

    PrintString(SCR_1_PLANE, 1, 5, 9, "GAME OVER");
    timer = 0;

    while (timer < 180) { /* 3 seconds */
        WaitVsync();
        timer++;
    }

    PrintString(SCR_1_PLANE, 1, 3, 12, "PRESS START");

    while (1) {
        WaitVsync();
        joy = JOYPAD & 0x7F;
        if (joy & (J_A | J_OPTION)) {
            break;
        }
    }
}

/* ============================================================
 * Main entry point
 * ============================================================ */
void main(void)
{
    InitNGPC();

    hiscore = 0;

    while (1) {
        /* Title screen */
        title_screen();

        /* Start game */
        start_game();

        /* Game loop */
        while (game_state == STATE_PLAY) {
            WaitVsync();
            frame_count++;

            /* Read joypad */
            joy = JOYPAD & 0x7F;
            joy_edge = joy & ~joy_prev;
            joy_prev = joy;
            joy = JOYPAD & 0x7F;

            /* Pause */
            if (joy & J_OPTION) {
                if (game_state == STATE_PLAY) {
                    game_state = STATE_PAUSED;
                    PrintString(SCR_1_PLANE, 1, 6, 9, "PAUSED");
                    while (1) {
                        WaitVsync();
                        joy = JOYPAD & 0x7F;
                        joy_edge = joy & ~joy_prev;
                        joy_prev = joy;
                        joy = JOYPAD & 0x7F;
                        if (joy & J_OPTION) {
                            PrintString(SCR_1_PLANE, 1, 6, 9, "      ");
                            game_state = STATE_PLAY;
                            break;
                        }
                    }
                    continue;
                }
            }

            /* Re-set palettes each frame to prevent overwrite */
            init_palettes();

            /* Update game */
            update_player();
            update_bullets();
            update_enemies();
            update_explosions();
            update_powerups();
            check_collisions();
            scroll_level();
            update_boss();

            /* Draw */
            draw_ship();
            update_hud();
        }

        /* Level complete or game over */
        if (game_state == STATE_COMPLETE) {
            level_complete();
        } else {
            game_over_screen();
        }
    }
}
