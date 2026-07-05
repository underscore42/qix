/* main.c - QIX  (NGPC homebrew, cc900 C89)
 *
 * Screen: 160x152 px, 20x19 tiles
 * Layout:
 *   HUD:   tile rows 0-1  (SCR_2_PLANE, system font)
 *   Field: tile rows 2-18, cols 1-18  (SCR_1_PLANE, framebuffer)
 *          = 18 cols x 17 rows = 306 tiles
 *          pixel area 144 x 136 px starting at screen pixel (8, 16)
 *
 * Tile RAM:
 *   0..127   system font  (SysSetSystemFont)
 *   128..191 sprite tiles (InstallTileSetAt offset 128)
 *   256..561 framebuffer  (306 tiles, FB_TILE_BASE=256)
 *
 * Framebuffer pixel coords (0,0) = screen pixel (8,16)
 *   width  = 144  (18 tiles * 8)
 *   height = 136  (17 tiles * 8)
 *
 * Border: 1px rectangle at fb pixels x=0, x=143, y=0, y=135
 * Traversal path (player walks on): exactly the border rectangle
 * Interior (Qix+stix): x 1..142, y 1..134
 */
#define CARTHDR_IMPL
#include "carthdr.h"
#include "library.h"
#include "tiles.h"

/* ============================================================ */
#define NGPC_RGB(r,g,b) ((u16)((r)|((g)<<4)|((b)<<8)))
#define REG_SND_FREQ1   (*(u16*)0x8070)
#define REG_SND_CTRL1   (*(u8* )0x8074)
#define REG_SND_FREQ2   (*(u16*)0x8078)
#define REG_SND_CTRL2   (*(u8* )0x807C)
/* ============================================================ */

/* Framebuffer geometry
 * Full screen width, rows 2-18
 * Font tiles: 0..143 (SysSetSystemFont)
 * FB tiles:   144..483 (20*17=340 tiles) - safely under 511
 * Sprite tiles: not in TILE_RAM - sprites use 0x8800
 */
#define FB_TILE_BASE    144
#define FB_COLS         20
#define FB_ROWS         17
#define FB_W            160   /* 20*8 */
#define FB_H            136   /* 17*8 */
#define FB_SCR_TX       0     /* screen tile col where fb starts */
#define FB_SCR_TY       2     /* screen tile row where fb starts */

/* Border: 1px rectangle on an exact 8px lattice.
 * ALL walkable grid nodes are at (8a+7, 8b+7) - the bottom-right corner
 * pixel of a tile. Spans are multiples of 8 so 8px steps land exactly
 * on the border with no clamping (clamping used to shift the player's
 * grid parity and break every tile-aligned system downstream).
 * BDR_L = right edge of tile col 0  = pixel 7
 * BDR_R = right edge of tile col 18 = pixel 151   (span 144 = 18*8)
 * BDR_T = bottom edge of tile row 0  = pixel 7
 * BDR_B = bottom edge of tile row 15 = pixel 127  (span 120 = 15*8)
 * Cells (fillable) are tile cols 1..18, rows 1..15 = 270.
 * A line at x=8k+7 lives in tile k; tile k's interior belongs to the
 * region on the line's LEFT/TOP side.
 */
#define BDR_L           7
#define BDR_R           151
#define BDR_T           7
#define BDR_B           127

/* Interior (Qix roams, stix drawn) - strictly inside the border lines */
#define INT_X1          8
#define INT_X2          150
#define INT_Y1          8
#define INT_Y2          126

/* Mirror X coordinate for tile map lookup (matches fb_putpx mirror) */
#define PX_TO_TX(px)  ((s16)((px)>>3))  /* no tile mirror needed - fb_putpx handles it */
#define PX_TO_TY(py)  ((s16)((py)>>3))

/* TILE_RAM */
#define TILE_RAM_BASE   ((u16*)0xA000)

/* Pixel colour indices for palette 0 on SCR_1_PLANE */
#define COL_BLACK   0
#define COL_DIM     1
#define COL_BRIGHT  2
#define COL_MID     3

/* Game states */
#define STATE_TITLE     0
#define STATE_LEVEL_IN  1
#define STATE_PLAY      2
#define STATE_DEAD      3
#define STATE_COMPLETE  4
#define STATE_GAMEOVER  5

/* Gameplay constants */
#define PLAYER_LIVES    3
#define FILL_TARGET     75
#define MAX_LEVELS      10
#define MAX_STIX        512
#define MAX_CHASERS     4
#define QIX_SEGS        4
#define QIX_SKIP        3

/* ============================================================
 * Framebuffer shadow + TILE_RAM access
 * ============================================================ */

/* Raw pixel write - no protection. Used by qix_erase to remove its own
 * bright head pixels (the protected writer refuses black-over-bright,
 * which was one source of permanent Qix dust). */
static void fb_putpx_raw(s16 px, s16 py, u8 col)
{
    u8   tx, ty, lx, ly;
    u16  tid, mask, bits;
    u16 *tr;
    if(px<0||px>=(s16)FB_W||py<0||py>=(s16)FB_H) return;
    tx=(u8)(px>>3); ty=(u8)(py>>3);
    lx=(u8)(7u-(px&7u));  /* NGPC tiles: pixel 0=leftmost is MSB end */
    ly=(u8)(py&7u);
    tid=(u16)(FB_TILE_BASE+(u16)ty*FB_COLS+(u16)tx);
    mask=(u16)(~(3u<<(lx*2u)));
    bits=(u16)((u16)(col&3u)<<(lx*2u));
    tr=TILE_RAM_BASE+tid*8u;
    tr[ly]=(u16)((tr[ly]&mask)|bits);
}

static void fb_putpx(s16 px, s16 py, u8 col)
{
    if(px<0||px>=(s16)FB_W||py<0||py>=(s16)FB_H) return;
    /* Never overwrite permanent bright pixels (border, fill edges, set lines).
     * Qix uses COL_DIM/COL_MID only so its erase won't trigger this. */
    if(col!=COL_BRIGHT){
        u8   curtx=(u8)(px>>3), curtl=(u8)(7u-(px&7u)), curty=(u8)(py>>3), curly=(u8)(py&7u);
        u16  curtid=(u16)(FB_TILE_BASE+(u16)curty*FB_COLS+(u16)curtx);
        u16  cur=(u16)((*(TILE_RAM_BASE+curtid*8u+curly)>>(curtl*2u))&3u);
        if(cur==COL_BRIGHT) return;
    }
    fb_putpx_raw(px,py,col);
}

static u8 fb_getpx(s16 px, s16 py)
{
    u8   tx, ty, lx, ly;
    u16  tid, word;
    u16 *tr;
    if(px<0||px>=(s16)FB_W||py<0||py>=(s16)FB_H) return 0u;
    tx=(u8)(px>>3); ty=(u8)(py>>3);
    lx=(u8)(7u-(px&7u));
    ly=(u8)(py&7u);
    tid=(u16)(FB_TILE_BASE+(u16)ty*FB_COLS+(u16)tx);
    tr=TILE_RAM_BASE+tid*8u;
    word=tr[ly];
    return (u8)((word>>(lx*2u))&3u);
}

static void fb_fill_tile(u8 tx, u8 ty, u8 col)
{
    u16  tid, rv;
    u16 *tr;
    u8   p, r;
    if(tx>=FB_COLS||ty>=FB_ROWS) return;
    rv=0u;
    for(p=0;p<8u;p++) rv|=(u16)((u16)(col&3u)<<(p*2u));
    tid=(u16)(FB_TILE_BASE+(u16)ty*FB_COLS+(u16)tx);
    tr=TILE_RAM_BASE+tid*8u;
    for(r=0;r<8u;r++) tr[r]=rv;
}

static void fb_clear_tile(u8 tx, u8 ty)
{
    u16  tid;
    u16 *tr;
    u8   r;
    if(tx>=FB_COLS||ty>=FB_ROWS) return;
    tid=(u16)(FB_TILE_BASE+(u16)ty*FB_COLS+(u16)tx);
    tr=TILE_RAM_BASE+tid*8u;
    for(r=0;r<8u;r++) tr[r]=0u;
}

