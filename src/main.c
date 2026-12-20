/* main.c - QIX  (NGPC homebrew, cc900 C89)  Studio So Not Kansai
 *
 * Screen 160x152: HUD on SCR_2 rows 0-1; the field is a framebuffer of
 * 20x17 tiles (160x136 px) on SCR_1 rows 2-18, tiles 144..483.
 *
 * The backing store: g[68][80], one byte per NODE. A node is a 2x2 pixel
 * block; lines run node to node, so they are 1 px wide and can sit on any
 * even pixel. Everything (walking, drawing, closing, filling, the %, the
 * Qix bouncing) works on g; the framebuffer tiles are only ever rendered
 * FROM g (render_tile), a few per frame, so a fill sweeps in.
 *
 *   node values: OPEN, LINE (border + set lines), STIX / STIXS (the line
 *   being drawn, fast / slow), FAST / SLOW (claimed), MARK (flood temp)
 *
 * Closing a stix: flood from the Qix over OPEN nodes (scanline fill, small
 * stack); every OPEN node the Qix can't reach is enclosed and gets filled.
 * No "which side" guessing: any number of pockets fill at once.
 *
 * Controls: D-pad move along lines. Hold A + direction: draw FAST (blue).
 * Hold B + direction: draw SLOW (red, double points). Stop while drawing
 * and the fuse burns along your line. Option: pause.
 */
#define CARTHDR_IMPL
#include "carthdr.h"
#include "library.h"
#include "tiles.h"

#define NGPC_RGB(r,g,b) ((u16)((r)|((g)<<4)|((b)<<8)))
#define TILE_RAM_BASE   ((u16*)0xA000)

/* ---- framebuffer -------------------------------------------------------- */
#define FB_TILE_BASE    144
#define SPR_TILE_BASE   128u
#define FB_COLS         20
#define FB_ROWS         17
#define FB_SCR_TY       2

/* ---- the node grid ------------------------------------------------------ */
#define GW      80
#define GH      68
#define BL      2          /* border nodes: pixels 4..154 x 4..130 */
#define BR      77
#define BT      2
#define BB      65
#define N_OPEN  0
#define N_LINE  1
#define N_STIX  2
#define N_STIXS 3
#define N_FAST  4
#define N_SLOW  5
#define N_MARK  6
#define TOTAL_NODES ((u16)((BR - BL - 1) * (BB - BT - 1)))   /* interior: 74 x 62 */

static u8 g[GH][GW];

/* ---- game ------------------------------------------------------------- */
#define STATE_TITLE     0
#define STATE_LEVEL_IN  1
#define STATE_PLAY      2
#define STATE_DEAD      3
#define STATE_COMPLETE  4
#define STATE_GAMEOVER  5
#define STATE_PAUSE     6

#define PLAYER_LIVES    3
#define FILL_TARGET     75
#define MAX_LEVELS      10
#define MAX_STIX        640
#define MAX_SPARX       4
#define QN              10         /* lines in the Qix's trail */
#define FUSE_WAIT       24         /* frames stopped before the fuse lights */
#define RENDER_PER_FRAME 8         /* dirty tiles redrawn a frame (~5k cycles each) */

static u8  game_state, prev_state;
static u16 state_timer, frame_count;
static u8  level, pl_lives;
static u32 pl_score;
static u32 hi_score;                 /* best this session (RAM only: lost at power-off) */
static u16 claimed;
/* No '= 0xACE1' here: the startup never copies initialised data into RAM,
   so it would start at 0 on hardware, and a zero LFSR stays zero (the Qix
   then always picks the same way and parks in a corner).  Seeded in main()
   and re-mixed with the frame count when a game starts. */
static u16 lfsr_st;

static u16 rnd(void) {
    u16 b;
    b = (u16)(((lfsr_st >> 0) ^ (lfsr_st >> 2) ^ (lfsr_st >> 3) ^ (lfsr_st >> 5)) & 1u);
    lfsr_st = (u16)((lfsr_st >> 1) | (b << 15));
    return lfsr_st;
}
static s16 sabs(s16 v) { if (v < 0) return (s16)(0 - v); return v; }

/* ======================================================================
 * Rendering: node grid -> framebuffer pixels
 * ==================================================================== */
static u8 linelike(u8 v) { return (u8)(v == N_LINE || v == N_STIX || v == N_STIXS); }
static u8 fillcol(u8 v) {
    if (v == N_FAST) return 1;
    if (v == N_SLOW) return 2;
    return 0;
}
static u8 linecol(u8 a, u8 b) {          /* colour of a joint between two line nodes */
    if (a == N_STIX || b == N_STIX) return 1;
    if (a == N_STIXS || b == N_STIXS) return 2;
    return 3;
}
static u8 gat(s16 i, s16 j) {
    if (i < 0 || i >= GW || j < 0 || j >= GH) return N_OPEN;
    return g[j][i];
}

/* colour of one framebuffer pixel, from the grid */
static u8 pix(s16 x, s16 y) {
    s16 i, j;
    u8 a, b, c, d;
    i = (s16)(x >> 1); j = (s16)(y >> 1);
    a = g[j][i];
    if (!(x & 1) && !(y & 1)) {                    /* the node itself */
        if (a == N_LINE) return 3;
        if (a == N_STIX) return 1;
        if (a == N_STIXS) return 2;
        return fillcol(a);
    }
    if (!linelike(a)) return fillcol(a);
    b = gat((s16)(i + 1), j);
    c = gat(i, (s16)(j + 1));
    if ((x & 1) && !(y & 1)) {                     /* joint to the right */
        if (linelike(b)) return linecol(a, b);
        if (fillcol(b)) return fillcol(b);         /* no line that way: it's the ground there */
        if (fillcol(c)) return fillcol(c);
        return fillcol(gat(i, (s16)(j - 1)));
    }
    if (!(x & 1) && (y & 1)) {                     /* joint below */
        if (linelike(c)) return linecol(a, c);
        if (fillcol(c)) return fillcol(c);
        if (fillcol(b)) return fillcol(b);
        return fillcol(gat((s16)(i - 1), j));
    }
    d = gat((s16)(i + 1), (s16)(j + 1));            /* the corner between */
    if (fillcol(d)) return fillcol(d);
    if (fillcol(c)) return fillcol(c);
    return fillcol(b);
}

