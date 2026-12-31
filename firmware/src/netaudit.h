// Passive Wi-Fi security audit.
//
// Reads what access points advertise about themselves in their beacons -- the
// RSN / WPA / WPS information elements -- and works out how each one is
// protected. Nothing is transmitted: this only listens, like the rest of the
// detector. It answers "how safe is my network, and what would an attacker
// find", including whether the network requires Protected Management Frames
// (802.11w) and so whether a deauthentication attack would work on it at all.
#pragma once
#include <Arduino.h>

namespace net {

enum Sec : uint8_t { SEC_OPEN, SEC_WEP, SEC_WPA, SEC_WPA2, SEC_WPA23, SEC_WPA3, SEC_OWE };
enum Pmf : uint8_t { PMF_NONE, PMF_CAPABLE, PMF_REQUIRED };
enum Cipher : uint8_t { CIP_NONE, CIP_WEP, CIP_TKIP, CIP_CCMP, CIP_GCMP, CIP_MIXED };

static const char* const SEC_NAME[] = {"Open", "WEP", "WPA", "WPA2", "WPA2/3", "WPA3", "Enhanced Open"};
static const char* const CIP_NAME[] = {"", "WEP", "TKIP", "CCMP", "GCMP", "TKIP+CCMP"};

#define MAX_APS         24
#define CLIENTS_PER_AP  12

struct Ap {
  bool     used;
  uint8_t  bssid[6];
  char     ssid[33];
  uint8_t  channel;
  int8_t   rssi, peak;
  uint32_t first, last;
  uint8_t  sec, cipher, pmf;
  bool     enterprise, wps, wpsLocked, hidden, mine, evilTwin;
  uint16_t clients[CLIENTS_PER_AP];
  uint8_t  clientN;
};

// A sighting passed from the Wi-Fi task to the main loop, which merges it into
// the table. Either a beacon (kind 0) or a client talking to an AP (kind 1).
struct ApSeen {
  uint8_t kind;
  uint8_t bssid[6], client[6];
  char     ssid[33];
  uint8_t  channel;
  int8_t   rssi;
  uint8_t  sec, cipher, pmf;
  bool     enterprise, wps, wpsLocked, hidden;
};

static Ap aps[MAX_APS];
static uint8_t myBssid[6];
static bool myPinned = false;
static char myName[33] = "";

// Watch of the pinned network: an alert if it is impersonated (evil twin) or
// its own protection weakens. Compared against the posture seen when pinned.
static uint8_t baseSec = 0, basePmf = 0;
static bool baseWps = false, weakFired = false;
static uint8_t watchKind = 0;                 // 0 none, 1 evil twin, 2 weakened
static char watchText[72] = "";
static uint32_t watchAt = 0;
static uint8_t lastEvil[6] = {0};
#define WATCH_COOLDOWN 300000
static int takeWatch() { int k = watchKind; watchKind = 0; return k; }

// 00:0F:AC (RSN) / 00:50:F2 (WPA, WPS) suite selectors.
static inline bool oui(const uint8_t* p, uint8_t a, uint8_t b, uint8_t c) {
  return p[0] == a && p[1] == b && p[2] == c;
}

// Read a count-prefixed list of 4-byte suite selectors, advancing *o. Returns
// whether it stayed within the element, and reports which suite types appeared.
static bool suites(const uint8_t* b, int l, int* o, uint8_t rsn, uint16_t* seen) {
  if (*o + 2 > l) return false;
  int n = b[*o] | (b[*o + 1] << 8);
  *o += 2;
  if (n > 16 || *o + n * 4 > l) return false;
  for (int i = 0; i < n; i++, *o += 4)
    if (oui(b + *o, rsn ? 0x00 : 0x00, rsn ? 0x0F : 0x50, rsn ? 0xAC : 0xF2))
      *seen |= 1 << (b[*o + 3] < 16 ? b[*o + 3] : 0);
  return true;
}

// Fill cipher / akm / pmf from an RSN (rsn=1) or WPA (rsn=0) element body.
static void parseRsn(const uint8_t* b, int l, bool rsn, ApSeen& a) {
  int o = 2;                                   // skip version
  uint16_t pair = 0, akm = 0;
  if (o + 4 <= l) o += 4;                       // group cipher
  if (!suites(b, l, &o, rsn, &pair)) return;    // pairwise ciphers
  if (!suites(b, l, &o, rsn, &akm)) return;     // authentication (AKM) suites
  // pairwise: bit2 TKIP, bit4 CCMP, bit8/9 GCMP
  bool tkip = pair & (1 << 2), ccmp = pair & (1 << 4), gcmp = pair & ((1 << 8) | (1 << 9));
  a.cipher = gcmp ? CIP_GCMP : (tkip && ccmp) ? CIP_MIXED : ccmp ? CIP_CCMP : tkip ? CIP_TKIP : a.cipher;
  // akm: bit1 enterprise, bit2 PSK, bit5/6 SHA256, bit8 SAE, bit18 OWE
  bool sae = akm & (1 << 8), psk = akm & ((1 << 2) | (1 << 6)), ent = akm & ((1 << 1) | (1 << 5)), owe = akm & (1 << 18);
  if (ent) a.enterprise = true;
  if (!rsn) { a.sec = SEC_WPA; return; }        // a WPA(v1) vendor element
  a.sec = owe ? SEC_OWE : sae && psk ? SEC_WPA23 : sae ? SEC_WPA3 : SEC_WPA2;
  if (l >= o + 2) {                             // RSN capabilities: MFPR bit6, MFPC bit7
    uint16_t cap = b[o] | (b[o + 1] << 8);
    a.pmf = cap & 0x40 ? PMF_REQUIRED : cap & 0x80 ? PMF_CAPABLE : PMF_NONE;
  }
}

// Parse a beacon or probe-response frame into a sighting. Returns false if it
// is neither, or is too short. payload/len are the whole 802.11 frame.
static bool apParse(const uint8_t* p, int len, int8_t rssi, uint8_t fallbackCh, ApSeen& a) {
  uint8_t subtype = p[0] >> 4;
  if (!(subtype == 8 || subtype == 5) || len < 38) return false;
  a = {};
  a.kind = 0;
  memcpy(a.bssid, p + 16, 6);
  a.rssi = rssi;
  a.channel = fallbackCh;
  uint16_t cap = p[34] | (p[35] << 8);
  bool privacy = cap & 0x10;
  const uint8_t* ie = p + 36;
  int il = len - 36;
  bool rsn = false, wpa = false;
  while (il >= 2) {
    int id = ie[0], l = ie[1];
    if (l + 2 > il) break;
    const uint8_t* b = ie + 2;
    if (id == 0) {                              // SSID
      int n = l > 32 ? 32 : l;
      bool empty = true;
      for (int i = 0; i < n; i++) { char c = b[i]; a.ssid[i] = (c < 0x20 || c > 0x7e) ? '?' : c; if (b[i]) empty = false; }
      a.ssid[n] = '\0';
      a.hidden = empty || n == 0;
    } else if (id == 3 && l >= 1) {
      a.channel = b[0];
    } else if (id == 48 && l >= 2) {
      rsn = true;
      parseRsn(b, l, true, a);
    } else if (id == 221 && l >= 4) {
      if (oui(b, 0x00, 0x50, 0xF2) && b[3] == 1 && !rsn) { wpa = true; parseRsn(b + 4, l - 4, false, a); }
      else if (oui(b, 0x00, 0x50, 0xF2) && b[3] == 4) {    // WPS
        a.wps = true;
        for (int i = 4; i + 4 <= l; ) {                    // find the Selected-Registrar / AP-setup-locked state
          int t = (b[i] << 8) | b[i + 1], dl = (b[i + 2] << 8) | b[i + 3];
          if (t == 0x1057 && i + 4 < l) a.wpsLocked = b[i + 4];
          i += 4 + dl;
          if (dl < 0 || dl > l) break;
        }
      }
    }
    ie += l + 2;
    il -= l + 2;
  }
  if (!rsn && !wpa) a.sec = privacy ? SEC_WEP : SEC_OPEN;
  return true;
}

// Severity 0 (good) .. 4 (critical), for colour and sorting.
static int severity(const Ap& a) {
  if (a.sec == SEC_OPEN || a.sec == SEC_WEP) return 4;
  if (a.sec == SEC_WPA || a.cipher == CIP_TKIP) return 3;
  int s = 1;
  if (a.sec == SEC_WPA2 && a.pmf == PMF_NONE) s = 2;      // deauthable
  if (a.wps && !a.wpsLocked) s = s < 2 ? 2 : s;
  if (a.sec == SEC_WPA3 || a.sec == SEC_OWE) s = 0;
  if (a.evilTwin) s = 4;
  return s;
}

// A short security string, e.g. "WPA2-PSK CCMP".
static void secLine(const Ap& a, char* out, size_t n) {
  const char* akm = a.sec == SEC_OPEN || a.sec == SEC_WEP || a.sec == SEC_OWE ? ""
                  : a.enterprise ? "-Enterprise" : a.sec == SEC_WPA3 ? "-SAE" : "-PSK";
  const char* cip = a.cipher && a.sec >= SEC_WPA ? CIP_NAME[a.cipher] : "";
  snprintf(out, n, "%s%s%s%s", SEC_NAME[a.sec], akm, cip[0] ? " " : "", cip);
}

// Fill up to `max` weakness lines; returns how many. The deauth verdict is
// separate (see deauthVerdict).
static int weaknesses(const Ap& a, char out[][40], int max) {
  int n = 0;
  auto add = [&](const char* s) { if (n < max) strlcpy(out[n++], s, 40); };
  if (a.evilTwin) add("Another radio uses this name: evil twin");
  if (a.sec == SEC_OPEN) add("No encryption: anyone can read traffic");
  if (a.sec == SEC_WEP) add("WEP is broken: cracked in minutes");
  if (a.sec == SEC_WPA) add("WPA (v1) is outdated, use WPA2 or WPA3");
  if (a.cipher == CIP_TKIP) add("TKIP cipher is weak, prefer CCMP/AES");
  if (a.wps && !a.wpsLocked) add("WPS is on: PIN can be brute-forced");
  if (a.pmf == PMF_NONE && a.sec >= SEC_WPA2) add("No 802.11w: open to deauth attacks");
  if (!n) add("No obvious weaknesses seen");
  return n;
}

static const char* deauthVerdict(const Ap& a) {
  if (a.sec == SEC_OPEN || a.sec == SEC_WEP || a.sec == SEC_WPA) return "Unprotected (no 802.11w)";
  return a.pmf == PMF_REQUIRED ? "Protected: 802.11w required"
       : a.pmf == PMF_CAPABLE ? "Partly: 802.11w optional" : "Vulnerable: 802.11w off";
}

static int findAp(const uint8_t* bssid) {
  for (int i = 0; i < MAX_APS; i++) if (aps[i].used && !memcmp(aps[i].bssid, bssid, 6)) return i;
  return -1;
}

static int apCount() { int n = 0; for (auto& a : aps) n += a.used; return n; }

static void setMine(const Ap& a, bool on) {
  myPinned = on;
  if (on) {
    memcpy(myBssid, a.bssid, 6); strlcpy(myName, a.ssid, sizeof(myName));
    baseSec = a.sec; basePmf = a.pmf; baseWps = a.wps; weakFired = false;
    memset(lastEvil, 0, 6);
  }
  for (auto& x : aps) {
    x.mine = on && !memcmp(x.bssid, myBssid, 6);
    x.evilTwin = myPinned && myName[0] && !x.hidden && !strcmp(x.ssid, myName) && memcmp(x.bssid, myBssid, 6);
  }
}

// Restore a pin saved across reboots, with the posture it had then.
static void restorePin(const uint8_t* bssid, const char* name, uint8_t sec, uint8_t pmf, bool wps) {
  memcpy(myBssid, bssid, 6);
  strlcpy(myName, name, sizeof(myName));
  myPinned = true;
  baseSec = sec; basePmf = pmf; baseWps = wps; weakFired = false;
}

// Raise a watch event (once per cooldown) when the pinned network is spoofed or
// weakens. Called from apSubmit after a.mine / a.evilTwin are settled.
static void watchCheck(const Ap& a) {
  uint32_t now = millis();
  if (a.mine) {
    bool weak = a.pmf < basePmf || (a.wps && !baseWps) || (baseSec >= SEC_WPA2 && a.sec < baseSec);
    if (weak && !weakFired && (watchKind == 0) && now - watchAt > WATCH_COOLDOWN) {
      watchKind = 2; watchAt = now; weakFired = true;
      strlcpy(watchText, a.pmf < basePmf ? "Protected Management Frames turned off"
            : (a.wps && !baseWps) ? "WPS was switched on"
            : "Encryption is weaker than before", sizeof(watchText));
    }
    if (!weak) weakFired = false;
  }
  if (a.evilTwin && memcmp(lastEvil, a.bssid, 6) && watchKind == 0 && now - watchAt > WATCH_COOLDOWN) {
    watchKind = 1; watchAt = now; memcpy(lastEvil, a.bssid, 6);
    strlcpy(watchText, "Another radio is using your network's name", sizeof(watchText));
  }
}

// Merge a sighting into the table (called from the main loop).
static void apSubmit(const ApSeen& s) {
  uint32_t now = millis();
  if (s.kind == 1) {                            // a client talking to an AP
    int i = findAp(s.bssid);
    if (i < 0) return;
    uint16_t h = (s.client[3] << 8 | s.client[4]) ^ (s.client[5] * 2654u) ^ s.client[0];
    for (int k = 0; k < aps[i].clientN; k++) if (aps[i].clients[k] == h) return;
    if (aps[i].clientN < CLIENTS_PER_AP) aps[i].clients[aps[i].clientN++] = h;
    return;
  }
  int i = findAp(s.bssid);
  if (i < 0) {
    int oldest = -1;
    for (int k = 0; k < MAX_APS; k++) {
      if (!aps[k].used) { i = k; break; }
      if (!aps[k].mine && (oldest < 0 || (int32_t)(aps[k].last - aps[oldest].last) < 0)) oldest = k;
    }
    if (i < 0) i = oldest;
    aps[i] = {};
    aps[i].used = true;
    memcpy(aps[i].bssid, s.bssid, 6);
    aps[i].first = now;
    aps[i].peak = s.rssi;
  }
  Ap& a = aps[i];
  if (!s.hidden || !a.ssid[0]) strlcpy(a.ssid, s.ssid, sizeof(a.ssid));
  a.hidden = s.hidden && !a.ssid[0];
  a.channel = s.channel;
  a.rssi = s.rssi;
  if (s.rssi > a.peak) a.peak = s.rssi;
  a.sec = s.sec; a.cipher = s.cipher; a.pmf = s.pmf;
  a.enterprise = s.enterprise; a.wps = s.wps; a.wpsLocked = s.wpsLocked;
  a.last = now;
  a.mine = myPinned && !memcmp(a.bssid, myBssid, 6);
  a.evilTwin = myPinned && myName[0] && !a.hidden && !strcmp(a.ssid, myName) && memcmp(a.bssid, myBssid, 6);
  if (myPinned) watchCheck(a);
}

}  // namespace net