static void fb_clear(void)
{
    u8 tx, ty;
    for(ty=0;ty<FB_ROWS;ty++)
        for(tx=0;tx<FB_COLS;tx++)
            fb_clear_tile(tx,ty);
}

/* Place all fb tiles on SCR_1 once */
static void fb_place_tiles(void)
{
    u8 tx, ty;
    for(ty=0;ty<FB_ROWS;ty++)
        for(tx=0;tx<FB_COLS;tx++){
            u16 tid=(u16)(FB_TILE_BASE+(u16)ty*FB_COLS+(u16)tx);
            PutTile(SCR_1_PLANE,0,(u8)(tx+FB_SCR_TX),(u8)(ty+FB_SCR_TY),tid);
        }
}

/* Switch a fb tile to use a fill palette */
static void fb_set_fill_pal(u8 tx, u8 ty, u8 pal)
{
    u16 tid=(u16)(FB_TILE_BASE+(u16)ty*FB_COLS+(u16)tx);
    PutTile(SCR_1_PLANE,pal,(u8)(tx+FB_SCR_TX),(u8)(ty+FB_SCR_TY),tid);
}

/* Restore a fb tile to palette 0 */
static void fb_restore_pal(u8 tx, u8 ty)
{
    u16 tid=(u16)(FB_TILE_BASE+(u16)ty*FB_COLS+(u16)tx);
    PutTile(SCR_1_PLANE,0,(u8)(tx+FB_SCR_TX),(u8)(ty+FB_SCR_TY),tid);
}

/* Bresenham line */
static void fb_line(s16 x0,s16 y0,s16 x1,s16 y1,u8 col)
{
    s16 dx,dy,sx,sy,err,e2;
    dx=(x1>x0)?(s16)(x1-x0):(s16)(x0-x1);
    dy=(y1>y0)?(s16)(y1-y0):(s16)(y0-y1);
    sx=(x0<x1)?1:-1; sy=(y0<y1)?1:-1;
    err=dx-dy;
    for(;;){
        fb_putpx(x0,y0,col);
        if(x0==x1&&y0==y1) break;
        e2=(s16)(2*err);
        if(e2>-dy){err=(s16)(err-dy);x0=(s16)(x0+sx);}
        if(e2< dx){err=(s16)(err+dx);y0=(s16)(y0+sy);}
    }
}

/* ============================================================
 * Tile map (safe tracking)
 * tmap[ty][tx]: 0=open, 1=border, 2..9=fill colour+2
 * ============================================================ */
static u8 tmap[FB_ROWS][FB_COLS];
static u8 stix_tmap[FB_ROWS][FB_COLS]; /* stix in-progress */

static u8 tmap_safe(s16 tx, s16 ty)
{
    if(tx<0||tx>=(s16)FB_COLS||ty<0||ty>=(s16)FB_ROWS) return 0u;
    return (tmap[ty][tx]!=0u)?1u:0u;
}

/* Is fb-pixel on the border rectangle (not beyond corners)? */
static u8 px_on_border(s16 px, s16 py)
{
    /* Left/right edges: only within top-bottom range */
    if((px==(s16)BDR_L||px==(s16)BDR_R) &&
       py>=(s16)BDR_T && py<=(s16)BDR_B) return 1u;
    /* Top/bottom edges: only within left-right range */
    if((py==(s16)BDR_T||py==(s16)BDR_B) &&
       px>=(s16)BDR_L && px<=(s16)BDR_R) return 1u;
    return 0u;
}

/* Is fb-pixel on any safe line the player can walk?
 * = border OR edge of filled region */
static u8 px_walkable(s16 px, s16 py)
{
    s16 tx, ty;
    if(px<0||px>=(s16)FB_W||py<0||py>=(s16)FB_H) return 0u;
    if(px_on_border(px,py)) return 1u;
    tx=PX_TO_TX(px); ty=PX_TO_TY(py);
    /* Must be a filled tile */
    if(tmap[ty][tx]<2u) return 0u;
    /* At least one neighbour must be open OR border (so player can reach border) */
    {
        s16 n;
        n=tx+1; if(n<(s16)FB_COLS && tmap[ty][n]<=1u) return 1u;
        n=tx-1; if(n>=0          && tmap[ty][n]<=1u) return 1u;
        n=ty+1; if(n<(s16)FB_ROWS && tmap[n][tx]<=1u) return 1u;
        n=ty-1; if(n>=0          && tmap[n][tx]<=1u) return 1u;
    }
    return 0u;
}

/* ============================================================
 * Border draw - perfect rectangle, 1px
 * ============================================================ */
static void draw_border(void)
{
    s16 i;
    /* Top and bottom: BDR_L to BDR_R */
    for(i=(s16)BDR_L;i<=(s16)BDR_R;i++){
        fb_putpx(i,(s16)BDR_T,COL_BRIGHT);
        fb_putpx(i,(s16)BDR_B,COL_BRIGHT);
    }
    /* Left and right: BDR_T+1 to BDR_B-1 (corners already drawn) */
    for(i=(s16)(BDR_T+1);i<=(s16)(BDR_B-1);i++){
        fb_putpx((s16)BDR_L,i,COL_BRIGHT);
        fb_putpx((s16)BDR_R,i,COL_BRIGHT);
    }
}

/* ============================================================
 * Fill edge redraw after fill
 * ============================================================ */
static void redraw_fill_edges(void)
{
    /* Draw ONE white line at boundary between filled and open tiles.
     * Draw on the LAST pixel of the filled tile (not into open space).
     * This prevents double lines and gives clean traversable edges. */
    s16 tx, ty;
    for(ty=0;ty<(s16)FB_ROWS;ty++){
        for(tx=0;tx<(s16)FB_COLS;tx++){
            if(tmap[ty][tx]<=1u) continue; /* only filled regions */
            /* Right boundary: last column of this tile */
            if(!tmap_safe((s16)(tx+1),ty)){
                s16 y; s16 ex=(s16)(tx*8+7);
                for(y=(s16)(ty*8);y<(s16)(ty*8+8);y++) fb_putpx(ex,y,COL_BRIGHT);
            }
            /* Left boundary: first column of this tile */
            if(!tmap_safe((s16)(tx-1),ty)){
                s16 y; s16 ex=(s16)(tx*8);
                for(y=(s16)(ty*8);y<(s16)(ty*8+8);y++) fb_putpx(ex,y,COL_BRIGHT);
            }
            /* Bottom boundary: last row of this tile */
            if(!tmap_safe(tx,(s16)(ty+1))){
                s16 x; s16 ey=(s16)(ty*8+7);
                for(x=(s16)(tx*8);x<(s16)(tx*8+8);x++) fb_putpx(x,ey,COL_BRIGHT);
            }
            /* Top boundary: first row of this tile */
            if(!tmap_safe(tx,(s16)(ty-1))){
                s16 x; s16 ey=(s16)(ty*8);
                for(x=(s16)(tx*8);x<(s16)(tx*8+8);x++) fb_putpx(x,ey,COL_BRIGHT);
            }
        }
    }
}

/* ============================================================
 * HUD (SCR_2_PLANE rows 0-1, system font)
 * Layout: QIX  SCORE:000000  LV:01  LIVES:###
 *         00%
 * ============================================================ */
static u8  pl_lives;
static u32 pl_score;
static u8  level;
static u16 claimed_tiles;
static u16 total_tiles;

/* Player state needed by draw_hud */
static s16 pl_px, pl_py;
static u8  pl_drawing;
static u8  pl_frame, pl_anim;
static u8  pl_dead_timer;
static u8  pl_gate;

static void draw_hud(void)
{
    u16 pct;
    pct=(total_tiles>0u)?(u16)(((u32)claimed_tiles*100u)/(u32)total_tiles):0u;
    PrintString(SCR_2_PLANE,0,0,0,"QIX ");
    PrintNumber(SCR_2_PLANE,0,4,0,(u16)(pl_score>65535u?65535u:(u16)pl_score),6);
    PrintString(SCR_2_PLANE,0,11,0,"L");
    PrintNumber(SCR_2_PLANE,0,12,0,(u16)level,2);
    PrintString(SCR_2_PLANE,0,15,0,"x");
    PrintNumber(SCR_2_PLANE,0,16,0,(u16)pl_lives,1);
    /* Row 1: pct, player px/py, drawing state */
    PrintNumber(SCR_2_PLANE,0,0,1,pct,3);
    PrintString(SCR_2_PLANE,0,3,1,"%");
    PrintNumber(SCR_2_PLANE,0,5,1,(u16)pl_px,3);
    PrintNumber(SCR_2_PLANE,0,9,1,(u16)pl_py,3);
    PrintNumber(SCR_2_PLANE,0,13,1,(u16)pl_drawing,1);
}

