// Runs the real interface (src/ui.h) on a PC against made-up detections.
//
// usage: sim OUT.rgb565 < script      script: one command per line
//   a b A B      click A/B, hold A/B          wait MS     let time pass
//   shot NAME    save NAME.ppm                rec 0|1     append frames to OUT at 60 fps
//   dev CAT METHOD CONF RSSI DETAIL           alert N     raise the alert for device N
//   radio STATE  0 none 1 search 2 connect 3 bad PIN 4 sky 5 ready
//   ap SEC PMF WPS CLIENTS NAME   add an access point (SEC 0-6, PMF 0-2)
//   msg TEXT     incoming message             follow N | convoy N | clear | hear
#include "../src/ui.h"

uint32_t simNow = 1000;
static bool freeze = false;

// ----------------------------------------------------- a pretend mesh radio
namespace mesh {
static State st = SEARCHING;
static bool has = false;
static Conv convs[MESH_MAX_CONVS];
static Msg ring[MESH_MAX_MSGS];
static int nMsg = 0;
static uint32_t pinCode = 123456;
static void add(int c, uint8_t s, const char* t) {
  if (nMsg == MESH_MAX_MSGS) { memmove(ring, ring + 1, sizeof(Msg) * --nMsg); }
  Msg& m = ring[nMsg++]; m = {}; m.conv = c; m.state = s; m.at = simNow + nMsg; strlcpy(m.text, t, sizeof(m.text));
}
static void fill() {
  static const char* N[] = {"Public", "Team", "Alex", "North Post", "Hill Repeater", "Sam"};
  for (int i = 0; i < 6; i++) { convs[i] = {}; convs[i].used = true; convs[i].channel = i < 2; convs[i].chIdx = i; strlcpy(convs[i].name, N[i], 24); }
  add(1, MS_IN, "Alex: anyone near the station?"); add(1, MS_DELIVERED, "On my way");
  add(1, MS_IN, "Sam: two cameras on the north side, one new since last week");
  add(1, MS_SENT, "Camera spotted here"); convs[1].unread = 2; convs[2].unread = 1;
}
State state() { return st; }
const char* radioName() { return st == READY ? "Wio Tracker" : ""; }
const char* savedName() { return has ? "Wio Tracker" : ""; }
Conv& conv(int i) { return convs[i]; }
int order(int* o) { int n = 0; for (int i = 0; i < MESH_MAX_CONVS; i++) if (convs[i].used) o[n++] = i; return n; }
const Msg* message(int c, int k) { for (int i = nMsg - 1; i >= 0; i--) if (ring[i].conv == c && k-- == 0) return &ring[i]; return nullptr; }
void markRead(int c) { convs[c].unread = 0; }
int unreadTotal() { int n = 0; for (auto& c : convs) n += c.unread; return n; }
bool send(int c, const char* t) { if (st != READY) return false; add(c, MS_QUEUED, t); return true; }
uint32_t pin() { return pinCode; }
void setPin(uint32_t p) { pinCode = p; }
uint32_t epoch() { return st == READY ? 1798714920 : 0; }
bool announce() { return true; }
Announce announceState() { return AN_IDLE; }
int radios(Radio* o, int m) {
  if (!has) return 0;
  static const char* N[] = {"MeshCore-Wio", "MeshCore-T114", "MeshCore-Heltec"};
  for (int i = 0; i < 3 && i < m; i++) { strlcpy(o[i].name, N[i], 24); o[i].rssi = -48 - i * 14; o[i].slot = i; }
  return 3;
}
void choose(int) { has = true; st = CONNECTING; }
bool hasRadio() { return has; }
void forget() { has = false; st = SEARCHING; }
}  // namespace mesh

static void applyStealth() { if (stealthOn) muted = true; }
static int convoyUnits() { int n = 0; for (auto& d : devs) n += d.used && !fixedCat(d.cat) && d.minutes >= 2; return n; }

