// Refhraktor B' kernel: playable proof of concept as an ELF cartridge.
//
// Versus, no bus stuffing (every write is lda #/sta = 5 cycles, or 3 when
// the value is already in a register).
//
// Controls: the left joystick drives the bottom pod, the right joystick the
// top pod. Left/right moves the pod; fire shoots the beam at the ball,
// which pushes it away from the pod. The ball bounces off walls and
// obstacles (software collision against the playfield in RAM); through the
// far gate it scores. Firing drains the pod's power reserve (its half of
// the column), which recharges while the button is up. When both fire,
// the beams take turns, a frame each (there is one beam object, M0).
//
//   line     zone
//   0-11     score band, top player (2 digits, P0 tens / P1 ones)
//   12-20    top rail (shape-shooter style, 9 lines) with the top pod (P0)
//   21       gap: ball positioned here
//   22-169   arena, 148 lines, 1-line kernel, playfield rows 2 lines tall
//   170      gap: bottom pod positioned here
//   171-179  bottom rail with the bottom pod
//   180-191  score band, bottom player
//
// Overblank: after the picture the 6507 runs vcsLib's sync loop from RIOT
// RAM (overscan, VSYNC, vblank) while the ARM runs the game; then 4 setup
// lines read the controls and place the score digits.
//
// The power column runs px 124-159 from line 12 to 179, split at the middle
// (black lines 95-96): top half the top player's reserve, poured down from
// the top rail; bottom half the bottom player's, poured up.
//
// Horizontal layout (px):  0-7 HMOVE comb | 8-15 wall | 16-111 field |
//   112-119 wall | 120-123 black edge | 124-159 power column
//
// The walls are notched as in the storyboard: every 4th line one of the
// wall's two 4 px cells is off and must show black. In the arena:
//   - COLUBK is black when the line starts and turns field grey at exactly
//     GREY_CYCLE (29: px 19, leaving a 3 px black strip inside the left wall
//     for an isometric look), then black again at exactly 60 (px 112, the
//     right wall's first pixel), which carries into the next line's left
//     notches;
//   - the power column is playfield (PF1R bit 0, PF2R), its colour COLUPF
//     switched to the fluid at cycle 63 (px 121, in the black edge, where
//     the playfield is off); COLUPF goes back to the wall shade in the next
//     line's hblank.
// So four colour writes a line: COLUPF shade, COLUBK grey, COLUBK black,
// COLUPF fluid. No playfield priority: the ball, its shadow and the beam
// draw over the playfield. The rails draw the column in COLUBK instead
// (fluid at 64).
//
// The ball's shadow is P1 with VDELP1: the same value goes to GRP0 then
// GRP1, and P1 shows the previous line's row (one line down), 2 px right.
//
// The beam is M0 (2 px, the ball's colour: it shares COLUP0). RESMP0 locks
// it to P0 from the top rail on: released at the gap line it starts at the
// top pod; kept through the ball's positioning and released in the arena,
// it starts at the ball. Every arena line writes ENAM0 and the HMM0 for the
// next line's HMOVE (when they change) from tables the ARM works out.

#include <stdint.h>
#include "vcsLib.h"

// test/harness.c compiles this file on the host (-DHOST) with vcsLib stubbed:
// it runs the frame generator and checks every line's schedule
#ifdef HOST
#undef RAM_FUNC
#define RAM_FUNC
void host_pad(int cycles);           // padding (NOP/JMP) the schedule needed
void host_line_begin(void);
void host_arena_end(int i);
#define HOST_PAD(d)     host_pad(d)
#define HOST_BEGIN()    host_line_begin()
#define HOST_END(i)     host_arena_end(i)
#else
#define HOST_PAD(d)
#define HOST_BEGIN()
#define HOST_END(i)
#endif

// ---------------------------------------------------------------- colours
#define FIELD_COLOR   0x02
#define BALL_COLOR    0x2A
#define TOP_POWER     0xBC   // top player's power / score colour
#define BOT_POWER     0xBA   // bottom player's
#define FLUID_EMPTY   0xB0
#define FLUID_SURFACE 0xBE
#define ERR_COLOR     0x44

// ---------------------------------------------------------------- layout
#define L_RAIL_TOP    12
#define L_GAP_TOP     21
#define L_ARENA       22
#define ARENA_H       148
#define ROWS          (ARENA_H / 2)
#define L_GAP_BOT     170
#define L_RAIL_BOT    171
#define COL_TOP       12     // power column, first and last line
#define COL_BOT       179
#define COL_SPLIT     95     // black lines 95, 96
#define HALF_H        (COL_SPLIT - COL_TOP)   // 83 lines a half