static void render_tile(u8 tx, u8 ty) {
    u16 *tr;
    u16 w;
    s16 x0, y0, x, y;
    u8 r, c;
    tr = TILE_RAM_BASE + (u16)(FB_TILE_BASE + (u16)ty * FB_COLS + tx) * 8u;
    x0 = (s16)(tx << 3); y0 = (s16)(ty << 3);
    for (r = 0; r < 8; r++) {
        w = 0;
        y = (s16)(y0 + r);
        for (c = 0; c < 8; c++) {
            x = (s16)(x0 + c);
            w = (u16)((w << 2) | pix(x, y));
        }
        tr[r] = w;
    }
}

/* one pixel straight into tile RAM (the Qix and its erase) */
static void put_px(s16 x, s16 y, u8 col) {
    u16 *tr;
    u8 sh;
    if (x < 0 || x >= FB_COLS * 8 || y < 0 || y >= FB_ROWS * 8) return;
    tr = TILE_RAM_BASE + (u16)(FB_TILE_BASE + (u16)(y >> 3) * FB_COLS + (u16)(x >> 3)) * 8u + (u16)(y & 7);
    sh = (u8)(14 - ((x & 7) << 1));
    *tr = (u16)((*tr & (u16)~(3u << sh)) | ((u16)col << sh));
}

/* dirty tiles, redrawn a few a frame */
static u8 dirty[FB_ROWS][FB_COLS];
static u16 n_dirty;
static void mark_node(s16 i, s16 j) {
    u8 tx, ty;
    s16 di, dj;
    /* a node's joints reach into the tiles left of and above it */
    for (dj = -1; dj <= 0; dj++)
        for (di = -1; di <= 0; di++) {
            s16 ii = (s16)(i + di), jj = (s16)(j + dj);
            if (ii < 0 || jj < 0) continue;
            tx = (u8)(ii >> 2); ty = (u8)(jj >> 2);
            if (tx < FB_COLS && ty < FB_ROWS && !dirty[ty][tx]) { dirty[ty][tx] = 1; n_dirty++; }
        }
}
static void render_now(s16 i, s16 j) {      /* a stix step: show it this frame */
    s16 di, dj;
    for (dj = -1; dj <= 0; dj++)
        for (di = -1; di <= 0; di++) {
            s16 ii = (s16)(i + di), jj = (s16)(j + dj);
            if (ii < 0 || jj < 0) continue;
            render_tile((u8)(ii >> 2), (u8)(jj >> 2));
        }
}
static void render_some(u16 n) {
    static u8 sx, sy;
    u16 looked;
    looked = 0;
    while (n && n_dirty && looked < (u16)(FB_ROWS * FB_COLS)) {
        if (dirty[sy][sx]) { render_tile(sx, sy); dirty[sy][sx] = 0; n_dirty--; n--; }
        sx++;
        if (sx >= FB_COLS) { sx = 0; sy++; if (sy >= FB_ROWS) sy = 0; }
        looked++;
    }
}
static void render_all(void) {
    u8 tx, ty;
    for (ty = 0; ty < FB_ROWS; ty++)
        for (tx = 0; tx < FB_COLS; tx++) { render_tile(tx, ty); dirty[ty][tx] = 0; }
    n_dirty = 0;
}

static void fb_place_tiles(void) {
    u8 tx, ty;
    for (ty = 0; ty < FB_ROWS; ty++)
        for (tx = 0; tx < FB_COLS; tx++)
            PutTile(SCR_1_PLANE, 0, tx, (u8)(ty + FB_SCR_TY), (u16)(FB_TILE_BASE + (u16)ty * FB_COLS + tx));
}

/* ======================================================================
 * Grid set-up and queries
 * ==================================================================== */
static void grid_reset(void) {
    s16 i, j;
    for (j = 0; j < GH; j++)
        for (i = 0; i < GW; i++) {
            if (i < BL || i > BR || j < BT || j > BB) g[j][i] = N_MARK;       /* outside: black, never open */
            else if (i == BL || i == BR || j == BT || j == BB) g[j][i] = N_LINE;
            else g[j][i] = N_OPEN;
        }
    claimed = 0;
}

/* a line you can walk: a set line with open ground beside it (8 ways) */
static u8 walkable(s16 i, s16 j) {
    s16 di, dj;
    if (gat(i, j) != N_LINE) return 0;
    for (dj = -1; dj <= 1; dj++)
        for (di = -1; di <= 1; di++)
            if (gat((s16)(i + di), (s16)(j + dj)) == N_OPEN) return 1;
    return 0;
}

/* ======================================================================
 * HUD
 * ==================================================================== */