static FILE* rec = nullptr;
static bool recording = false;
static uint16_t frame[g::W * g::H], prev[g::W * g::H];

static void step(Input in = {}) {
  if (!freeze) for (auto& d : devs) if (d.used) {      // everything keeps being heard, a little noisy
    if ((simNow / 16 + d.id * 7) % 23 == 0) { d.last = simNow; d.rssi = constrain(d.rssi + rand() % 5 - 2, -92, -38); d.peak = max(d.peak, d.rssi); }
  }
  handleInput(in);
  drawFrame(simNow);
  if (recording && rec) fwrite(frame, 2, g::W * g::H, rec);
  simNow += 16;
}
static void press(bool isA, bool hold) {
  uint32_t t0 = simNow, len = hold ? HOLD_MS + 20 : 90;
  while (simNow - t0 < len) { Input in = {}; (isA ? in.aMs : in.bMs) = simNow - t0 + 1; step(in); }
  Input in = {};
  (isA ? (hold ? in.aHold : in.a) : (hold ? in.bHold : in.b)) = true;
  step(in);
}
static void shot(const char* name) {
  char p[256]; snprintf(p, sizeof(p), "%s.ppm", name);
  FILE* f = fopen(p, "wb"); if (!f) { perror(p); exit(1); }
  fprintf(f, "P6 240 135 255\n");
  for (uint16_t s : frame) {
    uint16_t v = g::swap(s);
    uint8_t c[3] = {(uint8_t)((v >> 11) * 255 / 31), (uint8_t)(((v >> 5) & 63) * 255 / 63), (uint8_t)((v & 31) * 255 / 31)};
    fwrite(c, 1, 3, f);
  }
  fclose(f);
}