#define SCORE_X       56     // tens at 56, ones at 64 (centred on the field)
#define POD_MIN       16     // pods ride px 16..111 (8 px wide)
#define POD_MAX       104
#define BALL_W        8
#define BALL_H        14
#define SHADOW_DX     2
#ifndef GREY_CYCLE
#define GREY_CYCLE    29     // field grey from px 19: a 3 px black strip
#endif

// game tuning (8.8 fixed point, per frame)
#define PUSH          48     // beam's push on the ball
#define MAXV          640    // ball's top speed, 2.5 px/frame
#define RES_MAX       (HALF_H * 8)   // reserve: 8 units a line of column
#define RES_DRAIN     8      // a frame of firing
#define RES_CHARGE    2      // a frame not firing

// overblank: the RAM sync loop's line counts (its cpy operands)
#define OB_VSYNC_ON   30
#define OB_VSYNC_OFF  33
#define OB_LINES      65     // + 1 + 4 setup lines + 192 = 262

// position: object appears at 3 * (cycle RESPx ends) - OFFSET
#define P_OFFSET      63
#define M_CENTER      3      // M0 released from RESMP0 sits at P0 + 3

// ---------------------------------------------------------------- graphics
static const uint8_t BALL[BALL_H] = {0x18,0x3c,0x7e,0x7e,0xff,0xff,0xff,0xff,0xff,0xff,0x7e,0x7e,0x3c,0x18};
static const uint8_t SHIP[9]  = {0x00,0x18,0x3c,0x30,0xff,0x55,0xff,0x3c,0x18};
static const uint8_t SHIPC[9] = {0x00,0x0a,0x0c,0x0e,0x0e,0x0e,0x0e,0x0e,0x0c};
static const uint8_t RAIL[9]  = {0x02,0x04,0x0b,0,0,0,0x0b,0x04,0x02};   // 0: power line
static const uint8_t SHADE[8] = {0x0e,0x0c,0x0a,0x08,0x06,0x08,0x0a,0x0c};
static const uint8_t FONT[10][5] = {
  {7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,3,1,7},{5,5,7,1,1},
  {7,4,7,1,7},{7,4,7,5,7},{7,1,1,2,2},{7,5,7,5,7},{7,5,7,1,7}};

// ---------------------------------------------------------------- static data
static uint8_t  arenaPF[ARENA_H][6];  // PF0L PF1L PF2L PF0R PF1R PF2R
static uint32_t solid[ROWS];          // collision: bit c = playfield cell c (0-31)
static uint8_t  railPF[6];            // grey rail lines
static uint8_t  powerPF[2][6];        // power lines, top / bottom

// ---------------------------------------------------------------- game state
static int32_t bx, by, vx, vy;        // ball (8.8): px, arena line
static int pod[2];                    // pod x: 0 bottom (left stick), 1 top (right stick)
static int score[2];                  // 0 bottom player, 1 top player
static int reserve[2];
static int owner;                     // whose beam is drawn this frame: -1, 0, 1
static int frames;
static uint8_t in_swcha = 0xff, in_fire0 = 0x80, in_fire1 = 0x80;

// ---------------------------------------------------------------- frame data
static uint8_t arenaGRP[ARENA_H];
static uint8_t beamEN[ARENA_H];      // ENAM0 for the line
static uint8_t beamHM[ARENA_H];      // HMM0 written on the line, for the next HMOVE
static uint8_t fluid[192];
static int ball_x, ball_y;           // integer ball position for the kernel
static int beam_start;               // bottom beam: first line (M0 released before it)
// positions (RESPx cycle, fine move) and score rows, worked out in overblank:
// nothing is computed while the 6507 runs the stream (see elf_main)
static int c_top, d_top, c_sh, h1_sh, h2_sh, c_ball, d_ball, c_bot, d_bot, c_s0, d_s0, c_s1, d_s1;
static int t_pf0;                    // line 21: the cycle line 22's PF0 is written on
static uint8_t score_rows[2][10][2];

// ---------------------------------------------------------------- emitter
// cyc: the cycle the last instruction ended on, counted from the line's
// start. A store "at" cycle c ends on c; its register change shows from
// pixel about 3c - 68.
static int cyc, bytes, line, err, err_src;