static void draw_hud(void) {
    u16 pct;
    pct = (u16)((u32)claimed * 100UL / TOTAL_NODES);
    PrintString(SCR_2_PLANE, 0, 0, 0, "SC");
    if (pl_score > 65535UL) PrintNumber(SCR_2_PLANE, 0, 3, 0, 65535u, 5);
    else PrintNumber(SCR_2_PLANE, 0, 3, 0, (u16)pl_score, 5);
    PrintString(SCR_2_PLANE, 0, 10, 0, "L");
    PrintNumber(SCR_2_PLANE, 0, 11, 0, (u16)level, 2);
    PrintString(SCR_2_PLANE, 0, 15, 0, "x");
    PrintNumber(SCR_2_PLANE, 0, 16, 0, (u16)pl_lives, 1);
    PrintNumber(SCR_2_PLANE, 0, 0, 1, pct, 2);
    PrintString(SCR_2_PLANE, 0, 2, 1, "%  GOAL 75%");
}

/* ======================================================================
 * Sound: the library's Z80 driver, like La Catrina (the original wrote to
 * 0x8070-0x807C, which are not sound registers, so it was always silent).
 * Table const (it lives in ROM; a non-const table would be all zeros),
 * channels 1 and 2, and at most one PlaySound a frame (one mailbox).
 * ==================================================================== */
static const SOUNDEFFECT qsnd[4] = {
 /*        Ch Len Rpt  Tone   Step  TSpd OWB  TLo    THi   Vol VS VSpd OWB VLo VHi */
 /*1 START */ { 1,40, 0, 0x0120,0x0010,2,1, 0x0120,0x01A0, 14,1,2,0,0,15 },
 /*2 DRAW  */ { 2, 4, 0, 0x0060,0x0004,1,1, 0x0060,0x0070, 10,3,1,0,0,15 },
 /*3 CLEAR */ { 1,40, 0, 0x0100,0x0010,2,1, 0x0100,0x0150, 15,1,2,0,0,15 },
 /*4 DEATH */ { 1,48, 0, 0x0200,0x0010,2,0, 0x0200,0x0380, 15,1,3,0,0,15 }
};
static u8  snd_mode, snd_req;
static u16 snd_tick;
static void sound_init(void) {
    InstallSoundDriver();
    InstallSounds(qsnd, 4);
    snd_mode = 0u; snd_req = 0u; snd_tick = 0u;
}
/* 0 = stop (effects die away on their own), 1..4 = the effects above;
   2 (drawing) repeats every 8 frames while held */
static void play_sound(u8 m) {
    snd_mode = m; snd_tick = 0u;
    if (m) snd_req = m;
}
static void update_sound(void) {
    snd_tick++;
    if (snd_mode == 2u && (snd_tick & 7u) == 0u) snd_req = 2u;
    if (snd_req) { PlaySound(snd_req); snd_req = 0u; }
}

/* ======================================================================
 * The Qix: a bundle of QN lines, the newest drawn and the oldest erased
 * every other frame; its two ends bounce off anything that isn't open
 * ==================================================================== */
static s16 qx1[QN], qy1[QN], qx2[QN], qy2[QN];
static u8  qcol[QN];
static u8  q_head, q_n;
static s16 ax, ay, bx, by, avx, avy, bvx, bvy;
static u8  qix_hit;

static u8 open_px(s16 x, s16 y) {
    if (x < 0 || y < 0 || x >= GW * 2 || y >= GH * 2) return 0;
    return (u8)(g[y >> 1][x >> 1] == N_OPEN);
}

/* draw (col 1..3) or erase (col 0) one Qix line; drawing reports stix hits */
static void qix_line(s16 x0, s16 y0, s16 x1, s16 y1, u8 col) {
    s16 dx, dy, sx, sy, err, e2;
    u8 v;
    dx = sabs((s16)(x1 - x0)); dy = sabs((s16)(y1 - y0));
    sx = 1; if (x1 < x0) sx = -1;
    sy = 1; if (y1 < y0) sy = -1;
    err = (s16)(dx - dy);
    for (;;) {
        if (x0 >= 0 && y0 >= 0 && x0 < GW * 2 && y0 < GH * 2) {
            v = g[y0 >> 1][x0 >> 1];
            if (v == N_OPEN) put_px(x0, y0, col);
            else if (col && (v == N_STIX || v == N_STIXS)) qix_hit = 1;
        }
        if (x0 == x1 && y0 == y1) break;
        e2 = (s16)(err + err);
        if (e2 > -dy) { err = (s16)(err - dy); x0 = (s16)(x0 + sx); }
        if (e2 < dx) { err = (s16)(err + dx); y0 = (s16)(y0 + sy); }
    }
}

static void bounce(s16 *x, s16 *y, s16 *vx, s16 *vy) {
    s16 nx, ny;
    nx = (s16)(*x + *vx);
    if (!open_px(nx, *y)) { *vx = (s16)(0 - *vx); nx = (s16)(*x + *vx); if (!open_px(nx, *y)) nx = *x; }
    ny = (s16)(*y + *vy);
    if (!open_px(nx, ny)) { *vy = (s16)(0 - *vy); ny = (s16)(*y + *vy); if (!open_px(nx, ny)) ny = *y; }
    *x = nx; *y = ny;
}

static s16 rvel(u8 lim) {
    s16 v;
    v = (s16)(1 + (rnd() % (u16)lim));
    if (rnd() & 1u) v = (s16)(0 - v);
    return v;
}

static void qix_reset(void) {
    u8 k;
    ax = 70; ay = 60; bx = 90; by = 74;
    avx = rvel(3); avy = rvel(3); bvx = rvel(3); bvy = rvel(3);
    for (k = 0; k < QN; k++) { qx1[k] = ax; qy1[k] = ay; qx2[k] = bx; qy2[k] = by; qcol[k] = 0; }
    q_head = 0; q_n = 0;
}

