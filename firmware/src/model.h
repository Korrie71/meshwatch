// Shared state: the detection table, settings and the helpers that describe
// them. Included once by main.cpp, and by the PC simulator in firmware/sim.
#pragma once
#include <Arduino.h>
#include <time.h>
#include <M5Unified.h>
#include <Preferences.h>
#include "signatures.h"
#include "mesh.h"
#include "netaudit.h"

#define FW_VERSION "3.5.0"

// ------------------------------------------------------------------- config
#define CHANNEL_DWELL_MS   250
#define REDISCOVER_MS      60000   // silent this long = announced again
#define ACTIVE_MS          60000   // "in range" window for the counters
#define UPDATE_EMIT_MS     5000    // per-device update rate over BLE
#define STATUS_EMIT_MS     10000
#define RSSI_MIN           -95
#define MAX_DEVS           96
#define DEAUTH_WINDOW_MS   5000
#define DEAUTH_THRESHOLD   20
#define BANNER_MS          4500
#define SCAN_ALL           ((1 << CAT_COUNT) - 1)
#define FWD_COOLDOWN_MS     600000  // per device
#define FWD_GAP_MS          20000   // between forwarded alerts (airtime)

// 1/6/11 carry most traffic, so they get visited between every other channel.
static const uint8_t HOP[] = {1, 6, 11, 2, 7, 12, 1, 6, 11, 3, 8, 13,
                              1, 6, 11, 4, 9, 1, 6, 11, 5, 10};
static const size_t HOP_COUNT = sizeof(HOP);


// -------------------------------------------------------------------- types
struct Hit {
  uint8_t cat, method, conf, ch;
  int8_t  rssi;
  uint8_t mac[6];
  uint16_t fp;                 // identity fingerprint for MAC-rotation grouping
  char    detail[48];
};

struct Dev {
  bool     used;
  uint8_t  cat, method, conf, ch;
  uint8_t  mac[6];
  int8_t   rssi, peak;
  bool     persist, fwdPending, known, isNew, hasPos, ign, hadFirstPos, rotated;
  float    lat, lon, firstLat, firstLon, movedM;
  uint16_t id, minutes, fp;
  uint32_t first, last, lastEmit, lastMinute, lastFwd, count;
  char     detail[48];
};

static Dev devs[MAX_DEVS];
static uint16_t nextId = 1;
static QueueHandle_t hitQ;
static QueueHandle_t apQ;      // net::ApSeen sightings from the WiFi task

static bool muted = false;
static uint16_t scanMask = SCAN_ALL;  // bit per Cat: what to scan for (needs >8 bits)
// Canary SSID: a bait network name. If anything nearby beacons it (an evil twin
// spoofing your network) or probes for it, raise a CAT_CANARY alert.
static char canarySsid[33] = "";
static bool canaryOn = false;
static uint8_t curChannel = 1;
static volatile uint32_t deauthCount = 0;
static uint8_t deauthBssid[6];
static volatile uint32_t bleSpamCount = 0;
static uint8_t bleSpamMac[6];
static volatile uint32_t beaconSpamCount = 0;   // random-MAC beacons per window
static uint8_t beaconSpamMac[6];
static volatile uint32_t lastDeauthMs = 0;      // for deauth-then-EAPOL correlation
static volatile uint32_t eapolCount = 0;        // EAPOL key frames per window
static uint8_t eapolBssid[6];

// Karma / SSID-flood: a legitimate AP advertises one SSID; a Pineapple-style
// rogue answers to many. Track distinct SSID hashes per BSSID in a small table.
struct KarmaEntry { uint8_t bssid[6]; uint16_t hashes[KARMA_SSID_THRESHOLD + 2]; uint8_t count; uint32_t first; bool raised; };
static KarmaEntry karma[16];

static volatile bool appConnected = false;
static volatile bool wantList = false;
static volatile bool wantClear = false;
static volatile bool wantFakeFollow = false;
static volatile bool wantFakeConvoy = false;
static volatile bool wantCanary = false;
static char canaryPending[33] = "";
static volatile uint16_t appMtu = 23;

static uint32_t bannerUntil = 0;
static int bannerDev = -1;       // detection banner, or
static int bannerConv = -1;      // incoming-message banner, or
static int bannerConvoy = 0;     // convoy / team-tail banner (count of units)

// Signal finder: the device being hunted is exempt from throttling so its
// signal strength updates as fast as it transmits.
static volatile bool finding = false;
static uint8_t findMac[6];
static int findIdx = -1;
static uint16_t findId = 0;