// a schedule that can't be met: the first one is shown in the top band (red,
// the line number in place of the score); err_src is the source line
#define fail() fail_at(__LINE__)
static void fail_at(int src) { if (!err) { err = line + 1; err_src = src; } }
static void jmp(void)  { vcsJmp3(); cyc += 3; bytes = 0; }
static void nops(int n){ if (n > 0) { vcsNop2n(n); cyc += 2 * n; bytes += n; } }
static void pad_to(int c)
{
  int d = c - cyc;
  if (d < 0 || d == 1) { fail(); return; }
  HOST_PAD(d);
  if (d & 1) { jmp(); d -= 3; }
  nops(d >> 1);
}
static void lda(uint8_t v) { vcsLda2(v); cyc += 2; bytes += 2; }
static void ldy(uint8_t v) { vcsLdy2(v); cyc += 2; bytes += 2; }
static void sta(uint8_t r) { vcsSta3(r); cyc += 3; bytes += 2; }
static void stx(uint8_t r) { vcsStx3(r); cyc += 3; bytes += 2; }   // X is always 0
static void sty(uint8_t r) { vcsSty3(r); cyc += 3; bytes += 2; }
static void sta_at(uint8_t r, int c) { pad_to(c - 3); sta(r); }
static void stx_at(uint8_t r, int c) { pad_to(c - 3); stx(r); }
static void sty_at(uint8_t r, int c) { pad_to(c - 3); sty(r); }
static uint8_t rd(uint16_t a) { uint8_t v = vcsRead4(a); cyc += 4; bytes += 3; return v; }
static void wsync(void)
{
  if (cyc + 6 <= 74) jmp();          // keep the 6507's PC in the ROM window
  if (cyc + 3 > 74) fail();
  vcsSta3(WSYNC); bytes += 2;
  if (bytes > 3000) fail();
  cyc = 0; line++;
}
static void endline(void)            // end a line without WSYNC: exactly 76 cycles
{
  pad_to(76);
  if (bytes > 3000) fail();
  cyc = 0; line++;
}

// ---------------------------------------------------------------- helpers
static int div3(int v) { return (v * 171) >> 9; }  // exact for 0..255
static int32_t sdiv(int32_t n, int32_t d)          // no hardware divide on the M0
{
  int neg = (n < 0) != (d < 0);
  uint32_t un = n < 0 ? -n : n, ud = d < 0 ? -d : d, q = 0;
  for (int b = 31; b >= 0; b--)
    if ((un >> b) >= ud) { un -= ud << b; q |= 1u << b; }
  return neg ? -(int32_t)q : (int32_t)q;
}
static uint8_t hm(int d) { return (uint8_t)(((-d) & 0x0f) << 4); }  // move d px right

// RESPx cycle and fine move for pixel x
static int coarse(int x, int *d)
{
  int c = div3(x + P_OFFSET);
  *d = x - (3 * c - P_OFFSET);       // 0..2
  return c;
}

// 40 playfield cells (4 px each) -> PF0L PF1L PF2L PF0R PF1R PF2R
static void pack(const uint8_t *cell, uint8_t *o)
{
  for (int i = 0; i < 6; i++) o[i] = 0;
  for (int i = 0; i < 4; i++) { if (cell[i]) o[0] |= 0x10 << i; if (cell[20 + i]) o[3] |= 0x10 << i; }
  for (int i = 0; i < 8; i++) {
    if (cell[4 + i])  o[1] |= 0x80 >> i;
    if (cell[12 + i]) o[2] |= 1 << i;
    if (cell[24 + i]) o[4] |= 0x80 >> i;
    if (cell[32 + i]) o[5] |= 1 << i;
  }
}

static uint8_t digit_row(int d, int r)   // 3x5 font, 2 px x 2 lines a dot
{
  uint8_t b = FONT[d][r >> 1];
  return (b & 4 ? 0x60 : 0) | (b & 2 ? 0x18 : 0) | (b & 1 ? 0x06 : 0);
}