static void qix_step(void) {
    u8 lim, k;
    s16 dx, dy;
    lim = 3;
    if (level > 3) lim = 4;
    /* erase the oldest */
    k = q_head;
    if (q_n >= QN) qix_line(qx1[k], qy1[k], qx2[k], qy2[k], 0);
    /* wander: new speeds now and then, ends kept within reach of each other */
    if ((rnd() & 31u) == 0) { avx = rvel(lim); avy = rvel(lim); }
    if ((rnd() & 31u) == 0) { bvx = rvel(lim); bvy = rvel(lim); }
    dx = (s16)(bx - ax); dy = (s16)(by - ay);
    if (dx > 34) bvx = (s16)(0 - sabs(bvx)); if (dx < -34) bvx = sabs(bvx);
    if (dy > 34) bvy = (s16)(0 - sabs(bvy)); if (dy < -34) bvy = sabs(bvy);
    bounce(&ax, &ay, &avx, &avy);
    bounce(&bx, &by, &bvx, &bvy);
    qx1[k] = ax; qy1[k] = ay; qx2[k] = bx; qy2[k] = by;
    qcol[k] = (u8)(1 + ((frame_count >> 3) % 3u));
    qix_line(ax, ay, bx, by, qcol[k]);
    q_head++; if (q_head >= QN) q_head = 0;
    if (q_n < QN) q_n++;
}

/* redraw the trail after the field under it was re-rendered */
static void qix_redraw(void) {
    u8 k;
    for (k = 0; k < q_n; k++) qix_line(qx1[k], qy1[k], qx2[k], qy2[k], qcol[k]);
}

/* is the player (drawing, at pixel px,py) touched by any Qix line */
static u8 qix_near_px(s16 px, s16 py) {
    u8 k;
    s16 x0, y0, x1, y1, t, dx, dy;
    for (k = 0; k < q_n; k++) {
        x0 = qx1[k]; y0 = qy1[k]; x1 = qx2[k]; y1 = qy2[k];
        /* box test, then a coarse distance along the line (8 samples) */
        for (t = 0; t <= 8; t++) {
            /* x0 + (x1-x0)*t/8 without a signed divide: bias by +256 */
            dx = (s16)(x0 + (s16)(((u16)(x1 - x0 + 256) * (u16)t) >> 3) - (s16)(t << 5) - px);
            dy = (s16)(y0 + (s16)(((u16)(y1 - y0 + 256) * (u16)t) >> 3) - (s16)(t << 5) - py);
            if (sabs(dx) <= 2 && sabs(dy) <= 2) return 1;
        }
    }
    return 0;
}

/* ======================================================================
 * The player and the stix
 * ==================================================================== */
static s16 pi_, pj_;                 /* player node */
static u8  pl_draw;                  /* 0 walking, N_STIX fast, N_STIXS slow */
static u8  pl_gate, pl_frame, pl_anim, pl_dead_timer;
static u8  st_i[MAX_STIX], st_j[MAX_STIX];
static u16 st_len;
static u8  st_slow;                  /* every node drawn slow */
static u16 fuse_i;
static u8  fuse_wait, fuse_gate;

static void stix_clear(void) {
    u16 k;
    for (k = 0; k < st_len; k++) {
        if (k == 0) continue;                          /* node 0 is the line you left */
        g[st_j[k]][st_i[k]] = N_OPEN;
        mark_node(st_i[k], st_j[k]);
    }
    if (st_len) { pi_ = st_i[0]; pj_ = st_j[0]; }
    st_len = 0; pl_draw = 0; fuse_i = 0; fuse_wait = 0;
}

/* may the stix step onto (i,j): open, and not touching your own line
   except where you came from (no zero-width pockets, no crossing) */
static u8 stix_ok(s16 i, s16 j) {
    s16 d;
    static const s8 ox[4] = {1, -1, 0, 0}, oy[4] = {0, 0, 1, -1};
    if (gat(i, j) != N_OPEN) return 0;
    for (d = 0; d < 4; d++) {
        s16 ni = (s16)(i + ox[d]), nj = (s16)(j + oy[d]);
        u8 v;
        if (ni == pi_ && nj == pj_) continue;
        v = gat(ni, nj);
        if (v == N_STIX || v == N_STIXS) return 0;
    }
    return 1;
}

/* ---- fill ------------------------------------------------------------ */
#define FSTK 384
static u8 fs_x[FSTK], fs_y[FSTK];
static u16 fs_n;
static u8 fs_over;

static void fpush(s16 x, s16 y) {
    if (fs_n >= FSTK) { fs_over = 1; return; }
    fs_x[fs_n] = (u8)x; fs_y[fs_n] = (u8)y; fs_n++;
}

/* scanline flood: OPEN -> MARK from a seed */
static void flood_mark(s16 sx, s16 sy) {
    s16 x, y, xl, xr, ny, k;
    u8 in;
    fs_n = 0;
    fpush(sx, sy);
    while (fs_n) {
        fs_n--;
        x = fs_x[fs_n]; y = fs_y[fs_n];
        if (g[y][x] != N_OPEN) continue;
        xl = x; while (g[y][xl - 1] == N_OPEN) xl--;
        xr = x; while (g[y][xr + 1] == N_OPEN) xr++;
        for (x = xl; x <= xr; x++) g[y][x] = N_MARK;
        for (k = 0; k < 2; k++) {
            ny = (s16)(y - 1 + k * 2);
            in = 0;
            for (x = xl; x <= xr; x++) {
                if (g[ny][x] == N_OPEN) { if (!in) { fpush(x, ny); in = 1; } }
                else in = 0;
            }
        }
    }
}

