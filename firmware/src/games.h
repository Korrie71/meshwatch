#pragma once
// A handful of small time-fillers, drawn with the same renderer as the rest of
// the UI. Physics run on wall-clock dt (uiDt), so they feel the same at any
// frame rate. Controls are taps (A / B); hold B leaves, like everywhere else.
// Each game keeps a best score in flash.

static inline float frand() { return (float)rand() / (float)RAND_MAX; }
static void gBeep(int hz, int ms) { if (!muted) M5.Speaker.tone(hz, ms); }
static void gOver(const char* label, int score, int best) {
  char b[28];
  g::fill(0, 44, g::W, 46, C_BG, 150);
  g::textC(F_TITLE, g::W / 2, 52, label, C_TEXT);
  snprintf(b, sizeof(b), "%d   best %d", score, best);
  g::textC(F_BOLD, g::W / 2, 80, b, C_BRAND);
}
static void gScore(int s, int best) {
  char b[16];
  snprintf(b, sizeof(b), "%d", s);
  g::textR(F_BOLD, g::W - 10, HEAD_H + 6, b, C_TEXT);
  if (best >= 0) { snprintf(b, sizeof(b), "best %d", best); g::text(F_SMALL, 10, HEAD_H + 8, b, C_DIM); }
}

// ------------------------------------------------------------------- Dash
static const int DASH_GND = 114;
static float dashY, dashVy, dashSpeed, dashScore, dashSpawn, dashScroll;
static int dashJumps;
static bool dashDead, dashReq;
static uint16_t hsDash = 0;
struct Post { float x; int w, h; };
static Post dashPost[6];
static int dashPostN;

static void dashReset() {
  dashY = dashVy = dashScore = dashScroll = 0; dashJumps = 0; dashDead = dashReq = false;
  dashSpeed = 92; dashSpawn = 0.9f; dashPostN = 0;
  hsDash = uiPrefs.getUShort("hsdash", 0);
}
static void drawDash() {
  float dt = uiDt;
  header("Dash");
  hints = {dashDead ? "retry" : "jump", nullptr, nullptr, "back"};
  if (!dashDead) {
    uiMoving = true;
    if (dashReq && dashJumps < 2) { dashVy = -232; dashJumps++; gBeep(1600 + dashJumps * 300, 32); }
    dashReq = false;
    dashVy += 560 * dt; dashY += dashVy * dt;
    if (dashY > 0) { dashY = 0; dashVy = 0; dashJumps = 0; }
    dashSpeed += 7 * dt; dashScore += dt * 10; dashSpawn -= dt; dashScroll += dashSpeed * dt * 0.5f;
    if (dashSpawn <= 0 && dashPostN < 6) {
      Post& p = dashPost[dashPostN++];
      p.x = 248; p.w = 7 + rand() % 7; p.h = 12 + rand() % 18;
      dashSpawn = 0.75f + frand() * 0.8f - fminf(dashSpeed - 92, 70) * 0.004f;
    }
    for (int i = 0; i < dashPostN; i++) dashPost[i].x -= dashSpeed * dt;
    while (dashPostN && dashPost[0].x < -20) memmove(dashPost, dashPost + 1, (--dashPostN) * sizeof(Post));
  } else uiAmbient = true;
  g::line(0, DASH_GND, g::W, DASH_GND, 2, C_FAINT);
  for (int i = 0; i < 8; i++) { float x = g::W - fmodf(dashScroll + i * 34, g::W + 34); g::line(x, DASH_GND + 3, x + 10, DASH_GND + 3, 2, C_SURF); }
  for (int i = 0; i < dashPostN; i++) { Post& p = dashPost[i]; g::rrect(p.x, DASH_GND - p.h, p.w, p.h, 2, dashDead ? C_FAINT : C_BAD); }
  float px = 34, size = 13, top = DASH_GND + dashY - size;
  g::blob(px + size / 2, top + size / 2, size / 2, dashDead ? C_DIM : C_BRAND);
  g::disc(px + size / 2 + 2.5f, top + 4, 1.6f, C_INK);
  if (!dashDead)
    for (int i = 0; i < dashPostN; i++) {
      Post& p = dashPost[i];
      if (px + size - 2 > p.x && px + 2 < p.x + p.w && DASH_GND + dashY > DASH_GND - p.h) {
        dashDead = true; gBeep(220, 180);
        if ((uint16_t)dashScore > hsDash) { hsDash = dashScore; uiPrefs.putUShort("hsdash", hsDash); }
      }
    }
  gScore((int)dashScore, hsDash);
  if (dashDead) gOver("Game over", (int)dashScore, hsDash);
}