int main(int argc, char** argv) {
  setZone(0);
  g::fb = frame; prevFb = prev;
  if (argc > 1) rec = fopen(argv[1], "wb");
  batLevel = 72;
  radarInit();
  char ln[256];
  int nth = 0;
  while (fgets(ln, sizeof(ln), stdin)) {
    ln[strcspn(ln, "\n")] = 0;
    char cmd[32] = ""; int used = 0;
    if (sscanf(ln, "%31s %n", cmd, &used) < 1 || cmd[0] == '#') continue;
    char* arg = ln + used;
    if (!strcmp(cmd, "a")) press(true, false);
    else if (!strcmp(cmd, "b")) press(false, false);
    else if (!strcmp(cmd, "A")) press(true, true);
    else if (!strcmp(cmd, "B")) press(false, true);
    else if (!strcmp(cmd, "half")) { for (uint32_t t = 1; t < 330; t += 16) { Input in = {}; in.bMs = t; step(in); } }   // B half held
    else if (!strcmp(cmd, "wait")) { uint32_t e = simNow + atoi(arg); while (simNow < e) step(); }
    else if (!strcmp(cmd, "shot")) shot(arg);
    else if (!strcmp(cmd, "rec")) recording = atoi(arg);
    else if (!strcmp(cmd, "splash")) for (int i = 0; i <= 80; i++) { drawSplash(i / 80.0f); if (recording && rec) fwrite(frame, 2, g::W * g::H, rec); simNow += 16; if (i == 30 && *arg) shot(arg); }
    else if (!strcmp(cmd, "home")) goHome();
    else if (!strcmp(cmd, "dev")) {
      int c, m, cf, rs, off = 0; sscanf(arg, "%d %d %d %d %n", &c, &m, &cf, &rs, &off);
      Dev& d = devs[nth]; d = {}; d.used = true; d.id = nextId++; d.cat = c; d.method = m; d.conf = cf; d.rssi = d.peak = rs;
      d.first = d.last = simNow; d.minutes = 1; uint8_t mac[6] = {2, 0x7b, (uint8_t)(nth * 41), 0x44, (uint8_t)(nth * 67), (uint8_t)nth};
      memcpy(d.mac, mac, 6); strlcpy(d.detail, arg + off, sizeof(d.detail)); nth++;
    }
    else if (!strcmp(cmd, "alert")) { bannerDev = atoi(arg); bannerConv = -1; bannerConvoy = 0; bannerUntil = simNow + BANNER_MS; }
    else if (!strcmp(cmd, "convoy")) { bannerConvoy = atoi(arg); bannerUntil = simNow + BANNER_MS; }
    else if (!strcmp(cmd, "follow")) { Dev& d = devs[atoi(arg)]; d.persist = true; d.minutes = 6; }
    else if (!strcmp(cmd, "rssi")) { int i, v; sscanf(arg, "%d %d", &i, &v); devs[i].rssi = v; if (v > devs[i].peak) devs[i].peak = v; }
    else if (!strcmp(cmd, "radio")) { int s = atoi(arg); mesh::has = s > 0; mesh::st = s ? (mesh::State)(s - 1) : mesh::SEARCHING; if (s == 5 && !mesh::nMsg) mesh::fill(); }
    else if (!strcmp(cmd, "msg")) { mesh::add(1, mesh::MS_IN, arg); mesh::convs[1].unread++; bannerConv = 1; bannerConvoy = 0; bannerTeam = !strncmp(arg, "[MW]", 4); if (!(screen == SCR_THREAD)) bannerUntil = simNow + BANNER_MS; }
    else if (!strcmp(cmd, "lock")) { lockOn = locked = true; lockPin = 111111; startTyping(TYPE_UNLOCK); }
    else if (!strcmp(cmd, "ap")) {
      net::ApSeen a = {}; int sec = 0, pmf = 0, wps = 0, cl = 0, off = 0;
      sscanf(arg, "%d %d %d %d %n", &sec, &pmf, &wps, &cl, &off);
      static uint8_t seq = 0; seq++;
      uint8_t b[6] = {0x24, 0xa4, 0x3c, 0x55, 0x66, seq}; memcpy(a.bssid, b, 6);
      strlcpy(a.ssid, arg + off, sizeof(a.ssid));
      a.channel = 1 + seq % 11; a.rssi = -38 - seq * 3; a.sec = sec; a.pmf = pmf; a.wps = wps;
      a.cipher = sec >= net::SEC_WPA2 ? net::CIP_CCMP : sec == net::SEC_WPA ? net::CIP_TKIP : net::CIP_NONE;
      net::apSubmit(a);
      for (int i = 0; i < cl; i++) { net::ApSeen c = {}; c.kind = 1; memcpy(c.bssid, b, 6); c.client[3] = i + 1; c.client[5] = seq; net::apSubmit(c); }
    }
    else if (!strcmp(cmd, "theme")) applyTheme(atoi(arg));
    else if (!strcmp(cmd, "chan")) { int c, v; sscanf(arg, "%d %d", &c, &v); if (c >= 1 && c <= 13) chanLoad[c] = v; }
    else if (!strcmp(cmd, "netalert")) { bannerAlert = true; bannerConvoy = 0; bannerConv = -1; bannerDev = -1;
      int k = atoi(arg); strlcpy(alertTitle, k == 1 ? "Evil twin" : "Network weakened", sizeof(alertTitle));
      strlcpy(alertLine, k == 1 ? "Another radio is using your network's name" : "Protected Management Frames turned off", sizeof(alertLine));
      bannerUntil = simNow + BANNER_MS + 2500; }
    else if (!strcmp(cmd, "mine")) { int i = net::findAp((const uint8_t*)""); for (auto& x : net::aps) if (x.used && !strcmp(x.ssid, arg)) { net::setMine(x, true); break; } }
    else if (!strcmp(cmd, "clear")) { clearDevs(); nth = 0; for (auto& x : net::aps) x = {}; net::myPinned = false; }
    else if (!strcmp(cmd, "freeze")) freeze = atoi(arg);
    else { fprintf(stderr, "unknown command: %s\n", cmd); return 1; }
  }
  return 0;
}