/* ============================================================
 * Pseudorandom
 * ============================================================ */
static u16 lfsr_st=0xACE1u;
static u16 rnd(void){u16 b=((lfsr_st>>0)^(lfsr_st>>2)^(lfsr_st>>3)^(lfsr_st>>5))&1u;lfsr_st=(u16)((lfsr_st>>1)|(b<<15));return lfsr_st;}
static s16 sabs(s16 v){return(v<0)?(s16)(-v):v;}

/* ============================================================
 * Qix
 * ============================================================ */
static s16 qix_x[QIX_SEGS+1];
static s16 qix_y[QIX_SEGS+1];
static u8  qix_npts;
static s16 qix_vx, qix_vy;
static u8  qix_skip;

/* Lines actually drawn last frame - erase replays EXACTLY these.
 * (The old erase recomputed lines from the current velocity, but
 * bounces and random drift mutate velocity between draw and erase,
 * so it erased along different lines than it drew = dust.) */
static s16 qln_x1[3], qln_y1[3], qln_x2[3], qln_y2[3];
static u8  qln_n;

/* Bresenham for Qix draw/erase: skips pixels inside claimed tiles so the
 * Qix never scribbles on (or erases from) filled regions. */
static void qix_line(s16 x0, s16 y0, s16 x1, s16 y1, u8 col)
{
    s16 dx,dy,sx,sy,err,e2;
    dx=(x1>x0)?(s16)(x1-x0):(s16)(x0-x1);
    dy=(y1>y0)?(s16)(y1-y0):(s16)(y0-y1);
    sx=(x0<x1)?1:-1; sy=(y0<y1)?1:-1;
    err=dx-dy;
    for(;;){
        if(tmap[PX_TO_TY(y0)][PX_TO_TX(x0)]<2u){
            if(col==COL_BLACK) fb_putpx_raw(x0,y0,COL_BLACK);
            else               fb_putpx(x0,y0,col);
        }
        if(x0==x1&&y0==y1) break;
        e2=(s16)(2*err);
        if(e2>-dy){err=(s16)(err-dy);x0=(s16)(x0+sx);}
        if(e2< dx){err=(s16)(err+dx);y0=(s16)(y0+sy);}
    }
}

static void qix_erase(void)
{
    u8 i;
    for(i=0;i<qln_n;i++)
        qix_line(qln_x1[i],qln_y1[i],qln_x2[i],qln_y2[i],COL_BLACK);
    qln_n=0u;
}

static void qix_draw(void)
{
    /* Qix: perpendicular lines to velocity, fading from head */
    s16 vx, vy, hx, hy;
    s16 px, py, len;
    u8  i, npts;
    npts = qix_npts;
    qln_n = 0u;
    if(npts < 2u) return;

    /* Use actual velocity direction */
    vx = qix_vx; vy = qix_vy;
    if(vx==0 && vy==0){ vx=1; }

    /* Perpendicular = (-vy, vx), normalise to fixed length */
    /* Scale so perp is ~8px long regardless of velocity magnitude */
    {
        s16 mag, px2, py2;
        mag = (s16)(sabs(vx)+sabs(vy));
        if(mag==0) mag=1;
        len = 8;
        px = (s16)((-vy) * len / mag);
        py = (s16)(( vx) * len / mag);
        if(px==0 && py==0){ px=len; }

        /* Draw 3 lines: dim oldest, dim middle, bright head */
        for(i=0; i<npts && i<3u; i++){
            u8  col = (i==(u8)(npts-1u)) ? (u8)COL_BRIGHT : (u8)COL_DIM;
            s16 scale = (i==(u8)(npts-1u)) ? 100 : (s16)(60+(i*20));
            hx = qix_x[npts-1u-i]; hy = qix_y[npts-1u-i];
            px2 = (s16)(px*scale/100);
            py2 = (s16)(py*scale/100);
            {
                s16 x1=(s16)(hx-px2), y1=(s16)(hy-py2);
                s16 x2=(s16)(hx+px2), y2=(s16)(hy+py2);
                if(x1<(s16)INT_X1)x1=(s16)INT_X1; if(x1>(s16)INT_X2)x1=(s16)INT_X2;
                if(y1<(s16)INT_Y1)y1=(s16)INT_Y1; if(y1>(s16)INT_Y2)y1=(s16)INT_Y2;
                if(x2<(s16)INT_X1)x2=(s16)INT_X1; if(x2>(s16)INT_X2)x2=(s16)INT_X2;
                if(y2<(s16)INT_Y1)y2=(s16)INT_Y1; if(y2>(s16)INT_Y2)y2=(s16)INT_Y2;
                qix_line(x1,y1,x2,y2,col);
                /* Record exactly what was drawn so erase can replay it */
                qln_x1[qln_n]=x1; qln_y1[qln_n]=y1;
                qln_x2[qln_n]=x2; qln_y2[qln_n]=y2;
                qln_n++;
            }
        }
    }
}

static u8 qix_near(s16 px, s16 py)
{
    u8 i;
    for(i=0;i<qix_npts;i++)
        if(sabs((s16)(qix_x[i]-px))<=2&&sabs((s16)(qix_y[i]-py))<=2) return 1u;
    return 0u;
}

static void move_qix(void)
{
    s16 nx,ny,i;
    u8  bx,by;

    qix_skip++;
    if(qix_skip<(u8)QIX_SKIP) return;
    qix_skip=0u;

    nx=(s16)(qix_x[qix_npts-1]+qix_vx);
    ny=(s16)(qix_y[qix_npts-1]+qix_vy);

    bx=0u; by=0u;
    /* Bounce off interior bounds */
    if(nx<=(s16)INT_X1||nx>=(s16)INT_X2) bx=1u;
    if(ny<=(s16)INT_Y1||ny>=(s16)INT_Y2) by=1u;
    /* Bounce off filled regions and stix (tile level) */
    {
        s16 ntx=PX_TO_TX(nx), nty=PX_TO_TY(ny);
        s16 ctx=PX_TO_TX(qix_x[qix_npts-1]), cty=PX_TO_TY(qix_y[qix_npts-1]);
        if(!bx && (tmap_safe(ntx,cty)||stix_tmap[cty][ntx])) bx=1u;
        if(!by && (tmap_safe(ctx,nty)||stix_tmap[nty][ctx])) by=1u;
        if(!bx&&!by&&(tmap_safe(ntx,nty)||stix_tmap[nty][ntx])){bx=1u;by=1u;}
    }

    if(bx){
        qix_vx=(s16)(-qix_vx); nx=(s16)(qix_x[qix_npts-1]+qix_vx);
        if(rnd()&1u){s16 v=(s16)(qix_vy+((rnd()&1u)?1:-1));if(v==0)v=1;if(v>3)v=3;if(v<-3)v=-3;qix_vy=v;}
    }
    if(by){qix_vy=(s16)(-qix_vy);ny=(s16)(qix_y[qix_npts-1]+qix_vy);}
    /* Hard clamp - Qix never leaves interior */
    if(nx<(s16)INT_X1) nx=(s16)INT_X1;
    if(nx>(s16)INT_X2) nx=(s16)INT_X2;
    if(ny<(s16)INT_Y1) ny=(s16)INT_Y1;
    if(ny>(s16)INT_Y2) ny=(s16)INT_Y2;

    qix_erase();
    if(qix_npts<(u8)(QIX_SEGS+1)) qix_npts++;
    for(i=0;i<(s16)(qix_npts-1);i++){qix_x[i]=qix_x[i+1];qix_y[i]=qix_y[i+1];}
    qix_x[qix_npts-1]=nx; qix_y[qix_npts-1]=ny;
    qix_draw();

    if((rnd()&0x1Fu)==0u){s16 v=(s16)(qix_vx+(s16)((rnd()&3u)-1u));if(v==0)v=1;if(v>3)v=3;if(v<-3)v=-3;qix_vx=v;}
    if((rnd()&0x1Fu)==1u){s16 v=(s16)(qix_vy+(s16)((rnd()&3u)-1u));if(v==0)v=1;if(v>3)v=3;if(v<-3)v=-3;qix_vy=v;}
}