// ------------------------------------------------------------------ Snake
#define SN_CELL 8
#define SN_MAX 260
static int snX[SN_MAX], snY[SN_MAX], snLen, snDir, snFx, snFy, snTurn;
static int snCols, snRows, snOx, snOy;
static float snAcc;
static bool snDead;
static uint16_t hsSnake = 0;
static void snFood() {
  for (int t = 0; t < 200; t++) {
    int fx = rand() % snCols, fy = rand() % snRows, ok = 1;
    for (int i = 0; i < snLen; i++) if (snX[i] == fx && snY[i] == fy) { ok = 0; break; }
    if (ok) { snFx = fx; snFy = fy; return; }
  }
}
static void snakeReset() {
  snOx = 8; snOy = HEAD_H + 6;
  snCols = (g::W - snOx - 8) / SN_CELL; snRows = (g::H - snOy - 8) / SN_CELL;
  snLen = 4; snDir = 0; snTurn = 0; snAcc = 0; snDead = false;
  for (int i = 0; i < snLen; i++) { snX[i] = 6 - i; snY[i] = snRows / 2; }
  hsSnake = uiPrefs.getUShort("hssnake", 0);
  snFood();
}
static void snStep() {
  if (snTurn) { snDir = (snDir + snTurn + 4) % 4; snTurn = 0; }
  int hx = snX[0] + (snDir == 0) - (snDir == 2), hy = snY[0] + (snDir == 1) - (snDir == 3);
  if (hx < 0 || hy < 0 || hx >= snCols || hy >= snRows) snDead = true;
  else for (int i = 0; i < snLen; i++) if (snX[i] == hx && snY[i] == hy) { snDead = true; break; }
  if (snDead) { gBeep(220, 180); if (snLen - 4 > (int)hsSnake) { hsSnake = snLen - 4; uiPrefs.putUShort("hssnake", hsSnake); } return; }
  bool grow = (hx == snFx && hy == snFy);
  for (int i = (grow ? snLen : snLen - 1); i > 0; i--) { snX[i] = snX[i - 1]; snY[i] = snY[i - 1]; }
  if (grow && snLen < SN_MAX - 1) snLen++;
  snX[0] = hx; snY[0] = hy;
  if (grow) { gBeep(1900, 40); snFood(); }
}
static void drawSnake() {
  header("Snake");
  hints = {snDead ? "again" : "left", snDead ? nullptr : "right", nullptr, "back"};
  if (!snDead) {
    uiMoving = true;
    float step = fmaxf(0.075f, 0.14f - snLen * 0.0016f);
    snAcc += uiDt; int guard = 0;
    while (snAcc >= step && !snDead && guard++ < 4) { snAcc -= step; snStep(); }
  } else uiAmbient = true;
  g::rrect(snOx - 3, snOy - 3, snCols * SN_CELL + 6, snRows * SN_CELL + 6, 5, C_SURF, 90);
  g::disc(snOx + snFx * SN_CELL + SN_CELL / 2.0f, snOy + snFy * SN_CELL + SN_CELL / 2.0f, SN_CELL / 2.0f - 1, C_AMBER);
  for (int i = 0; i < snLen; i++)
    g::rrect(snOx + snX[i] * SN_CELL + 1, snOy + snY[i] * SN_CELL + 1, SN_CELL - 2, SN_CELL - 2, 2, snDead ? C_DIM : i == 0 ? C_TEXT : C_BRAND);
  gScore(snLen - 4, hsSnake);
  if (snDead) gOver("Game over", snLen - 4, hsSnake);
}