static void build(void)
{
  uint8_t cell[40];

  // arena: walls (cells 2-3, 28-29), field cells 4-27 (24 columns),
  // column cells 31-39 (px 124-159); cell 30 (px 120-123) the black edge
  for (int i = 0; i < ARENA_H; i++) {
    int row = i >> 1, ph = i & 7;
    for (int c = 0; c < 40; c++) cell[c] = 0;
    // walls: solid, but on phase 3 the inner cells are off, on 7 the outer
    cell[2]  = (ph != 7); cell[3]  = (ph != 3);
    cell[28] = (ph != 3); cell[29] = (ph != 7);
    int gate = (row < 2) || (row >= ROWS - 2);
    if (gate) for (int c = 0; c < 24; c++) if (c < 9 || c > 14) cell[4 + c] = 1;
    static const int8_t HW[6] = {0,1,2,2,1,0};
    static const int DR[2] = {12, 50}, DC[2] = {6, 17};
    for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++) {
      int k = (row - DR[a]) >> 1;           // each step 2 rows: 4 lines
      if (row >= DR[a] && k < 6) for (int c = DC[b] - HW[k]; c <= DC[b] + HW[k]; c++) cell[4 + c] = 1;
    }
    if (!(i & 1)) {                         // collision: the row, walls solid
      uint32_t m = (1u << 2) | (1u << 3) | (1u << 28) | (1u << 29);
      for (int c = 4; c < 28; c++) if (cell[c]) m |= 1u << c;
      solid[row] = m;
    }
    for (int c = 31; c < 40; c++) cell[c] = 1;
    pack(cell, arenaPF[i]);
  }

  // rails: px 8-119 (cells 2-29); power lines lit at the ends and in runs
  for (int i = 0; i < 40; i++) cell[i] = (i >= 2 && i <= 29);
  pack(cell, railPF);
  for (int p = 0; p < 2; p++) {
    for (int i = 0; i < 40; i++) {
      int k = i + (p ? 4 : 0), m = k; while (m >= 7) m -= 7;
      cell[i] = (i >= 2 && i <= 29) && (i == 2 || i == 29 || m < 2);
    }
    pack(cell, powerPF[p]);
  }
}

// ---------------------------------------------------------------- game
static void serve(void)
{
  bx = ((16 + 111 + 1 - BALL_W) / 2) << 8;
  by = ((ARENA_H - BALL_H) / 2) << 8;
  vx = vy = 0;
}

// collision: does the ball at (x, y) (px, arena line) overlap the playfield?
static int hits(int x, int y)
{
  int r0 = y >> 1, r1 = (y + BALL_H - 1) >> 1;
  int c0 = x >> 2, c1 = (x + BALL_W - 1) >> 2;
  for (int r = r0; r <= r1; r++) {
    uint32_t m = r < 0 ? solid[0] : r >= ROWS ? solid[ROWS - 1] : solid[r];  // beyond: the gate rows
    for (int c = c0; c <= c1; c++) if (c >= 0 && c < 32 && (m >> c) & 1) return 1;
  }
  return 0;
}

static int32_t clampv(int32_t v) { return v > MAXV ? MAXV : v < -MAXV ? -MAXV : v; }

// a straight beam from (x0, y0) to (x1, y1) in M0 pixels/arena lines: the
// steps go into beamHM (line i's write moves M0 for line i + 1)
static void beam_path(int y0, int y1, int x0, int x1)
{
  int span = y1 - y0, prev = x0;
  for (int i = y0; i <= y1; i++) {
    int x = x0;
    if (span > 0 && i > y0) x = x0 + sdiv((x1 - x0) * (i - y0) + (x1 > x0 ? span / 2 : -span / 2), span);
    int d = x - prev;
    if (d > 7) d = 7;                         // HMOVE reach: a steep beam falls short
    if (d < -7) d = -7;
    if (i > y0) beamHM[i - 1] = hm(d);
    prev += d;
    beamEN[i] = 2;
  }
}