/* ============================================================
 * Player stix path
 * ============================================================ */

static s16 stix_x[MAX_STIX];
static s16 stix_y[MAX_STIX];
static u16 stix_len;

/* ============================================================
 * Chasers
 * ============================================================ */
static s16 ch_px[MAX_CHASERS], ch_py[MAX_CHASERS];
static u8  ch_active[MAX_CHASERS];
static u8  ch_frame[MAX_CHASERS], ch_anim[MAX_CHASERS], ch_tick[MAX_CHASERS];

/* ============================================================
 * Global
 * ============================================================ */
static u8  game_state;
static u16 state_timer;
static u8  fill_color;
static u16 frame_count;
static u8  snd_mode;
static u16 snd_tick;

/* Tile-level flood fill.
 * fstk is a QUEUE (head/top never wrap), so it must hold every tile the
 * BFS can ever push. The old FSTK=256 silently dropped tiles on large
 * regions (up to 270 open cells) - region_has_qix could then miss the
 * Qix and fill the wrong side, and flood_fill left unfilled holes.
 * 340 = FB_ROWS*FB_COLS covers the worst case; u8 coords halve the RAM. */
#define FSTK 340
static u8  fstk_tx[FSTK], fstk_ty[FSTK];
static u8  fill_vis[FB_ROWS][FB_COLS];

/* ============================================================
 * Palettes (called every frame)
 * ============================================================ */
static void init_palettes(void)
{
    BG_COL=0x80;
    SetBackgroundColour(NGPC_RGB(0,0,0));

    /* SCR_1 pal 0: fb line drawing: black, dim, bright, mid */
    SetPalette(SCR_1_PLANE,0, NGPC_RGB(0,0,0),NGPC_RGB(7,7,7),NGPC_RGB(15,15,15),NGPC_RGB(0,10,15));

    /* SCR_1 pals 1-8: fill colours.
     * Layout: index 1 = fill body, index 2 = WHITE (so border and set
     * lines drawn as COL_BRIGHT stay white when they cross filled tiles),
     * index 3 = light accent. flood_fill paints tile bodies with index 1. */
    SetPalette(SCR_1_PLANE,1, NGPC_RGB(0,0,0),NGPC_RGB(14,0,14),NGPC_RGB(15,15,15),NGPC_RGB(15,8,15));
    SetPalette(SCR_1_PLANE,2, NGPC_RGB(0,0,0),NGPC_RGB(15,11,0),NGPC_RGB(15,15,15),NGPC_RGB(15,15,5));
    SetPalette(SCR_1_PLANE,3, NGPC_RGB(0,0,0),NGPC_RGB(0,13,12),NGPC_RGB(15,15,15),NGPC_RGB(7,15,15));
    SetPalette(SCR_1_PLANE,4, NGPC_RGB(0,0,0),NGPC_RGB(8,15,0), NGPC_RGB(15,15,15),NGPC_RGB(13,15,7));
    SetPalette(SCR_1_PLANE,5, NGPC_RGB(0,0,0),NGPC_RGB(2,9,15), NGPC_RGB(15,15,15),NGPC_RGB(9,14,15));
    SetPalette(SCR_1_PLANE,6, NGPC_RGB(0,0,0),NGPC_RGB(15,5,9), NGPC_RGB(15,15,15),NGPC_RGB(15,11,14));
    SetPalette(SCR_1_PLANE,7, NGPC_RGB(0,0,0),NGPC_RGB(15,13,0),NGPC_RGB(15,15,15),NGPC_RGB(15,15,7));
    SetPalette(SCR_1_PLANE,8, NGPC_RGB(0,0,0),NGPC_RGB(11,6,15),NGPC_RGB(15,15,15),NGPC_RGB(14,11,15));

    /* SCR_2 pal 0: HUD text white */
    SetPalette(SCR_2_PLANE,0, NGPC_RGB(0,0,0),NGPC_RGB(15,15,15),NGPC_RGB(12,12,0),NGPC_RGB(0,12,15));

    /* Sprite pal 0: player (blue/white) */
    SetPalette(SPRITE_PLANE,0, NGPC_RGB(0,0,0),NGPC_RGB(0,8,15),NGPC_RGB(5,13,15),NGPC_RGB(15,15,15));
    /* Sprite pal 1: chaser (red/orange) */
    SetPalette(SPRITE_PLANE,1, NGPC_RGB(0,0,0),NGPC_RGB(15,3,0),NGPC_RGB(15,10,0),NGPC_RGB(15,15,6));
}

/* ============================================================
 * Sound
 * ============================================================ */
static void play_sound(u8 m)
{
    snd_mode=m; snd_tick=0u;
    if(m==0u){REG_SND_CTRL1=0;REG_SND_CTRL2=0;}
}

static void update_sound(void)
{
    static const u16 fan[8]={0x120u,0x160u,0x1A0u,0x1E0u,0x220u,0x2A0u,0x320u,0x3A0u};
    u16 st,ba,fr;
    snd_tick++;
    if(snd_mode==1u){st=(u16)(snd_tick>>3);if(st<8u){REG_SND_FREQ1=fan[st];REG_SND_CTRL1=0x83u;}else{REG_SND_CTRL1=0;snd_mode=0u;}}
    else if(snd_mode==2u){REG_SND_FREQ1=(u16)(0x060u+(snd_tick&0x0Fu));REG_SND_CTRL1=0x81u;}
    else if(snd_mode==3u){ba=(u16)(0x100u+(snd_tick<<2));if(snd_tick<40u){REG_SND_FREQ1=ba;REG_SND_FREQ2=(u16)(ba+0x50u);REG_SND_CTRL1=0x83u;REG_SND_CTRL2=0x82u;}else{REG_SND_CTRL1=0;REG_SND_CTRL2=0;snd_mode=0u;}}
    else if(snd_mode==4u){if(snd_tick<50u){fr=(u16)(0x380u-(snd_tick<<2));REG_SND_FREQ1=fr;REG_SND_CTRL1=0x83u;}else{REG_SND_CTRL1=0;snd_mode=0u;}}
}

/* ============================================================
 * Chasers
 * ============================================================ */
static u8 num_chasers(u8 lv){if(lv<=1u)return 0u;if(lv<=3u)return 2u;if(lv<=6u)return 3u;return 4u;}

static void spawn_chasers(void)
{
    u8 i,nc=num_chasers(level);
    for(i=0;i<MAX_CHASERS;i++){
        if(i<nc){
            ch_active[i]=1u;
            switch(i&3u){
                case 0: ch_px[i]=(s16)(BDR_L+20); ch_py[i]=BDR_T; break;
                case 1: ch_px[i]=(s16)(BDR_R-20); ch_py[i]=BDR_B; break;
                case 2: ch_px[i]=BDR_L; ch_py[i]=(s16)(BDR_T+20); break;
                default:ch_px[i]=BDR_R; ch_py[i]=(s16)(BDR_B-20); break;
            }
        } else { ch_active[i]=0u; }
        ch_frame[i]=0u; ch_anim[i]=0u; ch_tick[i]=0u;
    }
}