// ---------------------------------------------------------------- Breakout
#define BK_COLS 7
#define BK_ROWS 4
static bool bkBrick[BK_COLS * BK_ROWS];
static float bkPad, bkTgt, bkBx, bkBy, bkVx, bkVy, bkFieldX = 6, bkFieldW = 228;
static int bkScore, bkLeft;
static bool bkDead;
static uint16_t hsBrick = 0;
static void bkBoard() { for (int i = 0; i < BK_COLS * BK_ROWS; i++) bkBrick[i] = true; bkLeft = BK_COLS * BK_ROWS; }
static void brickReset() {
  bkPad = bkTgt = g::W / 2.0f; bkScore = 0; bkDead = false;
  bkBx = g::W / 2.0f; bkBy = 96; bkVx = 70; bkVy = -115;
  bkBoard(); hsBrick = uiPrefs.getUShort("hsbrick", 0);
}
static void drawBreakout() {
  float dt = fminf(uiDt, 0.05f);
  header("Breakout");
  hints = {bkDead ? "again" : "left", bkDead ? nullptr : "right", nullptr, "back"};
  const float padW = 38, padY = 126, bw = bkFieldW / BK_COLS, by0 = HEAD_H + 8, bh = 9;
  if (!bkDead) {
    uiMoving = true;
    bkTgt = fminf(fmaxf(bkTgt, bkFieldX + padW / 2), bkFieldX + bkFieldW - padW / 2);
    bkPad += (bkTgt - bkPad) * fminf(1.0f, 14 * dt);
    bkBx += bkVx * dt; bkBy += bkVy * dt;
    if (bkBx < bkFieldX + 3) { bkBx = bkFieldX + 3; bkVx = fabsf(bkVx); }
    if (bkBx > bkFieldX + bkFieldW - 3) { bkBx = bkFieldX + bkFieldW - 3; bkVx = -fabsf(bkVx); }
    if (bkBy < by0 - 2) { bkBy = by0 - 2; bkVy = fabsf(bkVy); }
    if (bkVy > 0 && bkBy > padY - 4 && bkBy < padY + 4 && bkBx > bkPad - padW / 2 - 2 && bkBx < bkPad + padW / 2 + 2) {
      bkVy = -fabsf(bkVy); bkVx += (bkBx - bkPad) * 2.4f; bkVx = fminf(fmaxf(bkVx, -150), 150); gBeep(1400, 25);
    }
    for (int r = 0; r < BK_ROWS; r++)
      for (int c = 0; c < BK_COLS; c++) {
        int i = r * BK_COLS + c; if (!bkBrick[i]) continue;
        float x = bkFieldX + c * bw, y = by0 + r * (bh + 3);
        if (bkBx > x && bkBx < x + bw - 2 && bkBy > y && bkBy < y + bh) {
          bkBrick[i] = false; bkLeft--; bkScore++; bkVy = -bkVy; gBeep(1700 + r * 120, 25);
          if ((uint16_t)bkScore > hsBrick) { hsBrick = bkScore; uiPrefs.putUShort("hsbrick", hsBrick); }
          break;
        }
      }
    if (bkLeft == 0) { bkBoard(); bkBy = 96; bkVy = -fabsf(bkVy) - 6; gBeep(2200, 120); }
    if (bkBy > g::H + 6) { bkDead = true; gBeep(220, 180); }
  } else uiAmbient = true;
  for (int r = 0; r < BK_ROWS; r++)
    for (int c = 0; c < BK_COLS; c++) {
      if (!bkBrick[r * BK_COLS + c]) continue;
      uint16_t col = bkDead ? C_FAINT : r == 0 ? C_BAD : r == 1 ? C_AMBER : C_BRAND;
      g::rrect(bkFieldX + c * bw + 1, by0 + r * (bh + 3), bw - 2, bh, 2, col);
    }
  g::rrect(bkPad - padW / 2, padY, padW, 4, 2, bkDead ? C_DIM : C_TEXT);
  g::disc(bkBx, bkBy, 2.6f, bkDead ? C_DIM : C_BRAND);
  gScore(bkScore, hsBrick);
  if (bkDead) gOver("Game over", bkScore, hsBrick);
}

