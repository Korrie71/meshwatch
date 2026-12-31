#pragma once
// Two small time-fillers, drawn with the same renderer as the rest of the UI.
// Physics run on wall-clock dt (uiDt), so they feel the same at any frame rate.
// Both keep a best score in flash. Hold B leaves, like everywhere else.

static int gamePick = 0;                              // 0 = Dash, 1 = Snake

static inline float frand() { return (float)rand() / (float)RAND_MAX; }
static void gBeep(int hz, int ms) { if (!muted) M5.Speaker.tone(hz, ms); }

// ------------------------------------------------------------------- Dash
// A one-button runner: tap A to jump (twice for a double jump), clear the posts.
static const int DASH_GND = 114;
static float dashY, dashVy, dashSpeed, dashScore, dashSpawn;
static int dashJumps;
static bool dashDead, dashReq;
static uint16_t hsDash = 0;
struct Post { float x; int w, h; };
static Post dashPost[6];
static int dashPostN;

static void dashReset() {
  dashY = 0; dashVy = 0; dashJumps = 0; dashDead = false; dashReq = false;
  dashSpeed = 92; dashScore = 0; dashSpawn = 0.9f; dashPostN = 0;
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
    dashVy += 560 * dt;
    dashY += dashVy * dt;
    if (dashY > 0) { dashY = 0; dashVy = 0; dashJumps = 0; }

    dashSpeed += 7 * dt;
    dashScore += dt * 10;
    dashSpawn -= dt;
    if (dashSpawn <= 0 && dashPostN < 6) {
      Post& p = dashPost[dashPostN++];
      p.x = 248; p.w = 7 + rand() % 7; p.h = 12 + rand() % 18;
      dashSpawn = 0.75f + frand() * 0.8f - fminf(dashSpeed - 92, 70) * 0.004f;
    }
    for (int i = 0; i < dashPostN; i++) dashPost[i].x -= dashSpeed * dt;
    while (dashPostN && dashPost[0].x < -20) { memmove(dashPost, dashPost + 1, (--dashPostN) * sizeof(Post)); }
  } else uiAmbient = true;

  // ground + a couple of parallax ticks
  g::line(0, DASH_GND, g::W, DASH_GND, 2, C_FAINT);
  static float scroll = 0; if (!dashDead) scroll += dashSpeed * dt * 0.5f;
  for (int i = 0; i < 8; i++) { float x = g::W - fmodf(scroll + i * 34, g::W + 34); g::line(x, DASH_GND + 3, x + 10, DASH_GND + 3, 2, C_SURF); }

  // posts
  for (int i = 0; i < dashPostN; i++) { Post& p = dashPost[i]; g::rrect(p.x, DASH_GND - p.h, p.w, p.h, 2, dashDead ? C_FAINT : C_BAD); }

  // runner (a brand bead with a little squash on landing)
  float px = 34, size = 13;
  float top = DASH_GND + dashY - size;
  g::blob(px + size / 2, top + size / 2, size / 2, dashDead ? C_DIM : C_BRAND);
  g::disc(px + size / 2 + 2.5f, top + 4, 1.6f, C_INK);

  // collision
  if (!dashDead)
    for (int i = 0; i < dashPostN; i++) {
      Post& p = dashPost[i];
      if (px + size - 2 > p.x && px + 2 < p.x + p.w && DASH_GND + dashY > DASH_GND - p.h) {
        dashDead = true; gBeep(220, 180);
        if ((uint16_t)dashScore > hsDash) { hsDash = dashScore; uiPrefs.putUShort("hsdash", hsDash); }
      }
    }

  char buf[24];
  snprintf(buf, sizeof(buf), "%d", (int)dashScore);
  g::textR(F_BOLD, g::W - 10, HEAD_H + 6, buf, C_TEXT);
  snprintf(buf, sizeof(buf), "best %d", hsDash);
  g::text(F_SMALL, 10, HEAD_H + 8, buf, C_DIM);

  if (dashDead) {
    g::fill(0, 44, g::W, 46, C_BG, 150);
    g::textC(F_TITLE, g::W / 2, 52, "Game over", C_TEXT);
    snprintf(buf, sizeof(buf), "%d   best %d", (int)dashScore, hsDash);
    g::textC(F_BOLD, g::W / 2, 80, buf, C_BRAND);
  }
}

// ------------------------------------------------------------------ Snake
// A tight classic: A turns left, B turns right, eat the dot, don't bite yourself.
#define SN_CELL 8
#define SN_MAX 260
static int snX[SN_MAX], snY[SN_MAX], snLen, snDir, snFx, snFy, snTurn;
static int snCols, snRows, snOx, snOy;
static float snAcc;
static bool snDead;
static uint16_t hsSnake = 0;