static void mark_from(s16 px, s16 py) {
    s16 i, j;
    i = (s16)(px >> 1); j = (s16)(py >> 1);
    if (gat(i, j) == N_OPEN) flood_mark(i, j);
}

/* how many of a node's 4 neighbours the Qix can reach */
static u8 mark_deg(s16 i, s16 j) {
    u8 n;
    n = 0;
    if (g[j][i - 1] == N_MARK) n++;
    if (g[j][i + 1] == N_MARK) n++;
    if (g[j - 1][i] == N_MARK) n++;
    if (g[j + 1][i] == N_MARK) n++;
    return n;
}

/* A 1-node-wide dead end off the Qix's side (a panhandle between your new
   line and an old one) floods as "reachable", but the Qix can't fit in it,
   so it was left as an unfilled sliver. Peel such dead ends back from their
   tips (a node with at most one reachable neighbour) and they get filled
   with the rest. Corridors open at both ends keep two neighbours and stay. */
static void prune_slivers(void) {
    s16 i, j, x, y;
    do {
        fs_n = 0; fs_over = 0;
        for (j = (s16)(BT + 1); j < BB; j++)
            for (i = (s16)(BL + 1); i < BR; i++)
                if (g[j][i] == N_MARK && mark_deg(i, j) <= 1) fpush(i, j);
        while (fs_n) {
            fs_n--;
            x = fs_x[fs_n]; y = fs_y[fs_n];
            if (g[y][x] != N_MARK || mark_deg(x, y) > 1) continue;
            g[y][x] = N_OPEN;                     /* not the Qix's after all: fill it */
            if (g[y][x - 1] == N_MARK) fpush((s16)(x - 1), y);
            if (g[y][x + 1] == N_MARK) fpush((s16)(x + 1), y);
            if (g[y - 1][x] == N_MARK) fpush(x, (s16)(y - 1));
            if (g[y + 1][x] == N_MARK) fpush(x, (s16)(y + 1));
        }
    } while (fs_over);
}

static void close_stix(void) {
    s16 i, j;
    u16 k, got;
    u8 fill, again;
    s16 mi, ma, mj, mb;
    /* the stix becomes set line */
    for (k = 1; k < st_len; k++) g[st_j[k]][st_i[k]] = N_LINE;
    /* everything the Qix can reach: MARK (both ends, and the trail's) */
    fs_over = 0;
    mark_from(ax, ay); mark_from(bx, by);
    for (k = 0; k < q_n; k++) { mark_from(qx1[k], qy1[k]); mark_from(qx2[k], qy2[k]); }
    /* the stack overflowed? grow the marked region until it stops */
    while (fs_over) {
        fs_over = 0; again = 0;
        for (j = (s16)(BT + 1); j < BB; j++)
            for (i = (s16)(BL + 1); i < BR; i++)
                if (g[j][i] == N_OPEN && (g[j][i - 1] == N_MARK || g[j][i + 1] == N_MARK || g[j - 1][i] == N_MARK || g[j + 1][i] == N_MARK)) {
                    flood_mark(i, j); again = 1;
                }
        if (!again) break;
    }
    prune_slivers();
    /* the rest is yours */
    fill = N_FAST;
    if (st_slow) fill = N_SLOW;
    got = 0;
    mi = GW; ma = 0; mj = GH; mb = 0;
    for (k = 0; k < st_len; k++) {
        if (st_i[k] < mi) mi = st_i[k]; if (st_i[k] > ma) ma = st_i[k];
        if (st_j[k] < mj) mj = st_j[k]; if (st_j[k] > mb) mb = st_j[k];
    }
    for (j = (s16)(BT + 1); j < BB; j++)
        for (i = (s16)(BL + 1); i < BR; i++) {
            if (g[j][i] == N_OPEN) {
                g[j][i] = fill; got++;
                if (i < mi) mi = i; if (i > ma) ma = i;
                if (j < mj) mj = j; if (j > mb) mb = j;
            }
            else if (g[j][i] == N_MARK) g[j][i] = N_OPEN;
        }
    claimed = (u16)(claimed + got + (st_len - 2));        /* the fill and the new line */
    if (st_slow) pl_score += (u32)got * 2UL * level; else pl_score += (u32)got * level;
    /* redraw what changed (a batch a frame: the fill sweeps in) */
    mi = (s16)((mi - 1) >> 2); ma = (s16)(ma >> 2); mj = (s16)((mj - 1) >> 2); mb = (s16)(mb >> 2);
    if (mi < 0) mi = 0; if (mj < 0) mj = 0;
    if (ma >= FB_COLS) ma = FB_COLS - 1; if (mb >= FB_ROWS) mb = FB_ROWS - 1;
    for (j = mj; j <= mb; j++)
        for (i = mi; i <= ma; i++) if (!dirty[j][i]) { dirty[j][i] = 1; n_dirty++; }
    st_len = 0; pl_draw = 0; fuse_i = 0; fuse_wait = 0;
    play_sound(3);
}

/* ---- the fuse: stop while drawing and it burns toward you ------------- */
static u8 fuse_tick(u8 moved) {
    if (!pl_draw || st_len < 2) return 0;
    if (moved) { fuse_wait = 0; fuse_i = 0; return 0; }
    if (fuse_wait < FUSE_WAIT) { fuse_wait++; return 0; }
    fuse_gate++;
    if (fuse_gate >= 3) { fuse_gate = 0; fuse_i++; }
    return (u8)(fuse_i + 1 >= st_len);
}

/* ======================================================================
 * Sparx: run the open lines, one left-handed and one right-handed
 * ==================================================================== */