static uint16_t screenOffSecs = 0;   // 0 = never
static bool asleep = false;
static uint32_t lastInput = 0;
static uint32_t sessionStart = 0;   // sweep window start: boot, or last clear

static Preferences uiPrefs;

// The radio's clock is UTC; this is how it is shown. Daylight saving included.
struct Zone { const char *name, *tz; };
static const Zone ZONES[] = {
  {"UTC", "UTC0"}, {"London", "GMT0BST,M3.5.0/1,M10.5.0"}, {"Central Europe", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Eastern Europe", "EET-2EEST,M3.5.0/3,M10.5.0/4"}, {"India", "IST-5:30"}, {"China", "CST-8"},
  {"Japan", "JST-9"}, {"Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"}, {"US Pacific", "PST8PDT,M3.2.0,M11.1.0"},
  {"US Mountain", "MST7MDT,M3.2.0,M11.1.0"}, {"US Central", "CST6CDT,M3.2.0,M11.1.0"},
  {"US Eastern", "EST5EDT,M3.2.0,M11.1.0"},
};
static const uint8_t ZONE_COUNT = sizeof(ZONES) / sizeof(ZONES[0]);
static uint8_t zone = 0;
static void setZone(uint8_t z) {
  zone = z < ZONE_COUNT ? z : 0;
  setenv("TZ", ZONES[zone].tz, 1);
  tzset();
}
static bool fwdOn = false;
static uint8_t fwdCh = 0;
static bool reportOn = false;   // periodic in-range summary to the mesh
static uint8_t brightness = 90;
static bool auditOn = false;      // maintain the AP table only while the audit is in use
static bool stealthOn = false;      // stop advertising, passive scan, mute
static bool bannerTeam = false;     // tint the message banner as a team alert
static bool bannerAlert = false;    // a network-watch alert (evil twin / weakened)
static char alertTitle[40] = "", alertLine[72] = "";
// 2.4 GHz airspace: smoothed frame load and a live counter per channel (1..13).
static float chanLoad[14] = {0};
static volatile uint16_t chanPkts[14] = {0};
static uint32_t bleDebugUntil = 0;  // when >now, dump every BLE advert over USB

// Baseline watch: learn the devices present in a safe place, then alert on any
// device that was not part of that baseline. Useful for sweeping a room.
enum { BL_OFF, BL_LEARNING, BL_ACTIVE };
static uint8_t baselineState = BL_OFF;
static uint16_t blHashes[192];
static uint16_t blCount = 0;
static uint32_t blLearnUntil = 0;
#define BL_LEARN_MS 60000

static uint16_t macHash(const uint8_t* mac) {
  uint16_t h = 0x811c;
  for (int i = 0; i < 6; i++) h = (h ^ mac[i]) * 0x0193;
  return h ? h : 1;
}
static bool blKnown(uint16_t h) {
  for (uint16_t i = 0; i < blCount; i++) if (blHashes[i] == h) return true;
  return false;
}
static void blAdd(uint16_t h) {
  if (blKnown(h) || blCount >= (sizeof(blHashes) / sizeof(blHashes[0]))) return;
  blHashes[blCount++] = h;
}

// Ignore list: devices you have marked as yours, silenced permanently. Stored
// as MAC hashes in flash.
static uint16_t ignHashes[96];
static uint16_t ignCount = 0;
static bool ignored(uint16_t h) {
  for (uint16_t i = 0; i < ignCount; i++) if (ignHashes[i] == h) return true;
  return false;
}
static void ignToggle(uint16_t h) {
  for (uint16_t i = 0; i < ignCount; i++) {
    if (ignHashes[i] == h) {                       // remove
      ignHashes[i] = ignHashes[--ignCount];
      uiPrefs.putBytes("ign", ignHashes, ignCount * 2);
      return;
    }
  }
  if (ignCount < (sizeof(ignHashes) / sizeof(ignHashes[0]))) {
    ignHashes[ignCount++] = h;
    uiPrefs.putBytes("ign", ignHashes, ignCount * 2);
  }
}

// Close-range alarm: a threat stronger than this gets an urgent repeating tone.
static bool closeAlarm = false;
#define CLOSE_RSSI -52

// ------------------------------------------------------------------ helpers
static bool isThreat(uint8_t cat) { return cat != CAT_BEACON && cat != CAT_TRACKER && cat != CAT_MESH; }

// Great-circle distance in metres between two WGS84 points.
static float distM(float la1, float lo1, float la2, float lo2) {
  const float R = 6371000.0f, D = 0.017453293f;  // deg->rad
  float dla = (la2 - la1) * D, dlo = (lo2 - lo1) * D;
  float a = sinf(dla / 2) * sinf(dla / 2) +
            cosf(la1 * D) * cosf(la2 * D) * sinf(dlo / 2) * sinf(dlo / 2);
  return R * 2 * atan2f(sqrtf(a), sqrtf(1 - a));
}

// Categories whose continued co-presence (without GPS) suggests being followed:
// wearable / body-worn surveillance that would normally pass by, not linger.
static bool mobileCat(uint8_t c) { return c == CAT_TRACKER || c == CAT_AXON || c == CAT_GLASSES; }
// Fixed infrastructure / noise that should never be called "following".
static bool fixedCat(uint8_t c) {
  return c == CAT_BEACON || c == CAT_MESH || c == CAT_FLOCK || c == CAT_CAMERA ||
         c == CAT_RAVEN || c == CAT_CANARY;
}
// Decide whether a device has become a "following you" case.
static bool isFollowing(const Dev& d) {
  // Strongest signal: the radio has GPS and this device stayed in range while
  // you actually travelled a real distance. Works for any non-fixed category.
  if (!fixedCat(d.cat) && d.hadFirstPos && d.movedM >= FOLLOW_MOVE_M && d.minutes >= 2)
    return true;
  // Trackers keep their own (longer) time-only threshold.
  if (d.cat == CAT_TRACKER) return d.minutes >= TRACKER_PERSIST_MINUTES;
  // Other wearable surveillance: flagged on prolonged co-presence.
  if (mobileCat(d.cat)) return d.minutes >= FOLLOW_MINUTES;
  return false;
}

static uint16_t catColor(uint8_t cat) {
  switch (cat) {
    case CAT_FLOCK:   return 0xF9A6;  // red
    case CAT_RAVEN:   return 0xFC60;  // orange
    case CAT_AXON:    return 0xFE60;  // amber
    case CAT_TRACKER: return 0xC39F;  // violet
    case CAT_GLASSES: return 0x3E7F;  // cyan
    case CAT_DEAUTH:  return 0xFAB6;  // pink
    case CAT_MESH:    return 0x47E9;  // green
    case CAT_ROGUE:   return 0xFD0F;  // yellow
    case CAT_ATTACK:  return 0xF800;  // bright red
    case CAT_SKIMMER: return 0xFD24;  // orange-red
    case CAT_CAMERA:  return 0xFB2C;  // salmon
    case CAT_DRONE:   return 0x5D1F;  // blue
    case CAT_CANARY:  return 0xF81F;  // magenta
    default:          return 0x8C71;  // grey
  }
}

static const char* labelFor(uint8_t cat, uint8_t method) {
  switch (cat) {
    case CAT_FLOCK:
      return (method == M_BLE_NAME || method == M_BLE_MFG) ? "Flock battery pack" : "Flock camera";
    case CAT_RAVEN:   return "Raven gunshot sensor";
    case CAT_AXON:    return "Axon body cam/Taser";
    case CAT_GLASSES: return "Meta smart glasses";
    case CAT_DEAUTH:  return "WiFi deauth flood";
    case CAT_MESH:    return method == M_MESHTASTIC ? "Meshtastic radio" : "MeshCore radio";
    case CAT_ROGUE:   return "Rogue AP (karma)";
    case CAT_ATTACK:
      return method == M_FLIPPER ? "Flipper Zero"
           : method == M_BEACON_SPAM ? "WiFi beacon spam"
           : method == M_HANDSHAKE ? "Handshake capture"
           : method == M_PMKID ? "PMKID / EAPOL grab" : "BLE advert spam";
    case CAT_SKIMMER: return "Card-skimmer BT module";
    case CAT_CAMERA:  return "WiFi camera";
    case CAT_DRONE:
      return method == M_ODID_BLE ? "Drone (Remote ID, BLE)"
           : method == M_DRONE_SSID ? "Drone (WiFi)" : "Drone (Remote ID)";
    case CAT_CANARY:  return method == M_CANARY_AP ? "Canary: evil twin AP" : "Canary: someone probing";
    case CAT_TRACKER:
      switch (method) {
        case M_FINDMY:   return "Find My tracker";
        case M_TILE:     return "Tile tracker";
        case M_SMARTTAG: return "Samsung SmartTag";
        case M_CHIPOLO:  return "Chipolo tracker";
        case M_TRACKER_NAME: return "Item tracker";
        default:         return "Google FMD tracker";
      }
    default:
      return method == M_EDDYSTONE ? "Eddystone beacon" : "iBeacon";
  }
}