static void move_chasers(void)
{
    u8  i, rate=(u8)(7u-(level>6u?4u:level>3u?3u:level>1u?2u:1u));
    for(i=0;i<MAX_CHASERS;i++){
        s16 dtx,dty,ntx,nty,tvx,tvy;
        u8  t,moved;
        if(!ch_active[i]) continue;
        ch_anim[i]++; if(ch_anim[i]>=8u){ch_anim[i]=0u;ch_frame[i]=(u8)((ch_frame[i]+1u)&3u);}
        ch_tick[i]++; if(ch_tick[i]<rate) continue; ch_tick[i]=0u;
        dtx=(s16)(pl_px-ch_px[i]); dty=(s16)(pl_py-ch_py[i]);
        moved=0u;
        for(t=0;t<4u&&!moved;t++){
            tvx=0;tvy=0;
            if(t==0u){if(sabs(dtx)>=sabs(dty))tvx=(dtx>0)?1:-1;else tvy=(dty>0)?1:-1;}
            else if(t==1u){if(sabs(dtx)<sabs(dty))tvx=(dtx>0)?1:-1;else tvy=(dty>0)?1:-1;}
            else{if(rnd()&1u)tvx=(rnd()&1u)?1:-1;else tvy=(rnd()&1u)?1:-1;}
            ntx=(s16)(ch_px[i]+tvx); nty=(s16)(ch_py[i]+tvy);
            if(px_walkable(ntx,nty)){ch_px[i]=ntx;ch_py[i]=nty;moved=1u;}
        }
    }
}

static u8 ch_hits_player(void)
{
    u8 i;
    for(i=0;i<MAX_CHASERS;i++){
        if(!ch_active[i]) continue;
        if(sabs((s16)(ch_px[i]-pl_px))<=2&&sabs((s16)(ch_py[i]-pl_py))<=2) return 1u;
    }
    return 0u;
}

static u8 ch_on_stix(void)
{
    u8 i; u16 j;
    for(i=0;i<MAX_CHASERS;i++){
        if(!ch_active[i]) continue;
        for(j=0;j<stix_len;j++)
            if(sabs((s16)(ch_px[i]-stix_x[j]))<=1&&sabs((s16)(ch_py[i]-stix_y[j]))<=1) return 1u;
    }
    return 0u;
}

/* ============================================================
 * Stix
 * ============================================================ */
static void stix_clear_tmap(void)
{
    u8 tx,ty;
    for(ty=0;ty<FB_ROWS;ty++) for(tx=0;tx<FB_COLS;tx++) stix_tmap[ty][tx]=0u;
}

static void start_stix(void)
{
    stix_clear_tmap();
    stix_x[0]=pl_px; stix_y[0]=pl_py; stix_len=1u;
}

static void cancel_stix_erase_line(s16 x0, s16 y0, s16 x1, s16 y1);

static void cancel_stix(void)
{
    u16 i;
    /* Erase lines between stix points */
    for(i=1u;i<stix_len;i++)
        cancel_stix_erase_line(stix_x[i-1],stix_y[i-1],stix_x[i],stix_y[i]);
    if(stix_len>0u) fb_putpx(stix_x[0],stix_y[0],COL_BLACK);
    stix_clear_tmap();
    stix_len=0u; pl_drawing=0u; play_sound(0);
}

static void extend_stix(s16 px, s16 py)
{
    u16 i, check;
    s16 prev_x, prev_y;
    u8  stix_col;
    if(stix_len>0u&&stix_x[stix_len-1]==px&&stix_y[stix_len-1]==py) return;
    /* No backtracking */
    check = (stix_len > 8u) ? stix_len - 8u : 0u;
    for(i=check; i<stix_len; i++){
        if(stix_x[i]==px && stix_y[i]==py) return;
    }
    if(stix_len>=(u16)MAX_STIX){cancel_stix();return;}
    stix_col=(pl_drawing==1u)?(u8)COL_BRIGHT:(u8)COL_MID;
    /* Draw line from previous point to this point */
    if(stix_len>0u){
        prev_x=stix_x[stix_len-1]; prev_y=stix_y[stix_len-1];
        /* Use fb_line equivalent with stix colour */
        {
            s16 dx,dy,sx,sy,err,e2,x0=prev_x,y0=prev_y;
            dx=(px>x0)?(s16)(px-x0):(s16)(x0-px);
            dy=(py>y0)?(s16)(py-y0):(s16)(y0-py);
            sx=(x0<px)?1:-1; sy=(y0<py)?1:-1;
            err=dx-dy;
            for(;;){
                fb_putpx(x0,y0,stix_col);
                if(x0==px&&y0==py) break;
                e2=(s16)(2*err);
                if(e2>-dy){err=(s16)(err-dy);x0=(s16)(x0+sx);}
                if(e2< dx){err=(s16)(err+dx);y0=(s16)(y0+sy);}
            }
        }
    } else {
        fb_putpx(px,py,stix_col);
    }
    stix_x[stix_len]=px; stix_y[stix_len]=py;
    stix_len++;
}

static void cancel_stix_erase_line(s16 x0, s16 y0, s16 x1, s16 y1)
{
    s16 dx,dy,sx,sy,err,e2;
    dx=(x1>x0)?(s16)(x1-x0):(s16)(x0-x1);
    dy=(y1>y0)?(s16)(y1-y0):(s16)(y0-y1);
    sx=(x0<x1)?1:-1; sy=(y0<y1)?1:-1;
    err=dx-dy;
    for(;;){
        fb_putpx(x0,y0,COL_BLACK);
        if(x0==x1&&y0==y1) break;
        e2=(s16)(2*err);
        if(e2>-dy){err=(s16)(err-dy);x0=(s16)(x0+sx);}
        if(e2< dx){err=(s16)(err+dx);y0=(s16)(y0+sy);}
    }
}

static u8 stix_closed(void)
{
    s16 hx,hy;
    if(stix_len<4u) return 0u;
    hx=stix_x[stix_len-1]; hy=stix_y[stix_len-1];
    /* Closed if head landed on any walkable pixel (border OR fill edge),
     * at a different point from the start */
    if(px_walkable(hx,hy)&&!(hx==stix_x[0]&&hy==stix_y[0])) return 1u;
    return 0u;
}

/* ============================================================
 * Fill
 * ============================================================ */
/* Tile-level flood fill */
static u8 region_has_qix(s16 stx, s16 sty)
{
    u16 top=0u, head=0u;
    u8  fi, fj;
    static const s16 dx[4]={1,-1,0,0}, dy[4]={0,0,1,-1};
    for(fi=0;fi<FB_ROWS;fi++) for(fj=0;fj<FB_COLS;fj++) fill_vis[fi][fj]=0u;
    if(tmap_safe(stx,sty)) return 0u;
    fstk_tx[top]=(u8)stx; fstk_ty[top]=(u8)sty; top++;
    fill_vis[sty][stx]=1u;
    while(head<top){
        s16 cx=(s16)fstk_tx[head], cy=(s16)fstk_ty[head]; head++;
        /* Tile-level Qix check */
        {u8 qi; for(qi=0;qi<qix_npts;qi++)
            if(PX_TO_TX(qix_x[qi])==cx&&PX_TO_TY(qix_y[qi])==cy) return 1u;}
        {u8 d; for(d=0;d<4u;d++){
            s16 nx=(s16)(cx+dx[d]), ny=(s16)(cy+dy[d]);
            if(nx<0||nx>=(s16)FB_COLS||ny<0||ny>=(s16)FB_ROWS) continue;
            if(fill_vis[ny][nx]) continue;
            if(tmap_safe(nx,ny)) continue;
            if(top<(u16)FSTK){fstk_tx[top]=(u8)nx;fstk_ty[top]=(u8)ny;
                fill_vis[ny][nx]=1u;top++;}
        }}
    }
    return 0u;
}