static s16 sp_i[MAX_SPARX], sp_j[MAX_SPARX];
static s8  sp_dx[MAX_SPARX], sp_dy[MAX_SPARX];
static u8  sp_on[MAX_SPARX], sp_hand[MAX_SPARX], sp_gate[MAX_SPARX], sp_frame;

static u8 n_sparx(void) {
    if (level <= 2) return 2;
    if (level <= 5) return 3;
    return 4;
}
static void sparx_reset(void) {
    u8 k, n;
    n = n_sparx();
    for (k = 0; k < MAX_SPARX; k++) {
        sp_on[k] = (u8)(k < n);
        sp_j[k] = BT;
        sp_i[k] = (s16)((BL + BR) / 2);
        sp_hand[k] = (u8)(k & 1);
        sp_dy[k] = 0;
        if (k & 1) sp_dx[k] = 1; else sp_dx[k] = -1;
        sp_gate[k] = (u8)(k * 2);
    }
}
static void sparx_move(void) {
    u8 k, t, rate;
    s8 dx, dy, cx, cy;
    rate = 3;
    if (level > 4) rate = 2;
    sp_frame++;
    for (k = 0; k < MAX_SPARX; k++) {
        if (!sp_on[k]) continue;
        sp_gate[k]++;
        if (sp_gate[k] < rate) continue;
        sp_gate[k] = 0;
        dx = sp_dx[k]; dy = sp_dy[k];
        /* left hand on the wall: left, straight, right, back (mirrored for right-handers) */
        for (t = 0; t < 4; t++) {
            if (t == 0) { cx = dy; cy = (s8)(0 - dx); }
            else if (t == 1) { cx = dx; cy = dy; }
            else if (t == 2) { cx = (s8)(0 - dy); cy = dx; }
            else { cx = (s8)(0 - dx); cy = (s8)(0 - dy); }
            if (sp_hand[k] && (t == 0 || t == 2)) { cx = (s8)(0 - cx); cy = (s8)(0 - cy); }
            if (walkable((s16)(sp_i[k] + cx), (s16)(sp_j[k] + cy))) {
                sp_i[k] = (s16)(sp_i[k] + cx); sp_j[k] = (s16)(sp_j[k] + cy);
                sp_dx[k] = cx; sp_dy[k] = cy;
                break;
            }
        }
        if (!walkable(sp_i[k], sp_j[k])) {            /* stranded by a fill: hop to the border */
            sp_i[k] = (s16)((BL + BR) / 2); sp_j[k] = BT;
        }
    }
}
static u8 sparx_hit(void) {
    u8 k;
    for (k = 0; k < MAX_SPARX; k++)
        if (sp_on[k] && sabs((s16)(sp_i[k] - pi_)) + sabs((s16)(sp_j[k] - pj_)) <= 1) return 1;
    return 0;
}

/* ======================================================================
 * Sprites, palettes, level flow
 * ==================================================================== */
static void spr_at(u8 n, u16 tile, s16 i, s16 j, u8 pal) {
    SetSprite(n, tile, 0, (u8)((i << 1) - 4), (u8)((j << 1) + FB_SCR_TY * 8 - 4), pal);
}
static void draw_sprites(void) {
    u8 k;
    spr_at(0, (u16)(SPR_TILE_BASE + pl_frame), pi_, pj_, 0);
    for (k = 0; k < MAX_SPARX; k++) {
        if (sp_on[k]) spr_at((u8)(1 + k), (u16)(SPR_TILE_BASE + 4 + ((sp_frame >> 2) & 3)), sp_i[k], sp_j[k], 1);
        else UnsetSprite((u8)(1 + k));
    }
    if (pl_draw && fuse_wait >= FUSE_WAIT && fuse_i < st_len)
        spr_at(6, (u16)(SPR_TILE_BASE + 4 + (frame_count & 3)), st_i[fuse_i], st_j[fuse_i], 1);
    else UnsetSprite(6);
}
static void sprites_off(void) {
    u8 k;
    for (k = 0; k < 8; k++) UnsetSprite(k);
}

static void init_palettes(void) {
    SetBackgroundColour(NGPC_RGB(0, 0, 0));
    /* the field: black, fast fill blue, slow fill red-brown, lines white */
    SetPalette(SCR_1_PLANE, 0, NGPC_RGB(0, 0, 0), NGPC_RGB(2, 5, 13), NGPC_RGB(11, 4, 2), NGPC_RGB(15, 15, 15));
    SetPalette(SCR_2_PLANE, 0, NGPC_RGB(0, 0, 0), NGPC_RGB(15, 15, 15), NGPC_RGB(12, 12, 0), NGPC_RGB(15, 15, 15));
    SetPalette(SPRITE_PLANE, 0, NGPC_RGB(0, 0, 0), NGPC_RGB(0, 8, 15), NGPC_RGB(5, 13, 15), NGPC_RGB(15, 15, 15));
    SetPalette(SPRITE_PLANE, 1, NGPC_RGB(0, 0, 0), NGPC_RGB(15, 3, 0), NGPC_RGB(15, 10, 0), NGPC_RGB(15, 15, 6));
}

static void install_spark_tiles(void) {
    u16 i;
    u16 *dst;
    dst = TILE_RAM_BASE + (u16)(SPR_TILE_BASE * 8u);
    for (i = 0; i < (u16)(8u * 8u); i++) dst[i] = qix_tiles[(u16)(TILE_SPARK_F1 * 8u) + i];
}

static void screen_blank(void) {
    u8 tx, ty;
    for (ty = 0; ty < 19u; ty++)
        for (tx = 0; tx < 20u; tx++) {
            PutTile(SCR_1_PLANE, 0, tx, ty, 0);
            PutTile(SCR_2_PLANE, 0, tx, ty, 0);
        }
}