// ------------------------------------------------------------------ Dodge
#define DG_MAX 7
static float dgX, dgTgt, dgSpeed, dgScore, dgSpawn;
static struct { float x, y; int w; } dgB[DG_MAX];
static int dgN;
static bool dgDead;
static uint16_t hsDodge = 0;
static void dodgeReset() {
  dgX = dgTgt = g::W / 2.0f; dgSpeed = 90; dgScore = 0; dgSpawn = 0.6f; dgN = 0; dgDead = false;
  hsDodge = uiPrefs.getUShort("hsdodge", 0);
}
static void drawDodge() {
  float dt = fminf(uiDt, 0.05f);
  header("Dodge");
  hints = {dgDead ? "again" : "left", dgDead ? nullptr : "right", nullptr, "back"};
  const float py = 122, pw = 16;
  if (!dgDead) {
    uiMoving = true;
    dgTgt = fminf(fmaxf(dgTgt, 8 + pw / 2), g::W - 8 - pw / 2);
    dgX += (dgTgt - dgX) * fminf(1.0f, 16 * dt);
    dgSpeed += 6 * dt; dgScore += dt * 10; dgSpawn -= dt;
    if (dgSpawn <= 0 && dgN < DG_MAX) { auto& b = dgB[dgN++]; b.w = 12 + rand() % 22; b.x = 8 + frand() * (g::W - 16 - b.w); b.y = HEAD_H; dgSpawn = 0.55f - fminf(dgSpeed - 90, 60) * 0.004f; }
    for (int i = 0; i < dgN; i++) dgB[i].y += dgSpeed * dt;
    while (dgN && dgB[0].y > g::H + 10) { memmove(dgB, dgB + 1, (--dgN) * sizeof(dgB[0])); }
    for (int i = 0; i < dgN; i++)
      if (dgB[i].y + 8 > py - 6 && dgB[i].y < py + 6 && dgX + pw / 2 > dgB[i].x && dgX - pw / 2 < dgB[i].x + dgB[i].w) {
        dgDead = true; gBeep(220, 180);
        if ((uint16_t)dgScore > hsDodge) { hsDodge = dgScore; uiPrefs.putUShort("hsdodge", hsDodge); }
      }
  } else uiAmbient = true;
  for (int i = 0; i < dgN; i++) g::rrect(dgB[i].x, dgB[i].y, dgB[i].w, 8, 2, dgDead ? C_FAINT : C_BAD);
  // player: a little chevron
  g::blob(dgX, py, 7, dgDead ? C_DIM : C_BRAND);
  g::disc(dgX, py - 1, 1.6f, C_INK);
  gScore((int)dgScore, hsDodge);
  if (dgDead) gOver("Game over", (int)dgScore, hsDodge);
}