static void flood_fill(s16 stx, s16 sty, u8 cidx)
{
    u16 top=0u, head=0u;
    u8  pal=(u8)(1u+(cidx&7u));
    u8  fi, fj;
    static const s16 dx[4]={1,-1,0,0}, dy[4]={0,0,1,-1};
    /* Use fill_vis to prevent duplicate pushes */
    for(fi=0;fi<FB_ROWS;fi++) for(fj=0;fj<FB_COLS;fj++) fill_vis[fi][fj]=0u;
    if(tmap_safe(stx,sty)) return;
    fstk_tx[top]=(u8)stx; fstk_ty[top]=(u8)sty; top++;
    fill_vis[sty][stx]=1u;
    while(head<top){
        s16 cx=(s16)fstk_tx[head], cy=(s16)fstk_ty[head]; head++;
        if(tmap_safe(cx,cy)) continue;
        tmap[cy][cx]=(u8)(2u+cidx);
        fb_fill_tile((u8)cx,(u8)cy,1u); /* body = index 1; index 2 stays WHITE
                                           in every fill palette for lines */
        fb_set_fill_pal((u8)cx,(u8)cy,pal);
        claimed_tiles++;
        {u8 d; for(d=0;d<4u;d++){
            s16 nx=(s16)(cx+dx[d]), ny=(s16)(cy+dy[d]);
            if(nx<0||nx>=(s16)FB_COLS||ny<0||ny>=(s16)FB_ROWS) continue;
            if(tmap_safe(nx,ny)) continue;
            if(fill_vis[ny][nx]) continue;
            fill_vis[ny][nx]=1u;
            if(top<(u16)FSTK){fstk_tx[top]=(u8)nx;fstk_ty[top]=(u8)ny;top++;}
        }}
    }
}


static void do_fill(u8 slow)
{
    u16 i,before,filled;
    u32 pts;
    u8  d,found;
    u8  cidx;
    s16 land_tx, land_ty;

    found=0u;
    cidx=(u8)(fill_color&7u);
    land_tx=PX_TO_TX(pl_px); land_ty=PX_TO_TY(pl_py);

    /* Erase the Qix trail FIRST, while tmap still shows the old state.
     * If we marked the stix tiles first, the erase guard (skip claimed
     * tiles) would skip Qix pixels sitting on the new boundary tiles,
     * leaving permanent debris on unpainted line tiles. */
    qix_erase();

    /* Mark stix tiles as boundary in tmap and count them as claimed.
     * ALSO seal the LANDING tile and the START tile: their nodes sit on
     * walkable lines whose pixels can live inside open cells (the right
     * and bottom border lines run along the last pixel of cell tiles).
     * Without sealing them, the two regions stay 4-connected through the
     * end tiles - the flood sees one region containing the Qix and the
     * fill silently never happens. */
    for(i=0;i<stix_len;i++){
        s16 tx=PX_TO_TX(stix_x[i]), ty=PX_TO_TY(stix_y[i]);
        if(!tmap_safe(tx,ty)){
            tmap[ty][tx]=(u8)(2u+cidx);
            claimed_tiles++;
        }
    }
    if(!tmap_safe(land_tx,land_ty)){
        tmap[land_ty][land_tx]=(u8)(2u+cidx);
        claimed_tiles++;
    }

    /* Seed flood fill from tile neighbours of stix tiles.
     * The Qix lives in exactly one region; fill the first Qix-free one. */
    {
        static const s16 ddx[4]={1,-1,0,0}, ddy[4]={0,0,1,-1};
        u16 si;
        for(si=0;si<stix_len&&!found;si++){
            s16 tx=PX_TO_TX(stix_x[si]), ty=PX_TO_TY(stix_y[si]);
            for(d=0;d<4u&&!found;d++){
                s16 sx2=(s16)(tx+ddx[d]), sy2=(s16)(ty+ddy[d]);
                if(sx2<0||sx2>=(s16)FB_COLS||sy2<0||sy2>=(s16)FB_ROWS) continue;
                if(tmap_safe(sx2,sy2)) continue;
                if(!region_has_qix(sx2,sy2)){
                    before=claimed_tiles;
                    flood_fill(sx2,sy2,cidx);
                    filled=(u16)(claimed_tiles-before);
                    pts=(u32)filled*(slow?2u:1u)*(u32)(level+1u);
                    pl_score+=pts;
                    play_sound(3);
                    found=1u;
                }
            }
        }
    }

    /* Paint the stix/end tiles that belong to the side just filled.
     * A line runs along the BOTTOM/RIGHT edge of the tile that carries
     * it, so that tile's own pixels are part of the region to the line's
     * LEFT/TOP. If that region was filled, paint the tile too (otherwise
     * a 7px black strip is left between the fill and the line). If the
     * OTHER side was filled, leave the tile black - the fill starts in
     * the next tile, flush against the line.
     * fill_vis[][] still holds exactly the tiles flood_fill painted. */
    if(found){
        u8 pal=(u8)(1u+(cidx&7u));
        for(i=0;i<=stix_len;i++){
            s16 tx,ty;
            u8  adj;
            if(i<stix_len){ tx=PX_TO_TX(stix_x[i]); ty=PX_TO_TY(stix_y[i]); }
            else          { tx=land_tx; ty=land_ty; }
            if(tx<1||ty<1) continue;
            adj=0u;
            if(fill_vis[ty][tx-1])    adj=1u;  /* region on the left  */
            if(fill_vis[ty-1][tx])    adj=1u;  /* region above        */
            if(fill_vis[ty-1][tx-1])  adj=1u;  /* diagonal: inner corners */
            if(adj && tmap[ty][tx]==(u8)(2u+cidx)){
                fb_fill_tile((u8)tx,(u8)ty,1u);
                fb_set_fill_pal((u8)tx,(u8)ty,pal);
            }
        }
        fill_color=(u8)((cidx+1u)&7u);
    }

    /* Redraw the whole path bright as a permanent set line - on top of
     * any tiles just painted (index 2 is white in all fill palettes) and
     * converting fast-draw COL_MID pixels to permanent COL_BRIGHT.
     * Includes the closing segment to the landing node, which was never
     * in the stix array and previously never drawn at all. */
    for(i=1u;i<stix_len;i++)
        fb_line(stix_x[i-1],stix_y[i-1],stix_x[i],stix_y[i],COL_BRIGHT);
    if(stix_len>0u)
        fb_line(stix_x[stix_len-1],stix_y[stix_len-1],pl_px,pl_py,COL_BRIGHT);

    stix_clear_tmap();
    stix_len=0u; pl_drawing=0u;
    draw_border();
    qix_npts=1u;
    /* After fill: if player is no longer on a walkable edge, snap to border */
    if(!px_on_border(pl_px,pl_py) && !px_walkable(pl_px,pl_py)){
        /* Find nearest point on outer border */
        s16 best_x=(s16)BDR_L, best_y=pl_py;
        if(pl_py<(s16)BDR_T) best_y=(s16)BDR_T;
        if(pl_py>(s16)BDR_B) best_y=(s16)BDR_B;
        pl_px=best_x; pl_py=best_y;
    }
    draw_hud();
}

/* ============================================================
 * Sprites
 * ============================================================ */
static void draw_player_spr(void)
{
    static const u16 sf[4]={TILE_SPARK_F1,TILE_SPARK_F2,TILE_SPARK_F3,TILE_SPARK_F4};
    u8 sx=(u8)((s16)(pl_px-4));
    u8 sy=(u8)((s16)(pl_py+16-4));  /* +16 for 2 HUD tile rows */
    SetSprite(0,(u16)(sf[pl_frame]),0,sx,sy,0);
}

static void draw_chasers_spr(void)
{
    static const u16 hf[4]={TILE_HSPARK_F1,TILE_HSPARK_F2,TILE_HSPARK_F3,TILE_HSPARK_F4};
    u8 i;
    for(i=0;i<MAX_CHASERS;i++){
        if(!ch_active[i]){UnsetSprite((u8)(1u+i));continue;}
        SetSprite((u8)(1u+i),(u16)(hf[ch_frame[i]]),0,
            (u8)((s16)(ch_px[i]-4)),
            (u8)((s16)(ch_py[i]+16-4)),1);
    }
}

/* ============================================================
 * Level init
 * ============================================================ */
/* Call ONCE at startup only - loads font and installs sprite tiles */
static void first_time_tile_init(void)
{
    u8   r;
    u16 *t0;
    /* Load system font into TILE_RAM (0xa000) */
    SysSetSystemFont();
    /* Install our sprite tiles into SPRITE_RAM (0x8800).
     * Sprites use 0x8800+tile_id*8, separate from TILE_RAM.
     * We write directly: tile 0 = TILE_SPARK_F1 etc. */
    {
        u16 i;
        u16 *spr_ram = (u16*)0x8800;
        for(i=0;i<(u16)(TILE_COUNT*8);i++) spr_ram[i]=qix_tiles[i];
    }
    /* Blank TILE_RAM tile 0 (font puts a glyph there, we need black for fb bg) */
    t0 = TILE_RAM_BASE;
    for(r=0;r<8u;r++) t0[r]=0u;
}