static void hud_clear(void) {
    u8 tx;
    for (tx = 0; tx < 20u; tx++) { PutTile(SCR_2_PLANE, 0, tx, 0, ' '); PutTile(SCR_2_PLANE, 0, tx, 1, ' '); }
}

static void init_level(void) {
    /* a new game: mix the player's timing into the random seed */
    if (level == 1u) lfsr_st = (u16)(lfsr_st ^ frame_count ^ (u16)(frame_count << 7));
    if (lfsr_st == 0u) lfsr_st = 0xACE1u;
    install_spark_tiles();
    screen_blank();
    hud_clear();
    grid_reset();
    render_all();
    fb_place_tiles();
    pi_ = (s16)((BL + BR) / 2); pj_ = BB;           /* bottom middle, like the arcade */
    pl_draw = 0; st_len = 0; st_slow = 0; fuse_i = 0; fuse_wait = 0;
    pl_gate = 0; pl_frame = 0; pl_anim = 0; pl_dead_timer = 0;
    qix_reset();
    sparx_reset();
    draw_hud();
    play_sound(1);
}

static void lose_life(void) {
    if (pl_lives) pl_lives--;
    pl_dead_timer = 70;
    game_state = STATE_DEAD;
    play_sound(4);
}

/* ======================================================================
 * Play
 * ==================================================================== */
static void update_play(void) {
    u8 joy, want, a, b, moved, drawing, rate, k;
    s16 ni, nj, di, dj;
    static const u8 dirs[4] = {J_UP, J_DOWN, J_LEFT, J_RIGHT};
    static const s8 ddx[4] = {0, 0, -1, 1}, ddy[4] = {-1, 1, 0, 0};

    joy = (u8)(JOYPAD & 0x7Fu);
    if (joy & J_OPTION) { if (!(prev_state & 0x80)) { game_state = STATE_PAUSE; prev_state = 0x80; PrintString(SCR_2_PLANE, 0, 12, 1, "PAUSE"); return; } }
    else prev_state = 0;
    a = (u8)(joy & J_A);
    b = (u8)(joy & J_B);
    drawing = (u8)(a || b);

    pl_anim++; if (pl_anim >= 6u) { pl_anim = 0u; pl_frame = (u8)((pl_frame + 1u) & 3u); }

    /* speed: walking and fast draw a node every other frame, slow every 4th */
    rate = 2;
    if (pl_draw == N_STIXS || (!pl_draw && b && !a)) rate = 4;
    moved = 0;
    pl_gate++;
    if (pl_gate >= rate) {
        pl_gate = 0;
        for (k = 0; k < 4 && !moved; k++) {
            if (!(joy & dirs[k])) continue;
            di = ddx[k]; dj = ddy[k];
            ni = (s16)(pi_ + di); nj = (s16)(pj_ + dj);
            if (!pl_draw) {
                if (walkable(ni, nj)) { pi_ = ni; pj_ = nj; moved = 1; }
                else if (drawing && stix_ok(ni, nj) && walkable(pi_, pj_)) {
                    /* off the line: start a stix */
                    pl_draw = N_STIX;
                    if (b && !a) pl_draw = N_STIXS;
                    st_slow = (u8)(pl_draw == N_STIXS);
                    st_i[0] = (u8)pi_; st_j[0] = (u8)pj_; st_len = 1;
                    fuse_i = 0; fuse_wait = 0;
                    want = pl_draw;
                    pi_ = ni; pj_ = nj;
                    g[nj][ni] = want;
                    st_i[st_len] = (u8)ni; st_j[st_len] = (u8)nj; st_len++;
                    render_now(ni, nj);
                    moved = 1;
                    play_sound(2);
                }
            } else if (drawing) {
                if (gat(ni, nj) == N_LINE && st_len >= 2) {
                    /* back onto a line: close it */
                    pi_ = ni; pj_ = nj;
                    st_i[st_len] = (u8)ni; st_j[st_len] = (u8)nj; st_len++;
                    close_stix();
                    moved = 1;
                } else if (stix_ok(ni, nj) && st_len < MAX_STIX - 1) {
                    want = N_STIX;
                    if (b && !a) want = N_STIXS;
                    if (want == N_STIX) st_slow = 0;
                    pi_ = ni; pj_ = nj;
                    g[nj][ni] = want;
                    pl_draw = want;
                    st_i[st_len] = (u8)ni; st_j[st_len] = (u8)nj; st_len++;
                    render_now(ni, nj);
                    moved = 1;
                }
            }
        }
    } else if (pl_draw && drawing && (joy & (J_UP | J_DOWN | J_LEFT | J_RIGHT))) moved = 1;   /* moving, between steps */

    /* the fuse */
    if (fuse_tick(moved)) { stix_clear(); lose_life(); return; }

    /* the Qix: every other frame */
    if (frame_count & 1u) {
        qix_hit = 0;
        qix_step();
        if (qix_hit) { stix_clear(); lose_life(); return; }
    }
    if (pl_draw && qix_near_px((s16)(pi_ << 1), (s16)(pj_ << 1))) { stix_clear(); lose_life(); return; }

    sparx_move();
    if (sparx_hit()) { stix_clear(); lose_life(); return; }

    /* after a fill: a few tiles a frame, then the Qix back on top */
    if (n_dirty) {
        render_some(RENDER_PER_FRAME);
        if (!n_dirty) qix_redraw();
        if (!n_dirty) {
            draw_hud();
            if ((u16)((u32)claimed * 100UL / TOTAL_NODES) >= FILL_TARGET) {
                game_state = STATE_COMPLETE; state_timer = 150u; play_sound(3);
                pl_score += 1000UL * level;
            }
        }
    }
    if (!pl_draw && snd_mode == 2u) play_sound(0);
    update_sound();
    draw_sprites();
}