// The game's frame, run in overblank. Work out everything the frame needs
// here, positions and score digits included: the emitter only looks things
// up, or the 6507 jams (see README.md, "Rules for the frame code").
static void update(void)
{
  frames++;

  // pods: left/right, 1 px a frame
  int left[2]  = { !(in_swcha & 0x40), !(in_swcha & 0x04) };
  int right[2] = { !(in_swcha & 0x80), !(in_swcha & 0x08) };
  int fire[2]  = { !(in_fire0 & 0x80), !(in_fire1 & 0x80) };
  for (int p = 0; p < 2; p++) {
    if (left[p]  && pod[p] > POD_MIN) pod[p]--;
    if (right[p] && pod[p] < POD_MAX) pod[p]++;
    if (fire[p] && reserve[p] < RES_DRAIN) fire[p] = 0;
    if (fire[p]) reserve[p] -= RES_DRAIN;
    else if (reserve[p] < RES_MAX) reserve[p] += RES_CHARGE;
  }
  owner = fire[0] && fire[1] ? (frames & 1) : fire[0] ? 0 : fire[1] ? 1 : -1;

  // the beam pushes the ball away from the pod
  if (owner >= 0) {
    int px = pod[owner] + 4, py = owner ? -5 : ARENA_H + 4;
    int dx = ((bx >> 8) + BALL_W / 2) - px, dy = ((by >> 8) + BALL_H / 2) - py;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int len = (ax > ay ? ax + ay / 2 : ay + ax / 2);   // about the distance
    if (len < 1) len = 1;
    vx = clampv(vx + sdiv(PUSH * dx, len));
    vy = clampv(vy + sdiv(PUSH * dy, len));
  }
  vx -= vx >> 7; vy -= vy >> 7;                        // a little drag

  // move, bouncing off the playfield an axis at a time
  int32_t nx = bx + vx;
  if (hits(nx >> 8, by >> 8)) vx = -(vx - (vx >> 2)); else bx = nx;
  int32_t ny = by + vy;
  if (hits(bx >> 8, ny >> 8)) vy = -(vy - (vy >> 2)); else by = ny;

  // through a gate: the far player's goal
  if ((by >> 8) <= -BALL_H)  { if (score[0] < 99) score[0]++; serve(); }
  if ((by >> 8) >= ARENA_H)  { if (score[1] < 99) score[1]++; serve(); }

  // ---- this frame's tables
  ball_x = bx >> 8; ball_y = by >> 8;
  for (int i = 0; i < ARENA_H; i++) {
    int k = i - ball_y;
    arenaGRP[i] = (k >= 0 && k < BALL_H) ? BALL[k] : 0;
    beamEN[i] = 0; beamHM[i] = 0;
  }
  beam_start = ARENA_H;
  if (owner == 1 && ball_y >= 3) {                  // top pod down to the ball
    beamEN[0] = 2;                                  // line 0 steps nothing (its HMCLR)
    beam_path(1, ball_y - 2, pod[1] + M_CENTER, ball_x + M_CENTER);
  }
  if (owner == 0 && ball_y + BALL_H <= ARENA_H - 2) {  // ball down to the bottom pod
    beam_start = ball_y + BALL_H;
    if (beam_start < 2) beam_start = 2;
    beam_path(beam_start, ARENA_H - 1, ball_x + M_CENTER, pod[0] + M_CENTER);
  }

  // positions for the frame
  c_top = coarse(pod[1], &d_top);
  c_ball = coarse(ball_x, &d_ball);
  c_bot = coarse(pod[0], &d_bot);
  c_s0 = coarse(SCORE_X, &d_s0);
  c_s1 = coarse(SCORE_X + 8, &d_s1);
  {                                                 // the shadow, placed on line 11
    int ds;                                         // beside the top pod: two RESPx
    c_sh = coarse(ball_x + SHADOW_DX, &ds);         // can't end 0-2 or 4 cycles apart
    h1_sh = ds; h2_sh = 0;
    int gap = c_sh > c_top ? c_sh - c_top : c_top - c_sh;
    if (gap < 3 || gap == 4) {                      // 9 px off, and two moves: line 12's
      int alt = c_sh > c_top ? c_top + 3 : c_top - 3;   // HMOVE and the arena's first
      int d = ball_x + SHADOW_DX - (3 * alt - P_OFFSET);
      c_sh = alt;
      h1_sh = d < -8 ? -8 : d > 7 ? 7 : d;
      h2_sh = d - h1_sh;
    }
  }
  {                                                 // line 21: after the ball's RESP0
    int after = c_ball <= 40 ? c_ball + 14 : c_ball;  // (see the gap line in frame)
    int t = after + 3 > 55 ? after + 3 : 55;
    while (t - 3 - after == 1 || 61 - t == 1) t++;
    t_pf0 = t;
  }
  for (int p = 0; p < 2; p++) {
    int v = err && p == 1 ? (err - 1 >= 100 ? err - 101 : err - 1) : score[p], tens = 0;
    while (v >= 10) { v -= 10; tens++; }
    for (int r = 0; r < 10; r++) {
      score_rows[p][r][0] = digit_row(tens, r);
      score_rows[p][r][1] = digit_row(v, r);
    }
  }

  // the column: each half's reserve
  int top_f = reserve[1] >> 3, bot_f = reserve[0] >> 3;
  for (int y = 0; y < 192; y++) {
    uint8_t c = 0;
    if (y >= COL_TOP && y <= COL_BOT && y != COL_SPLIT && y != COL_SPLIT + 1) {
      int top = y < COL_SPLIT;
      int filled = top ? (y < COL_TOP + top_f) : (y > COL_BOT - bot_f);
      int surf   = top ? (y == COL_TOP + top_f - 1) : (y == COL_BOT - bot_f + 1);
      int band = (y + (frames >> 2)) >> 2; while (band >= 3) band -= 3;   // a slow flow
      c = !filled ? FLUID_EMPTY : surf ? FLUID_SURFACE : (FLUID_EMPTY | (6 + 2 * band));
    }
    fluid[y] = c;
  }
}