/* Called on level transitions - does NOT call SysSetSystemFont */
static void reinstall_our_tiles(void)
{
    u8   r;
    u16 *t0;
    /* Reinstall sprite tiles into SPRITE_RAM */
    {
        u16 i;
        u16 *spr_ram = (u16*)0x8800;
        for(i=0;i<(u16)(TILE_COUNT*8);i++) spr_ram[i]=qix_tiles[i];
    }
    t0 = TILE_RAM_BASE;
    for(r=0;r<8u;r++) t0[r]=0u;
}

static void screen_blank(void)
{
    u8 tx,ty;
    for(ty=0;ty<19u;ty++)
        for(tx=0;tx<20u;tx++){
            PutTile(SCR_1_PLANE,0,tx,ty,0);
            PutTile(SCR_2_PLANE,0,tx,ty,0);
        }
}

static void init_level(void)
{
    u8  tx,ty;
    s16 qvx,qvy;

    reinstall_our_tiles();

    /* Clear tile maps */
    for(ty=0;ty<FB_ROWS;ty++) for(tx=0;tx<FB_COLS;tx++){tmap[ty][tx]=0u;stix_tmap[ty][tx]=0u;}

    /* Mark border tile ring as tmap=1 so flood fill stops there */
    for(tx=0;tx<FB_COLS;tx++){tmap[0][tx]=1u;tmap[FB_ROWS-1][tx]=1u;}
    for(ty=0;ty<FB_ROWS;ty++){tmap[ty][0]=1u;tmap[ty][FB_COLS-1]=1u;}
    total_tiles=(u16)((FB_ROWS-2u)*(FB_COLS-2u)); /* tile count */
    claimed_tiles=0u; stix_len=0u;

    /* Clear screen completely */
    screen_blank();
    {
        u8 tx2, ty2;
        for(ty2=2u;ty2<19u;ty2++)
            for(tx2=0u;tx2<20u;tx2++)
                PutTile(SCR_2_PLANE,0,tx2,ty2,0);
    }
    fb_clear();
    fb_place_tiles();
    draw_border();

    /* Player: left border, mid height - MUST be on the 8px node grid
     * (all nodes are at 8k+7), or every subsequent position drifts */
    pl_px=(s16)BDR_L; pl_py=(s16)71;
    pl_drawing=0u; pl_frame=0u; pl_anim=0u;
    pl_dead_timer=0u; pl_gate=0u;

    /* Qix: centre, random velocity */
    qix_x[0]=(s16)((BDR_L+BDR_R)/2); qix_y[0]=(s16)((BDR_T+BDR_B)/2);
    qix_npts=1u; qix_skip=0u;
    qvx=(s16)((rnd()&1u)+2u); qvy=(s16)((rnd()&1u)+2u);
    if(rnd()&1u)qvx=(s16)(-qvx); if(rnd()&1u)qvy=(s16)(-qvy);
    qix_vx=qvx; qix_vy=qvy;

    fill_color=(u8)(level&7u); /* rotate through all 8 fill palettes */
    spawn_chasers();
    draw_hud();
    play_sound(1);
}

/* ============================================================
 * Title screen
 * ============================================================ */
static void draw_title(void)
{
    u8 tx2, ty2;
    reinstall_our_tiles();
    screen_blank();
    /* Explicitly blank SCR_2 rows 2-18 so font chars don't show */
    for(ty2=2u;ty2<19u;ty2++)
        for(tx2=0u;tx2<20u;tx2++)
            PutTile(SCR_2_PLANE,0,tx2,ty2,0);
    fb_clear();
    fb_place_tiles();
    draw_border();
    PrintString(SCR_2_PLANE,0,0,0,"QIX");
}

static void update_title(void)
{
    u8 joy=(u8)(JOYPAD&0x7Fu);
    move_qix();
    draw_border();
    /* Refresh QIX text every 32 frames */
    if((frame_count&0x1Fu)==0u) PrintString(SCR_2_PLANE,0,0,0,"QIX");
    /* Blink PRESS START */
    if(frame_count&0x18u) PrintString(SCR_2_PLANE,0,4,9,"PRESS START ");
    else                  PrintString(SCR_2_PLANE,0,4,9,"            ");
    if(joy&(J_A|J_B|J_OPTION)){
        level=1u; pl_lives=PLAYER_LIVES; pl_score=0u;
        game_state=STATE_LEVEL_IN; state_timer=90u;
        init_level();
    }
}

/* ============================================================
 * State updates
 * ============================================================ */
static void update_level_in(void)
{
    update_sound();
    if(state_timer>0u){
        state_timer--;
        if(state_timer&8u) PrintNumber(SCR_2_PLANE,0,9,0,(u16)level,2);
        else               PrintString(SCR_2_PLANE,0,9,0,"  ");
    } else {
        PrintString(SCR_2_PLANE,0,9,0,"  ");
        game_state=STATE_PLAY;
    }
}

static void update_dead(void)
{
    update_sound();
    if(pl_dead_timer&4u) draw_player_spr(); else UnsetSprite(0);
    if(pl_dead_timer>0u){
        pl_dead_timer--;
    } else {
        if(pl_lives==0u){game_state=STATE_GAMEOVER;state_timer=200u;}
        else{
            cancel_stix();
            /* Redraw open tiles black, keep fills */
            {u8 tx2,ty2; for(ty2=0;ty2<FB_ROWS;ty2++) for(tx2=0;tx2<FB_COLS;tx2++) if(!tmap[ty2][tx2]) fb_clear_tile(tx2,ty2);}
            draw_border(); qix_draw();
            pl_px=(s16)BDR_L; pl_py=(s16)71; /* on the 8k+7 node grid */
            pl_drawing=0u; stix_len=0u;
            game_state=STATE_LEVEL_IN; state_timer=50u; play_sound(1);
        }
    }
}

static void update_complete(void)
{
    update_sound();
    if(state_timer>0u){state_timer--;}
    else{
        level=(u8)(level<MAX_LEVELS?level+1u:1u);
        game_state=STATE_LEVEL_IN; state_timer=90u;
        init_level();
    }
}

static void update_gameover(void)
{
    u8 joy=(u8)(JOYPAD&0x7Fu);
    if(state_timer>0u) state_timer--;
    if(frame_count&0x10u) PrintString(SCR_2_PLANE,0,5,9,"GAME OVER");
    else                  PrintString(SCR_2_PLANE,0,5,9,"         ");
    if(state_timer==0u||(joy&(J_A|J_B))){
        game_state=STATE_TITLE;
        draw_title();
    }
}

/* ============================================================
 * Main play
 * ============================================================ */