/* ======================================================================
 * Other states
 * ==================================================================== */
static void draw_title(void) {
    install_spark_tiles();
    screen_blank();
    grid_reset();
    render_all();
    fb_place_tiles();
    qix_reset();
    sprites_off();
    hud_clear();
    PrintString(SCR_2_PLANE, 0, 8, 0, "QIX");
    PrintString(SCR_2_PLANE, 0, 0, 1, "STUDIO SO NOT KANSAI");
    if (hi_score) {
        PrintString(SCR_2_PLANE, 0, 12, 0, "HI");
        if (hi_score > 65535UL) PrintNumber(SCR_2_PLANE, 0, 15, 0, 65535u, 5);
        else PrintNumber(SCR_2_PLANE, 0, 15, 0, (u16)hi_score, 5);
    }
}

static void update_title(void) {
    u8 joy;
    joy = (u8)(JOYPAD & 0x7Fu);
    qix_step();
    if (frame_count & 0x18u) PrintString(SCR_2_PLANE, 0, 4, 9, "PRESS START");
    else PrintString(SCR_2_PLANE, 0, 4, 9, "           ");
    if (joy & (J_A | J_B | J_OPTION)) {
        level = 1u; pl_lives = PLAYER_LIVES; pl_score = 0u;
        game_state = STATE_LEVEL_IN; state_timer = 90u;
        init_level();
    }
}

static void update_level_in(void) {
    update_sound();
    draw_sprites();
    if (state_timer) {
        state_timer--;
        if (state_timer & 8u) PrintString(SCR_2_PLANE, 0, 14, 1, "READY");
        else PrintString(SCR_2_PLANE, 0, 14, 1, "     ");
    } else {
        PrintString(SCR_2_PLANE, 0, 14, 1, "     ");
        game_state = STATE_PLAY;
    }
}

static void update_dead(void) {
    update_sound();
    if (n_dirty) render_some(RENDER_PER_FRAME);
    if (pl_dead_timer & 4u) spr_at(0, (u16)(SPR_TILE_BASE + 4), pi_, pj_, 1);
    else UnsetSprite(0);
    if (pl_dead_timer) pl_dead_timer--;
    else {
        if (pl_lives == 0u) {
            game_state = STATE_GAMEOVER; state_timer = 200u;
            if (pl_score > hi_score) {
                hi_score = pl_score;
                PrintString(SCR_2_PLANE, 0, 4, 11, "NEW HI SCORE");
            }
        }
        else {
            while (n_dirty) render_some(RENDER_PER_FRAME);     /* only the cleared line */
            qix_redraw();
            sparx_reset();
            draw_hud();
            game_state = STATE_LEVEL_IN; state_timer = 50u; play_sound(1);
        }
    }
}

static void update_complete(void) {
    update_sound();
    if (state_timer & 8u) PrintString(SCR_2_PLANE, 0, 14, 1, "CLEAR");
    else PrintString(SCR_2_PLANE, 0, 14, 1, "     ");
    if (state_timer) state_timer--;
    else {
        if (level < MAX_LEVELS) level++; else level = 1u;
        game_state = STATE_LEVEL_IN; state_timer = 90u;
        init_level();
    }
}

static void update_gameover(void) {
    u8 joy;
    joy = (u8)(JOYPAD & 0x7Fu);
    if (state_timer) state_timer--;
    if (frame_count & 0x10u) PrintString(SCR_2_PLANE, 0, 5, 9, "GAME OVER");
    else PrintString(SCR_2_PLANE, 0, 5, 9, "         ");
    if (state_timer == 0u || (state_timer < 150u && (joy & (J_A | J_B)))) {
        PrintString(SCR_2_PLANE, 0, 4, 11, "            ");
        game_state = STATE_TITLE;
        draw_title();
    }
}

static void update_pause(void) {
    u8 joy;
    joy = (u8)(JOYPAD & 0x7Fu);
    if (joy & J_OPTION) { if (!(prev_state & 0x80)) { prev_state = 0x80; game_state = STATE_PLAY; PrintString(SCR_2_PLANE, 0, 12, 1, "     "); } }
    else prev_state = 0;
}

void main(void) {
    InitNGPC();
    SysSetSystemFont();
    install_spark_tiles();
    { u8 r; u16 *t0; t0 = TILE_RAM_BASE; for (r = 0; r < 8u; r++) t0[r] = 0u; }   /* tile 0 blank */
    init_palettes();
    sound_init();                 /* after the graphics setup, like La Catrina */
    lfsr_st = 0xACE1u;
    level = 1u; pl_lives = PLAYER_LIVES; pl_score = 0u; frame_count = 0u; hi_score = 0u;
    game_state = STATE_TITLE;
    draw_title();
    ENABLE_INTERRUPTS;
    for (;;) {
        /* one update a frame: WaitVblank() returns at once if we're still
           inside the blank, so a light frame would run 2-3 times */
        { u8 vb; vb = VBCounter; while (VBCounter == vb) ; }
        frame_count++;
        switch (game_state) {
            case STATE_TITLE:    update_title();    break;
            case STATE_LEVEL_IN: update_level_in(); break;
            case STATE_PLAY:     update_play();     break;
            case STATE_DEAD:     update_dead();     break;
            case STATE_COMPLETE: update_complete(); break;
            case STATE_GAMEOVER: update_gameover(); break;
            case STATE_PAUSE:    update_pause();    break;
            default: game_state = STATE_TITLE; break;
        }
    }
}