// ---------------------------------------------------------------- lines
// score digits: P0 tens, P1 ones; hmv: first line applies the positioning
static void digit_line(int p, int r, int hmv)
{
  if (hmv) sta(HMOVE);
  lda(score_rows[p][r][0]); sta(GRP0);
  lda(score_rows[p][r][1]); sta(GRP1);
  if (hmv) sta_at(HMCLR, 30);
}

// a rail line. Enters with A = ship row, Y = ship colour for this line.
//   first: HMOVE (the pod's positioning) and no COLUPF (preset)
//   xreg/xval: an extra write, if xreg
static void rail_line(int y, const uint8_t *pf, uint8_t color, int first,
                      uint8_t next_row, uint8_t next_col, uint8_t xreg, uint8_t xval)
{
  if (first) sta(HMOVE);                  //  3
  stx(COLUBK);                            //     black to px 123 (comb hides 0-7)
  sta(GRP0);
  sty(COLUP0);                            //     pod from px 16+
  lda(pf[0]); sta(PF0);                   //     by 22
  lda(pf[1]); sta(PF1);                   //     by 27
  if (!first) { lda(color); sta(COLUPF); }//     by 25 (rail from px 8)
  lda(pf[2]); sta(PF2);                   //     by 38
  lda(pf[3]); sta(PF0);                   //     28-49
  lda(pf[4]); sta_at(PF1, 42);            //     39-54
  if (first) sta(HMCLR);                  //     24+ after HMOVE
  else if (xreg) { lda(xval); sta(xreg); }
  lda(pf[5]); sta_at(PF2, cyc + 3 > 52 ? cyc + 3 : 52);   // 50-65
  lda(fluid[y]); sta_at(COLUBK, 64);      //     px 124: black edge 120-123 before it
  lda(next_row); ldy(next_col);
  wsync();
}

// an arena line, i = 0..147. No WSYNC: arena lines are counted to exactly
// 76 cycles and run back to back (the line before ends with a WSYNC).
//
// Two background writes sit on exact cycles: grey at GREY_CYCLE and black
// at 60 (px 112: the field's last pixel is 111, the right wall's inner
// notch starts at 112). Between them are exactly 28 cycles for the rest,
// so the line picks its writes: ENAM0 and HMM0 only when they change (the
// beam and the ball never share a line), GRP0/GRP1 with X (no load) on the
// shadow's clean-up lines, and the beam's release (RESMP0) where it fits.
static uint8_t last_en, last_hm;
static int pending_release;
static void arena_line(int i)
{
  const uint8_t *p = arenaPF[i];
  int last = (i == ARENA_H - 1);
  HOST_BEGIN();
  // GRP0/GRP1 while the ball is here, and for two lines after: VDELP1 shows
  // the copy of GRP1 taken at the last GRP0 write, which must end up empty
  int cleanup = !arenaGRP[i] && ((i > 0 && arenaGRP[i - 1]) || (i > 1 && arenaGRP[i - 2]));
  stx(HMOVE);                             //  3  beam step (every line)
  lda(SHADE[i & 7]); sta(COLUPF);         //  8  wall shade, before px 8
  if (arenaGRP[i]) { lda(arenaGRP[i]); sta(GRP0); sta(GRP1); }
  else if (cleanup) { stx(GRP0); stx(GRP1); }
  if (beamEN[i] != last_en) { ldy(beamEN[i]); sty(ENAM0); last_en = beamEN[i]; }  // before px 16
  if (pending_release && i >= 1 && cyc + 3 + 7 <= GREY_CYCLE - 3) { stx(RESMP0); pending_release = 0; }
  if (pending_release && i >= beam_start) fail();
  ldy(p[2]); sty(PF2);                    //     left PF2
  lda(FIELD_COLOR);
  if (cyc > GREY_CYCLE - 3) fail();
  sta_at(COLUBK, GREY_CYCLE);             // 29  exactly: grey from px 19
  if (i == 0) { sta(HMCLR); nops(1); last_hm = 0; }   // clear the gap line's HM moves
  else if (beamHM[i] != last_hm) { lda(beamHM[i]); sta(HMM0); last_hm = beamHM[i]; }
  lda(p[3]); sta(PF0);                    //     right PF0, 28-49
  lda(p[4]); sta(PF1);                    //     right PF1: wall, column px 124-127, 39-54
  lda(p[5]);
  { int t = cyc + 3 > 50 ? cyc + 3 : 50; if (t - 3 - cyc == 1) t++;
    sta_at(PF2, t); }                     //     right PF2: column, 50-65
  lda(fluid[L_ARENA + i]);
  if (cyc > 57) fail();
  stx_at(COLUBK, 60);                     // 60  exactly: black from px 112
  sta(COLUPF);                            // 63  fluid: the column (px 121, the edge is off)
  ldy(last ? 0 : arenaPF[i + 1][0]);
  sty(PF0);                               // 68  next line's left PF0, 55+
  lda(last ? 0 : arenaPF[i + 1][1]);
  sta(PF1);                               // 73  next line's left PF1, 66+
  endline();                              // 76  (a jmp)
  HOST_END(i);
}