// ------------------------------------------------------------------- Pong
static float pgY, pgTgt, pgAiY, pgBx, pgBy, pgVx, pgVy;
static int pgScore;
static bool pgDead;
static uint16_t hsPong = 0;
static void pgServe(int dir) { pgBx = g::W / 2.0f; pgBy = (HEAD_H + g::H) / 2.0f; pgVx = dir * 112; pgVy = (frand() - 0.5f) * 120; }
static void pongReset() {
  pgY = pgTgt = pgAiY = (HEAD_H + g::H) / 2.0f; pgScore = 0; pgDead = false;
  hsPong = uiPrefs.getUShort("hspong", 0); pgServe(1);
}
static void drawPong() {
  float dt = fminf(uiDt, 0.05f);
  header("Pong");
  hints = {pgDead ? "again" : "up", pgDead ? nullptr : "down", nullptr, "back"};
  const float top = HEAD_H + 4, bot = g::H - 4, ph = 26, px = 12, ax = g::W - 12;
  if (!pgDead) {
    uiMoving = true;
    pgTgt = fminf(fmaxf(pgTgt, top + ph / 2), bot - ph / 2);
    pgY += (pgTgt - pgY) * fminf(1.0f, 15 * dt);
    float aiSpeed = 150 + pgScore * 3;                 // keeps up: you lose by your own miss
    if (pgAiY < pgBy - 2) pgAiY += aiSpeed * dt; else if (pgAiY > pgBy + 2) pgAiY -= aiSpeed * dt;
    pgAiY = fminf(fmaxf(pgAiY, top + ph / 2), bot - ph / 2);
    pgBx += pgVx * dt; pgBy += pgVy * dt;
    if (pgBy < top + 2) { pgBy = top + 2; pgVy = fabsf(pgVy); }
    if (pgBy > bot - 2) { pgBy = bot - 2; pgVy = -fabsf(pgVy); }
    if (pgVx < 0 && pgBx < px + 6 && pgBx > px && pgBy > pgY - ph / 2 - 2 && pgBy < pgY + ph / 2 + 2) {
      pgVx = fabsf(pgVx) + 6; pgVy += (pgBy - pgY) * 3.0f; pgScore++; gBeep(1500, 25);
      if ((uint16_t)pgScore > hsPong) { hsPong = pgScore; uiPrefs.putUShort("hspong", hsPong); }
    }
    if (pgVx > 0 && pgBx > ax - 6 && pgBx < ax && pgBy > pgAiY - ph / 2 - 2 && pgBy < pgAiY + ph / 2 + 2) { pgVx = -fabsf(pgVx); pgVy += (pgBy - pgAiY) * 2.5f; }
    if (pgBx < 4) { pgDead = true; gBeep(220, 180); }
    if (pgBx > g::W - 4) pgServe(-1);                   // AI missed (rare): free point, re-serve
  } else uiAmbient = true;
  g::rrect(px - 2, pgY - ph / 2, 4, ph, 2, pgDead ? C_DIM : C_TEXT);
  g::rrect(ax - 2, pgAiY - ph / 2, 4, ph, 2, pgDead ? C_DIM : C_FAINT);
  for (float y = top; y < bot; y += 10) g::line(g::W / 2, y, g::W / 2, y + 5, 1, C_SURF);
  g::disc(pgBx, pgBy, 2.6f, pgDead ? C_DIM : C_BRAND);
  gScore(pgScore, hsPong);
  if (pgDead) gOver("Game over", pgScore, hsPong);
}

// ------------------------------------------------------------------ picker
#define GAME_COUNT 5
static int gamePick = 0;
static const char* const GAME_NAME[GAME_COUNT] = {"Dash", "Snake", "Breakout", "Dodge", "Pong"};
static const char* const GAME_HS[GAME_COUNT] = {"hsdash", "hssnake", "hsbrick", "hsdodge", "hspong"};
static const Screen GAME_SCR[GAME_COUNT] = {SCR_DASH, SCR_SNAKE, SCR_BREAKOUT, SCR_DODGE, SCR_PONG};
static void gameStart(int i) {
  switch (i) {
    case 0: dashReset(); break; case 1: snakeReset(); break; case 2: brickReset(); break;
    case 3: dodgeReset(); break; case 4: pongReset(); break;
  }
  openScreen(GAME_SCR[i]);
}
static void drawGames() {
  header("Games");
  hints = {"play", "next", nullptr, "back"};
  for (int i = 0; i < GAME_COUNT; i++) {
    int y = 28 + i * 21;
    bool on = gamePick == i;
    g::rrect(8, y, g::W - 16, 19, 5, on ? C_SEL : C_SURF, on ? 255 : 120);
    if (on) g::rrect(8, y, 3, 19, 2, C_BRAND);
    g::text(F_BOLD, 18, y + 4, GAME_NAME[i], on ? C_TEXT : C_DIM);
    char b[16]; snprintf(b, sizeof(b), "best %d", uiPrefs.getUShort(GAME_HS[i], 0));
    g::textR(F_SMALL, g::W - 16, y + 6, b, on ? C_BRAND : C_FAINT);
  }
}