static void snFood() {
  for (int tries = 0; tries < 200; tries++) {
    int fx = rand() % snCols, fy = rand() % snRows, ok = 1;
    for (int i = 0; i < snLen; i++) if (snX[i] == fx && snY[i] == fy) { ok = 0; break; }
    if (ok) { snFx = fx; snFy = fy; return; }
  }
}

static void snakeReset() {
  snOx = 8; snOy = HEAD_H + 6;
  snCols = (g::W - snOx - 8) / SN_CELL;
  snRows = (g::H - snOy - 8) / SN_CELL;
  snLen = 4; snDir = 0; snTurn = 0; snAcc = 0; snDead = false;
  for (int i = 0; i < snLen; i++) { snX[i] = 6 - i; snY[i] = snRows / 2; }
  hsSnake = uiPrefs.getUShort("hssnake", 0);
  snFood();
}

static void snStep() {
  if (snTurn) { snDir = (snDir + snTurn + 4) % 4; snTurn = 0; }
  int hx = snX[0] + (snDir == 0) - (snDir == 2);
  int hy = snY[0] + (snDir == 1) - (snDir == 3);
  if (hx < 0 || hy < 0 || hx >= snCols || hy >= snRows) { snDead = true; gBeep(220, 180); }
  else for (int i = 0; i < snLen; i++) if (snX[i] == hx && snY[i] == hy) { snDead = true; gBeep(220, 180); break; }
  if (snDead) {
    if (snLen - 4 > (int)hsSnake) { hsSnake = snLen - 4; uiPrefs.putUShort("hssnake", hsSnake); }
    return;
  }
  bool grow = (hx == snFx && hy == snFy);
  if (!grow) for (int i = snLen - 1; i > 0; i--) { snX[i] = snX[i - 1]; snY[i] = snY[i - 1]; }
  else { for (int i = snLen; i > 0; i--) { snX[i] = snX[i - 1]; snY[i] = snY[i - 1]; } if (snLen < SN_MAX - 1) snLen++; }
  snX[0] = hx; snY[0] = hy;
  if (grow) { gBeep(1900, 40); snFood(); }
}

static void drawSnake() {
  header("Snake");
  hints = {snDead ? "again" : "left", snDead ? nullptr : "right", nullptr, "back"};
  if (!snDead) {
    uiMoving = true;
    float step = fmaxf(0.075f, 0.14f - snLen * 0.0016f);
    snAcc += uiDt;
    int guard = 0;
    while (snAcc >= step && !snDead && guard++ < 4) { snAcc -= step; snStep(); }
  } else uiAmbient = true;

  g::rrect(snOx - 3, snOy - 3, snCols * SN_CELL + 6, snRows * SN_CELL + 6, 5, C_SURF, 90);
  g::disc(snOx + snFx * SN_CELL + SN_CELL / 2.0f, snOy + snFy * SN_CELL + SN_CELL / 2.0f, SN_CELL / 2.0f - 1, C_AMBER);
  for (int i = 0; i < snLen; i++) {
    uint16_t c = snDead ? C_DIM : i == 0 ? C_TEXT : C_BRAND;
    g::rrect(snOx + snX[i] * SN_CELL + 1, snOy + snY[i] * SN_CELL + 1, SN_CELL - 2, SN_CELL - 2, 2, c);
  }
  char buf[24];
  snprintf(buf, sizeof(buf), "%d", snLen - 4);
  g::textR(F_BOLD, g::W - 10, HEAD_H + 6, buf, C_TEXT);
  if (snDead) {
    g::fill(0, 44, g::W, 46, C_BG, 150);
    g::textC(F_TITLE, g::W / 2, 52, "Game over", C_TEXT);
    snprintf(buf, sizeof(buf), "%d   best %d", snLen - 4, hsSnake);
    g::textC(F_BOLD, g::W / 2, 80, buf, C_BRAND);
  }
}

// ------------------------------------------------------------------ picker
static void drawGames() {
  header("Games");
  hints = {"play", "switch", nullptr, "back"};
  const char* titles[2] = {"Dash", "Snake"};
  const char* subs[2] = {"tap to jump the posts", "eat, grow, don't bite"};
  uint16_t best[2] = {hsDash ? hsDash : uiPrefs.getUShort("hsdash", 0),
                      hsSnake ? hsSnake : uiPrefs.getUShort("hssnake", 0)};
  for (int i = 0; i < 2; i++) {
    int y = 34 + i * 48;
    bool on = gamePick == i;
    g::rrect(10, y, g::W - 20, 42, 8, on ? C_SEL : C_SURF, on ? 255 : 150);
    if (on) g::rrect(10, y, 4, 42, 2, C_BRAND);
    g::text(F_BOLD, 22, y + 9, titles[i], on ? C_TEXT : C_DIM);
    g::text(F_SMALL, 22, y + 27, subs[i], C_FAINT);
    char b[20]; snprintf(b, sizeof(b), "best %d", best[i]);
    g::textR(F_SMALL, g::W - 24, y + 17, b, on ? C_BRAND : C_FAINT);
  }
}