// ---------------------------------------------------------------- frame
static void frame(void)
{
  int c0, d0;

  // ---- overblank: the 6507 runs the sync loop in RIOT RAM, the ARM the game
  vcsStartOverblank();
  update();
  vcsEndOverblank();
  cyc = 0;
  wsync();                                // finish the line the loop left off in

  // ---- setup (4 lines): controls, registers, score digits
  in_swcha = rd(SWCHA); in_fire0 = rd(INPT4); in_fire1 = rd(INPT5);
  vcsLdx2(0); cyc += 2; bytes += 2;       // X = 0 for the whole frame
  stx(CTRLPF); stx(VDELP0); stx(VDELP1); stx(REFP0); stx(REFP1);
  stx(ENAM0); stx(ENAM1); stx(GRP0); stx(GRP1);
  wsync();
  stx(PF0); stx(PF1); stx(PF2); stx(NUSIZ1); stx(RESMP0);
  lda(0x10); sta(NUSIZ0);                 // M0 (beam) 2 px wide, P0 one copy
  lda(err ? ERR_COLOR : 0); sta(COLUBK);
  lda(TOP_POWER); sta(COLUP0); sta(COLUP1);
  sta(HMCLR);
  wsync();
  lda(hm(d_s0)); sta(HMP0); lda(hm(d_s1)); sta(HMP1);
  sta_at(RESP0, c_s0); sta_at(RESP1, c_s1);
  wsync();
  sta(HMOVE); sta_at(HMCLR, 30);
  lda(0); sta(VBLANK);
  wsync();

  // ---- visible
  line = 0;
  // top band
  stx(GRP0); wsync();                                   // 0
  for (int r = 0; r < 10; r++) {                        // 1-10
    digit_line(1, r, 0);
    if (r == 9) { lda(RAIL[0]); sta(COLUPF); }          // the top rail's first colour
    wsync();
  }
  // 11: band's last line: the top pod (P0) and the ball's shadow (P1)
  {
    int ct = c_top, dt = d_top, cs = c_sh, h1 = h1_sh, h2 = h2_sh;
    if (h2 < -8 || h2 > 7) fail();
    stx(GRP1); stx(GRP0); stx(COLUP1);                  // P1 black (the shadow) from here
    lda(hm(dt)); sta(HMP0); lda(hm(h1)); sta(HMP1);
    if (ct < cs) { stx_at(RESP0, ct); stx_at(RESP1, cs); }
    else         { stx_at(RESP1, cs); stx_at(RESP0, ct); }
    lda(SHIP[8]); ldy(SHIPC[8]);
    wsync();
    // 12-20 top rail, pod upside down. Line 13 turns on VDELP1, line 14
    // locks M0 to P0 (RESMP0); the last line sets COLUP0 to the ball's
    for (int k = 0; k < 9; k++) {
      int power = (k >= 3 && k <= 5);
      rail_line(L_RAIL_TOP + k, power ? powerPF[0] : railPF,
                power ? TOP_POWER : RAIL[k], k == 0,
                k < 8 ? SHIP[7 - k] : 0, k < 7 ? SHIPC[7 - k] : BALL_COLOR,
                k == 1 ? VDELP1 : k == 2 ? RESMP0 : 0, k == 1 ? 1 : 2);
    }
    // 21 gap: the ball (P0); the beam released here unless it starts at the ball
    c0 = c_ball; d0 = d_ball;
    pending_release = (owner == 0);
    stx(COLUBK); stx(PF0); stx(PF1);                    // (PF2 is 0 after the rail)
    if (!pending_release) stx(RESMP0);                  // M0 stays at the top pod
    if (c0 <= 40) {
      stx_at(RESP0, c0);
      lda(hm(d0)); sta(HMP0); lda(hm(h2)); sta(HMP1);
      ldy(arenaPF[0][0]); lda(fluid[L_GAP_TOP]);
    } else {
      lda(hm(d0)); sta(HMP0); lda(hm(h2)); sta(HMP1);
      ldy(arenaPF[0][0]); lda(fluid[L_GAP_TOP]);
      stx_at(RESP0, c0);
    }
    if (cyc != (c0 <= 40 ? c0 + 14 : c0) || t_pf0 > 61) fail();
    sty_at(PF0, t_pf0);                                 // line 22's left PF0, 55+
    sta_at(COLUBK, 64);
    ldy(arenaPF[0][1]); sty(PF1);                       // line 22's left PF1
    wsync();
  }
  // 22-169 arena
  last_en = 0; last_hm = 0;
  for (int i = 0; i < ARENA_H; i++) arena_line(i);
  // 170 gap: the bottom pod (P0). No WSYNC before it: nothing to work out here
  c0 = c_bot; d0 = d_bot;
  stx(COLUBK); stx(PF0); stx(PF1); stx(PF2); stx(GRP1); stx(GRP0); stx(ENAM0);
  if (c0 <= 40) {
    stx_at(RESP0, c0);
    lda(hm(d0)); sta(HMP0); lda(RAIL[0]); sta(COLUPF);
    lda(fluid[L_GAP_BOT]);
  } else {
    lda(hm(d0)); sta(HMP0); lda(RAIL[0]); sta(COLUPF);
    lda(fluid[L_GAP_BOT]);
    stx_at(RESP0, c0);
  }
  sta_at(COLUBK, 64);
  lda(SHIP[0]); ldy(SHIPC[0]);
  wsync();
  // 171-179 bottom rail
  for (int k = 0; k < 9; k++) {
    int power = (k >= 3 && k <= 5);
    rail_line(L_RAIL_BOT + k, power ? powerPF[1] : railPF,
              power ? BOT_POWER : RAIL[k], k == 0,
              k < 8 ? SHIP[k + 1] : 0, k < 8 ? SHIPC[k + 1] : 0, 0, 0);
  }
  // 180 band: score sprites back
  stx(COLUBK); stx(PF0); stx(PF1); stx(PF2); stx(GRP0); stx(VDELP1);
  lda(BOT_POWER); sta(COLUP0); sta(COLUP1);
  stx_at(RESP0, c_s0); stx_at(RESP1, c_s1);
  lda(hm(d_s0)); sta(HMP0); lda(hm(d_s1)); sta(HMP1);
  wsync();
  for (int r = 0; r < 10; r++) { digit_line(0, r, r == 0); wsync(); }         // 181-190
  stx(GRP0); stx(GRP1); wsync();                                             // 191

  // ---- into overscan
  lda(2); sta(VBLANK);
}

RAM_FUNC int elf_main(uint32_t* args)
{
  // Long ARM work goes first, while the boot code still has the 6507 parked.
  // Once the stream runs, the ARM may run only a few 6507 cycles ahead of
  // it (Stella: 6): any real work between two writes leaves the 6507
  // fetching an instruction that isn't there yet, and it jams. So all the
  // game's work, positions and score digits included, runs in overblank
  // (update), and the emitter only looks things up.
  build();
  pod[0] = pod[1] = (POD_MIN + POD_MAX) / 2;
  reserve[0] = reserve[1] = RES_MAX;
  serve();
  vcsJmp3();                    // PC starts near the end of the address space
  vcsLda2(0);
  for (int i = 0; i < 256; i++) vcsSta3(i);   // clear TIA and RIOT RAM
  vcsCopyOverblankToRiotRam();
  vcsWrite5(0x96, OB_VSYNC_ON);
  vcsWrite5(0x9e, OB_VSYNC_OFF);
  vcsWrite5(0xa6, OB_LINES);
  err = 0;
  while (1) frame();
}