static void update_play(void)
{
    u8  joy=(u8)(JOYPAD&0x7Fu);
    u8  btn_a=(joy&J_A)?1u:0u;
    u8  btn_b=(joy&J_B)?1u:0u;
    u8  drawing=(u8)(btn_a|btn_b);
    u8  slow=btn_a;
    u8  moved=0u;
    u8  on_bdr;
    u8  in_open;
    s16 npx=pl_px, npy=pl_py;
    u16 pct;

    pl_anim++; if(pl_anim>=6u){pl_anim=0u;pl_frame=(u8)((pl_frame+1u)&3u);}

    /* Release draw buttons = cancel stix, no death */
    if(!drawing && pl_drawing) cancel_stix();

    /* Movement: 8px tile-aligned for all movement */
    {
        u8 can_move;
        pl_gate++;
        {
            u8 rate = (!drawing) ? 3u : (btn_b ? 2u : 4u);
            can_move = (pl_gate >= rate) ? 1u : 0u;
            if(can_move) pl_gate = 0u;
        }
        if(can_move) {
            if     (joy & J_UP)    { npy=(s16)(npy-8); moved=1u; }
            else if(joy & J_DOWN)  { npy=(s16)(npy+8); moved=1u; }
            else if(joy & J_LEFT)  { npx=(s16)(npx-8); moved=1u; }
            else if(joy & J_RIGHT) { npx=(s16)(npx+8); moved=1u; }
        }
    }

    /* Hard clamp to field */
    if(npx < (s16)BDR_L) npx = (s16)BDR_L;
    if(npx > (s16)BDR_R) npx = (s16)BDR_R;
    if(npy < (s16)BDR_T) npy = (s16)BDR_T;
    if(npy > (s16)BDR_B) npy = (s16)BDR_B;

    if(moved) {
        on_bdr  = px_on_border(npx, npy);
        /* Open = strictly inside the border (not on border line, not filled) */
        {
            s16 itx=PX_TO_TX(npx), ity=PX_TO_TY(npy);
            in_open = (u8)(!on_bdr &&
                           npx>(s16)BDR_L && npx<(s16)BDR_R &&
                           npy>(s16)BDR_T && npy<(s16)BDR_B &&
                           tmap[ity][itx]==0u);
        }

        if(!drawing) {
            /* Free movement on border or set lines */
            /* On outer border: constrain to border path */
            /* On set lines (fill edges): free movement */
            if(px_on_border(pl_px,pl_py)){
                s16 ex=npx, ey=npy;
                u8  on_left  =(u8)(pl_px==(s16)BDR_L);
                u8  on_right =(u8)(pl_px==(s16)BDR_R);
                u8  on_top   =(u8)(pl_py==(s16)BDR_T);
                u8  on_bottom=(u8)(pl_py==(s16)BDR_B);
                /* Clamp to field */
                if(ex<(s16)BDR_L) ex=(s16)BDR_L;
                if(ex>(s16)BDR_R) ex=(s16)BDR_R;
                if(ey<(s16)BDR_T) ey=(s16)BDR_T;
                if(ey>(s16)BDR_B) ey=(s16)BDR_B;
                /* If destination is walkable (border or set line), move freely */
                if(px_on_border(ex,ey)||px_walkable(ex,ey)){
                    pl_px=ex; pl_py=ey;
                } else {
                    /* Not walkable - constrain to border path */
                    if((on_left||on_right) && !on_top && !on_bottom){
                        ex=pl_px;
                        /* Clamp ey to border range */
                        if(ey<(s16)BDR_T) ey=(s16)BDR_T;
                        if(ey>(s16)BDR_B) ey=(s16)BDR_B;
                    }
                    if((on_top||on_bottom) && !on_left && !on_right){
                        ey=pl_py;
                        if(ex<(s16)BDR_L) ex=(s16)BDR_L;
                        if(ex>(s16)BDR_R) ex=(s16)BDR_R;
                    }
                    if(px_on_border(ex,ey)){ pl_px=ex; pl_py=ey; }
                }
            } else if(px_walkable(pl_px,pl_py)){
                /* On set line: move to adjacent walkable or border pixel */
                if(px_on_border(npx,npy)||px_walkable(npx,npy)){
                    pl_px=npx; pl_py=npy;
                }
            }

        } else {
            if(pl_drawing == 0u) {
                /* Start drawing from border or fill edge */
                if(px_on_border(pl_px,pl_py) || px_walkable(pl_px, pl_py)) {
                    pl_drawing = slow ? 1u : 2u;
                    start_stix();
                    play_sound(2);
                    /* Fall through to extend on this same frame */
                }
            }
            if(pl_drawing > 0u) {
                /* Drawing: extend into open space */
                if(in_open) {
                    pl_px=npx; pl_py=npy;
                    extend_stix(pl_px, pl_py);
                    /* Qix touches active stix = die */
                    if(qix_near(pl_px, pl_py)) {
                        cancel_stix();
                        pl_lives=(pl_lives>0u)?(u8)(pl_lives-1u):0u;
                        pl_dead_timer=60u; game_state=STATE_DEAD; play_sound(4); return;
                    }
                } else if(px_walkable(npx,npy) && !(npx==stix_x[0] && npy==stix_y[0]) && stix_len>=3u) {
                    /* Hit border or fill edge at different point = close and fill */
                    pl_px=npx; pl_py=npy;
                    do_fill(slow);
                    pct=(total_tiles>0u)?(u16)(((u32)claimed_tiles*100u)/(u32)total_tiles):0u;
                    if(pct>=(u16)FILL_TARGET){
                        game_state=STATE_COMPLETE; state_timer=120u; play_sound(3);
                    }
                }
                /* Else: move blocked by fill edge, stay put */
            }
        }
    }

    /* Qix kills player: touches player directly, OR touches active stix */
    if(pl_drawing) {
        /* Check if any qix point is near any stix pixel */
        u8 qi, qhit=0u;
        for(qi=0;qi<qix_npts&&!qhit;qi++){
            u16 si;
            for(si=0;si<stix_len&&!qhit;si++){
                if(sabs((s16)(qix_x[qi]-stix_x[si]))<=2&&
                   sabs((s16)(qix_y[qi]-stix_y[si]))<=2) qhit=1u;
            }
        }
        if(qhit){
            cancel_stix();
            pl_lives=(pl_lives>0u)?(u8)(pl_lives-1u):0u;
            pl_dead_timer=60u; game_state=STATE_DEAD; play_sound(4); return;
        }
    }
    /* Qix kills player only in open interior, not on border/set lines */
    if(!pl_drawing && !px_on_border(pl_px,pl_py) && !px_walkable(pl_px,pl_py)
       && qix_near(pl_px, pl_py)) {
        pl_lives=(pl_lives>0u)?(u8)(pl_lives-1u):0u;
        pl_dead_timer=60u; game_state=STATE_DEAD; play_sound(4); return;
    }
    /* Chaser kills player */
    if(ch_hits_player()) {
        pl_lives=(pl_lives>0u)?(u8)(pl_lives-1u):0u;
        pl_dead_timer=60u; game_state=STATE_DEAD; play_sound(4); return;
    }

    move_qix();
    move_chasers();
    update_sound();
    draw_player_spr();
    draw_chasers_spr();
    draw_hud();
}


/* ============================================================
 * main()
 * ============================================================ */
void main(void)
{
    InitNGPC();
    first_time_tile_init();  /* SysSetSystemFont called ONCE here only */
    init_palettes();
    screen_blank();

    REG_SND_CTRL1=0u; REG_SND_CTRL2=0u; snd_mode=0u;
    game_state=STATE_TITLE;
    level=1u; pl_lives=PLAYER_LIVES; pl_score=0u; frame_count=0u;
    fill_color=0u; claimed_tiles=0u; total_tiles=1u;

    /* Init tmap border for title Qix */
    {
        u8 tx,ty;
        for(ty=0;ty<FB_ROWS;ty++) for(tx=0;tx<FB_COLS;tx++) tmap[ty][tx]=0u;
        for(tx=0;tx<FB_COLS;tx++){tmap[0][tx]=1u;tmap[FB_ROWS-1][tx]=1u;}
        for(ty=0;ty<FB_ROWS;ty++){tmap[ty][0]=1u;tmap[ty][FB_COLS-1]=1u;}
    }
    /* Init Qix for title */
    {
        s16 qvx=(s16)((rnd()&1u)+2u), qvy=(s16)((rnd()&1u)+2u);
        if(rnd()&1u)qvx=(s16)(-qvx); if(rnd()&1u)qvy=(s16)(-qvy);
        qix_x[0]=(s16)((BDR_L+BDR_R)/2); qix_y[0]=(s16)((BDR_T+BDR_B)/2);
        qix_npts=1u; qix_skip=0u; qix_vx=qvx; qix_vy=qvy;
    }

    fb_place_tiles();
    draw_border();
    PrintString(SCR_2_PLANE,0,0,0,"QIX");
    PrintString(SCR_2_PLANE,0,4,9,"PRESS START");

    ENABLE_INTERRUPTS;

    for(;;){
        WaitVblank();
        frame_count++;
        init_palettes();
        switch(game_state){
            case STATE_TITLE:    update_title();    break;
            case STATE_LEVEL_IN: update_level_in(); break;
            case STATE_PLAY:     update_play();     break;
            case STATE_DEAD:     update_dead();     break;
            case STATE_COMPLETE: update_complete(); break;
            case STATE_GAMEOVER: update_gameover(); break;
            default: game_state=STATE_TITLE; break;
        }
    }
}
