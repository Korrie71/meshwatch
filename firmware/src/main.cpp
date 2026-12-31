// MeshWatch detector - M5Stack StickS3
//
// Passive WiFi + BLE scanner for surveillance hardware. Detections are shown
// on the LCD, announced on the speaker, printed as JSON lines on USB serial
// and streamed over BLE to the MeshWatch app, which relays them to a MeshCore
// radio.
//
// It also connects to a MeshCore companion radio over BLE (see mesh.h) so
// messages can be read and sent from the stick itself, with no phone.
//
//   Button A (front)  select / act        hold: delete while typing
//   Button B (side)   next                hold: back
//
// This file is the scanner and the main loop. The interface is in ui.h, drawn
// with gfx.h; shared state is in model.h; the radio link is in mesh.cpp.

#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <NimBLEDevice.h>
#include "esp_wifi.h"
#include <Preferences.h>
#include "model.h"

// App link (custom service so the app can tell us apart from a MeshCore radio)
#define SVC_UUID "4d575400-7f3a-4c1e-9b2d-6a1f0c0de001"
#define TX_UUID  "4d575401-7f3a-4c1e-9b2d-6a1f0c0de001"   // notify: JSON lines
#define RX_UUID  "4d575402-7f3a-4c1e-9b2d-6a1f0c0de001"   // write: commands
static NimBLECharacteristic* txChr = nullptr;

// Printable ASCII only, no JSON metacharacters.
static void sanitize(char* dst, size_t cap, const uint8_t* src, size_t len) {
  size_t o = 0;
  for (size_t i = 0; i < len && o + 1 < cap; i++) {
    uint8_t c = src[i];
    dst[o++] = (c < 0x20 || c > 0x7e || c == '"' || c == '\\') ? '?' : (char)c;
  }
  dst[o] = '\0';
}

static bool containsNoCase(const char* hay, const char* needle) {
  size_t n = strlen(needle);
  for (; *hay; hay++) if (strncasecmp(hay, needle, n) == 0) return true;
  return false;
}

static bool cameraOui(const uint8_t* mac) {
  for (size_t i = 0; i < CAMERA_OUI_COUNT; i++)
    if (memcmp(mac, CAMERA_OUIS[i], 3) == 0) return true;
  return false;
}

static bool cameraName(const char* name) {
  for (size_t i = 0; i < CAMERA_NAME_COUNT; i++)
    if (containsNoCase(name, CAMERA_NAMES[i])) return true;
  return false;
}

static bool droneName(const char* name) {
  for (size_t i = 0; i < DRONE_NAME_COUNT; i++)
    if (containsNoCase(name, DRONE_NAMES[i])) return true;
  return false;
}

// Returns the confidence of a tracker-name match, or 0 for none.
static uint8_t trackerName(const char* name) {
  for (size_t i = 0; i < TRACKER_NAME_COUNT; i++)
    if (containsNoCase(name, TRACKER_NAMES[i].s)) return TRACKER_NAMES[i].conf;
  return 0;
}

static int flockOui(const uint8_t* mac) {
  for (size_t i = 0; i < FLOCK_OUI_COUNT; i++) {
    const uint8_t* b = FLOCK_OUIS[i].b;
    if (mac[0] == b[0] && mac[1] == b[1] && mac[2] == b[2]) return FLOCK_OUIS[i].conf;
  }
  return -1;
}

// Small per-task cache so one chatty device cannot flood the queue.
struct Recent { uint8_t mac[6]; uint8_t method; uint32_t t; };

static bool throttled(Recent* cache, size_t n, uint8_t* cursor, const uint8_t* mac,
                      uint8_t method, uint32_t windowMs) {
  uint32_t now = millis();
  for (size_t i = 0; i < n; i++) {
    if (cache[i].method == method && memcmp(cache[i].mac, mac, 6) == 0) {
      if (now - cache[i].t < windowMs) return true;
      cache[i].t = now;
      return false;
    }
  }
  Recent& r = cache[(*cursor)++ % n];
  memcpy(r.mac, mac, 6);
  r.method = method;
  r.t = now;
  return false;
}

// A stable identity fingerprint from the device's own advertised name, so a
// device that rotates its MAC (randomised BLE address) but keeps its name is
// recognised as the same unit. Only for mobile categories that carry a specific
// per-device name; shared or generic names (cameras, mesh, beacons) are left at
// 0 so two of the same model are never merged.
static bool fingerprintCat(uint8_t c) {
  return c == CAT_TRACKER || c == CAT_AXON || c == CAT_GLASSES || c == CAT_ATTACK ||
         c == CAT_SKIMMER || c == CAT_FLOCK;
}
static uint16_t fingerprint(uint8_t cat, const char* detail) {
  if (!fingerprintCat(cat) || !detail) return 0;
  size_t n = strlen(detail);
  if (n < 5) return 0;                              // too short to be distinctive
  uint32_t h = 2166136261u ^ (cat * 131u);         // FNV-1a over cat + name
  for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)detail[i]) * 16777619u;
  uint16_t fp = (uint16_t)(h ^ (h >> 16));
  return fp ? fp : 1;
}

static void pushHit(uint8_t cat, uint8_t method, uint8_t conf, const uint8_t* mac,
                    int8_t rssi, uint8_t ch, const char* detail) {
  Hit h;
  h.cat = cat; h.method = method; h.conf = conf; h.ch = ch; h.rssi = rssi;
  memcpy(h.mac, mac, 6);
  h.fp = fingerprint(cat, detail);
  strlcpy(h.detail, detail ? detail : "", sizeof(h.detail));
  xQueueSend(hitQ, &h, 0);
}

// --------------------------------------------------------------------- WiFi
static Recent wifiRecent[12];
static uint8_t wifiCursor = 0;

static void wifiHit(uint8_t cat, uint8_t method, uint8_t conf, const uint8_t* mac,
                    int8_t rssi, const char* detail) {
  bool hunted = finding && memcmp(mac, findMac, 6) == 0;
  if (!hunted && throttled(wifiRecent, 12, &wifiCursor, mac, method, 1000)) return;
  pushHit(cat, method, conf, mac, rssi, curChannel, detail);
}

// Finds the SSID element. Returns its length, or -1 if absent.
static int findSsid(const uint8_t* ies, int len, const uint8_t** ssid) {
  while (len >= 2) {
    int elen = ies[1];
    if (elen + 2 > len) break;
    if (ies[0] == 0) { *ssid = ies + 2; return elen; }
    ies += elen + 2;
    len -= elen + 2;
  }
  return -1;
}

// Builds the IE-order fingerprint and compares it with the Flock signature.
static bool probeSigMatches(const uint8_t* ies, int len) {
  static const char hex[] = "0123456789abcdef";
  char sig[128];
  size_t pos = 0;
  int i = 0;
  while (i + 2 <= len) {
    uint8_t id = ies[i];
    int elen = ies[i + 1];
    if (i + 2 + elen > len) return false;
    const uint8_t* body = ies + i + 2;
    i += 2 + elen;
    if (id == 0) continue;
    char tok[24];
    if (id == 221 && elen >= 4) {
      int take = elen < 8 ? elen : 8;
      memcpy(tok, "221:", 4);
      for (int k = 0; k < take; k++) {
        tok[4 + k * 2] = hex[body[k] >> 4];
        tok[5 + k * 2] = hex[body[k] & 0x0f];
      }
      tok[4 + take * 2] = '\0';
    } else {
      snprintf(tok, sizeof(tok), "%u", id);
    }
    size_t tl = strlen(tok);
    if (pos + tl + 2 >= sizeof(sig)) return false;
    if (pos) sig[pos++] = ',';
    memcpy(sig + pos, tok, tl);
    pos += tl;
  }
  sig[pos] = '\0';
  return strcmp(sig, FLOCK_PROBE_IE_SIG) == 0;
}

// A rogue AP answering probes with many different SSIDs from one radio. Called
// for beacons and probe responses; raises CAT_ROGUE once the BSSID has been
// seen advertising KARMA_SSID_THRESHOLD distinct names within 30 s.
static void trackKarma(const uint8_t* bssid, const uint8_t* ssid, int slen, int8_t rssi) {
  if (slen <= 0 || slen > 32 || (bssid[0] & 0x01)) return;
  uint16_t h = 2166;
  for (int i = 0; i < slen; i++) h = (h * 31) ^ ssid[i];
  uint32_t now = millis();
  int slot = -1, dead = -1;
  for (int i = 0; i < 16; i++) {
    if (karma[i].count && memcmp(karma[i].bssid, bssid, 6) == 0) { slot = i; break; }
    if (karma[i].count == 0 || now - karma[i].first > 30000) dead = i;
  }
  if (slot < 0) {
    if (dead < 0) return;
    slot = dead;
    memset(&karma[slot], 0, sizeof(KarmaEntry));
    memcpy(karma[slot].bssid, bssid, 6);
    karma[slot].first = now;
  }
  KarmaEntry& e = karma[slot];
  if (now - e.first > 30000) { e.count = 0; e.raised = false; e.first = now; }
  for (int i = 0; i < e.count; i++) if (e.hashes[i] == h) return;   // SSID already counted
  if (e.count < KARMA_SSID_THRESHOLD + 2) e.hashes[e.count++] = h;
  if (e.count >= KARMA_SSID_THRESHOLD && !e.raised) {
    e.raised = true;
    char d[48];
    snprintf(d, sizeof(d), "%u SSIDs in %lus", e.count, (unsigned long)((now - e.first) / 1000 + 1));
    wifiHit(CAT_ROGUE, M_KARMA, 3, bssid, rssi, d);
  }
}

static void checkCameraSsid(const uint8_t* ssid, int slen, const uint8_t* mac, int8_t rssi) {
  if (slen <= 0 || slen > 32) return;
  char name[33];
  sanitize(name, sizeof(name), ssid, slen);
  if (cameraName(name)) wifiHit(CAT_CAMERA, M_CAM_SSID, 3, mac, rssi, name);
}

// Canary SSID: the user plants a bait network name. An AP beaconing it (subtype
// 8) or answering probes with it (5) is an evil twin impersonating that network;
// a client probing for it (4) is a device that has the bait saved. Exact match.
static void checkCanary(const uint8_t* ssid, int slen, const uint8_t* mac, int8_t rssi,
                        uint8_t subtype) {
  if (!canaryOn || !canarySsid[0]) return;
  if (slen <= 0 || slen > 32 || slen != (int)strlen(canarySsid)) return;
  if (memcmp(ssid, canarySsid, slen) != 0) return;
  if (subtype == 8 || subtype == 5)
    wifiHit(CAT_CANARY, M_CANARY_AP, 4, mac, rssi, canarySsid);
  else
    wifiHit(CAT_CANARY, M_CANARY_PROBE, 3, mac, rssi, canarySsid);
}

// Set (and persist) the bait SSID. Empty string clears and disarms it.
static void setCanary(const char* s) {
  char clean[33];
  sanitize(clean, sizeof(clean), (const uint8_t*)s, strlen(s));
  strlcpy(canarySsid, clean, sizeof(canarySsid));
  canaryOn = canarySsid[0] != '\0';
  uiPrefs.putString("canssid", canarySsid);
  uiPrefs.putBool("canon", canaryOn);
}

// Pwnagotchi beacons a JSON SSID (can exceed 32 bytes) carrying "pwnd_tot".
static void checkPwnagotchi(const uint8_t* ssid, int slen, const uint8_t* mac, int8_t rssi) {
  if (slen < 8 || slen > 230 || ssid[0] != '{') return;
  for (int i = 0; i + 8 <= slen; i++) {
    if (memcmp(ssid + i, "pwnd_tot", 8) == 0) {
      wifiHit(CAT_ATTACK, M_PWNAGOTCHI, 3, mac, rssi, "Pwnagotchi");
      return;
    }
  }
}

// Open Drone ID vendor IE (OUI 90:3a:e6 or fa:0b:bc) inside a beacon body.
static bool droneBeaconIE(const uint8_t* ies, int len) {
  while (len >= 2) {
    int elen = ies[1];
    if (elen + 2 > len) break;
    if (ies[0] == 0xdd && elen >= 4 &&
        ((ies[2] == 0x90 && ies[3] == 0x3a && ies[4] == 0xe6) ||
         (ies[2] == 0xfa && ies[3] == 0x0b && ies[4] == 0xbc)))
      return true;
    ies += elen + 2;
    len -= elen + 2;
  }
  return false;
}

static void checkSsid(const uint8_t* ssid, int slen, const uint8_t* mac, int8_t rssi) {
  if (slen <= 0 || slen > 32) return;
  char name[33];
  sanitize(name, sizeof(name), ssid, slen);
  if (strncasecmp(name, "Flock", 5) == 0) {
    wifiHit(CAT_FLOCK, M_WIFI_SSID, strncmp(name, "Flock-", 6) == 0 ? 4 : 3, mac, rssi, name);
  } else if (strncasecmp(name, "Penguin-", 8) == 0 || containsNoCase(name, "FS Ext Battery")) {
    wifiHit(CAT_FLOCK, M_WIFI_SSID, 3, mac, rssi, name);
  } else if (strncasecmp(name, "Axon", 4) == 0) {
    wifiHit(CAT_AXON, M_WIFI_SSID, 3, mac, rssi, name);
  } else if (droneName(name)) {
    wifiHit(CAT_DRONE, M_DRONE_SSID, 3, mac, rssi, name);
  }
}

static void wifiSniffer(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT && type != WIFI_PKT_DATA) return;
  const wifi_promiscuous_pkt_t* pkt = (const wifi_promiscuous_pkt_t*)buf;
  int len = pkt->rx_ctrl.sig_len;
  int8_t rssi = pkt->rx_ctrl.rssi;
  if (len < 24 || rssi < RSSI_MIN) return;
  if (curChannel >= 1 && curChannel <= 13) chanPkts[curChannel]++;
  const uint8_t* p = pkt->payload;
  const uint8_t* addr1 = p + 4;
  const uint8_t* addr2 = p + 10;
  const uint8_t* addr3 = p + 16;
  uint8_t subtype = p[0] >> 4;
  bool mgmt = type == WIFI_PKT_MGMT;

  if (mgmt && (subtype == 12 || subtype == 10)) {   // deauth / disassoc
    memcpy(deauthBssid, addr3, 6);
    deauthCount++;
    lastDeauthMs = millis();
  }

  // EAPOL key frame (4-way handshake / PMKID): a data frame, not WEP/CCMP
  // protected, whose LLC/SNAP EtherType is 0x888E. Seeing one right after a
  // deauth is a forced handshake capture; a burst of them is also suspicious.
  if (!mgmt && type == WIFI_PKT_DATA && !(p[1] & 0x40)) {   // not a protected frame
    int hdr = 24;
    if (subtype & 0x08) hdr += 2;                           // QoS data: QoS control
    if (p[1] & 0x80) hdr += 4;                              // HT control present
    if (len >= hdr + 8 &&
        p[hdr] == 0xAA && p[hdr + 1] == 0xAA && p[hdr + 2] == 0x03 &&
        p[hdr + 6] == 0x88 && p[hdr + 7] == 0x8E) {
      memcpy(eapolBssid, addr3, 6);
      eapolCount++;
      uint32_t ld = lastDeauthMs;
      if (ld && millis() - ld < DEAUTH_RECENT_MS)
        wifiHit(CAT_ATTACK, M_HANDSHAKE, 4, addr3, rssi, "deauth + EAPOL capture");
    }
  }

  // Drone Remote ID over WiFi NAN (addr1 is the fixed NAN cluster address).
  if (mgmt && memcmp(addr1, ODID_NAN_DEST, 6) == 0)
    wifiHit(CAT_DRONE, M_ODID_WIFI, 4, addr2, rssi, "Remote ID (NAN)");

  // Transmitter side
  bool txHit = false;
  int conf = flockOui(addr2);
  if (conf >= 0) {
    txHit = true;
    uint8_t method = M_WIFI_OUI;
    if (mgmt && subtype == 4) {                     // probe request
      const uint8_t* ies = p + 24;
      int ilen = len - 24;
      const uint8_t* ssid;
      if (findSsid(ies, ilen, &ssid) == 0) {        // wildcard probe
        method = M_WIFI_PROBE;
        if (conf < 3) conf = 3;
        // sig_len may or may not include the 4-byte FCS
        if (probeSigMatches(ies, ilen) || (ilen > 4 && probeSigMatches(ies, ilen - 4))) {
          method = M_WIFI_PROBE_SIG;
          conf = 4;
        }
      }
    }
    wifiHit(CAT_FLOCK, method, conf, addr2, rssi, "");
  } else if (memcmp(addr2, AXON_OUI, 3) == 0) {
    txHit = true;
    wifiHit(CAT_AXON, M_WIFI_OUI, 3, addr2, rssi, "");
  } else if (cameraOui(addr2)) {
    txHit = true;
    wifiHit(CAT_CAMERA, M_CAM_OUI, 2, addr2, rssi, "");
  }

  // Network audit: read the security a beacon / probe-response advertises.
  if (auditOn && mgmt && (subtype == 8 || subtype == 5)) {
    net::ApSeen ap;
    if (net::apParse(p, len, rssi, curChannel, ap)) xQueueSend(apQ, &ap, 0);
  }
  // Network audit: note a client talking to an AP, to count devices on it.
  if (auditOn && !mgmt && type == WIFI_PKT_DATA) {
    bool toDS = p[1] & 0x01, fromDS = p[1] & 0x02;
    net::ApSeen c = {};
    c.kind = 1;
    if (toDS && !fromDS) { memcpy(c.bssid, addr1, 6); memcpy(c.client, addr2, 6); }
    else if (fromDS && !toDS) { memcpy(c.bssid, addr2, 6); memcpy(c.client, addr1, 6); }
    else c.kind = 2;
    if (c.kind == 1 && !(c.client[0] & 0x01)) xQueueSend(apQ, &c, 0);
  }

  // SSIDs in beacons, probe responses and directed probes
  if (mgmt && (subtype == 8 || subtype == 5 || subtype == 4)) {
    int off = subtype == 4 ? 24 : 36;
    if (len > off + 2) {
      const uint8_t* ssid;
      int slen = findSsid(p + off, len - off, &ssid);
      checkSsid(ssid, slen, addr2, rssi);
      checkCameraSsid(ssid, slen, addr2, rssi);
      checkCanary(ssid, slen, addr2, rssi, subtype);
      if (subtype == 8) {
        trackKarma(addr2, ssid, slen, rssi);
        checkPwnagotchi(ssid, slen, addr2, rssi);
        if (droneBeaconIE(p + off, len - off))
          wifiHit(CAT_DRONE, M_ODID_WIFI, 4, addr2, rssi, "Remote ID (beacon)");
        // Beacon-spam attack: a flood of beacons from random (locally-
        // administered) BSSIDs. Real APs beacon from their vendor OUI.
        if ((addr2[0] & 0x02) && !(addr2[0] & 0x01)) {
          memcpy(beaconSpamMac, addr2, 6);
          beaconSpamCount++;
        }
      } else if (subtype == 5) {
        trackKarma(addr2, ssid, slen, rssi);
      }
    }
  }

  // Receiver / BSSID side: a sleeping camera still shows up as the target of
  // frames from nearby APs. Second-hand, so the RSSI is the AP's, not the
  // camera's, and confidence is low.
  if (!txHit && !(addr1[0] & 0x01)) {
    if (flockOui(addr1) >= 2) wifiHit(CAT_FLOCK, M_WIFI_OUI_RX, 1, addr1, rssi, "");
    else if (flockOui(addr3) >= 2 && memcmp(addr3, addr2, 6) != 0)
      wifiHit(CAT_FLOCK, M_WIFI_OUI_RX, 1, addr3, rssi, "");
  }
}

static void wifiStart() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  wifi_promiscuous_filter_t filt = {};
  filt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA;
  esp_wifi_set_promiscuous_filter(&filt);
  esp_wifi_set_promiscuous_rx_cb(wifiSniffer);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(curChannel, WIFI_SECOND_CHAN_NONE);
}

// ---------------------------------------------------------------------- BLE
static Recent bleRecent[24];
static uint8_t bleCursor = 0;

static void bleHit(uint8_t cat, uint8_t method, uint8_t conf, const uint8_t* mac,
                   int8_t rssi, const char* detail) {
  bool hunted = finding && memcmp(mac, findMac, 6) == 0;
  if (!hunted && throttled(bleRecent, 24, &bleCursor, mac, method, 2000)) return;
  pushHit(cat, method, conf, mac, rssi, 0, detail);
}

static bool isTenDigits(const char* s) {
  if (strlen(s) != 10) return false;
  for (int i = 0; i < 10; i++) if (!isdigit((unsigned char)s[i])) return false;
  return true;
}

class ScanCB : public NimBLEAdvertisedDeviceCallbacks {
  NimBLEUUID flockGatt{FLOCK_GATT_UUID};
  NimBLEUUID meshtastic{MESHTASTIC_SVC_UUID};

  void onResult(NimBLEAdvertisedDevice* dev) override {
    mesh::onScanResult(dev);
    int8_t rssi = dev->getRSSI();
    if (bleDebugUntil && millis() < bleDebugUntil) {
      char nm[40] = "";
      if (dev->haveName()) sanitize(nm, sizeof(nm), (const uint8_t*)dev->getName().data(), dev->getName().size());
      char svcs[120] = "";
      for (int i = 0; i < dev->getServiceUUIDCount() && strlen(svcs) < 88; i++) {
        strlcat(svcs, dev->getServiceUUID(i).toString().c_str(), sizeof(svcs));
        strlcat(svcs, " ", sizeof(svcs));
      }
      char mfg[48] = "";
      if (dev->haveManufacturerData()) {
        std::string md = dev->getManufacturerData();
        for (size_t i = 0; i < md.size() && i < 18; i++) sprintf(mfg + i * 2, "%02x", (uint8_t)md[i]);
      }
      Serial.printf("{\"t\":\"ble\",\"addr\":\"%s\",\"at\":%d,\"rssi\":%d,\"name\":\"%s\",\"svc\":\"%s\",\"mfg\":\"%s\"}\n",
                    dev->getAddress().toString().c_str(), dev->getAddress().getType(), rssi, nm, svcs, mfg);
    }
    if (rssi < RSSI_MIN) return;
    NimBLEAddress addr = dev->getAddress();
    const uint8_t* n = addr.getNative();            // little-endian
    uint8_t mac[6] = {n[5], n[4], n[3], n[2], n[1], n[0]};
    bool flipperOui = memcmp(mac, FLIPPER_OUI, 3) == 0;   // STM radio: likely a Flipper
    char detail[48] = "";

    if (addr.getType() == BLE_ADDR_PUBLIC && memcmp(mac, AXON_OUI, 3) == 0) {
      if (dev->haveName()) {
        std::string nm = dev->getName();
        sanitize(detail, sizeof(detail), (const uint8_t*)nm.data(), nm.size());
      }
      bleHit(CAT_AXON, M_BLE_OUI, 4, mac, rssi, detail);
      return;
    }

    if (dev->haveName()) {
      std::string nm = dev->getName();
      char name[48];
      sanitize(name, sizeof(name), (const uint8_t*)nm.data(), nm.size());
      if (strncasecmp(name, "Penguin-", 8) == 0 || containsNoCase(name, "FS Ext Battery") ||
          strncasecmp(name, "Flock", 5) == 0) {
        bleHit(CAT_FLOCK, M_BLE_NAME, 4, mac, rssi, name);
        return;
      }
      if (isTenDigits(name)) {                       // alternate Penguin naming
        bleHit(CAT_FLOCK, M_BLE_NAME, 2, mac, rssi, name);
        return;
      }
      if (strncasecmp(name, "Axon", 4) == 0) {
        bleHit(CAT_AXON, M_BLE_NAME, 3, mac, rssi, name);
        return;
      }
      if (strncasecmp(name, "MeshCore", 8) == 0) {
        bleHit(CAT_MESH, M_BLE_NAME, 2, mac, rssi, name);
        return;
      }
      for (size_t k = 0; k < FLIPPER_NAME_COUNT; k++) {   // "Flipper ...", "BadKB ...", etc.
        if (containsNoCase(name, FLIPPER_NAMES[k])) {
          bleHit(CAT_ATTACK, M_FLIPPER, 4, mac, rssi, name);
          return;
        }
      }
      for (size_t k = 0; k < SKIMMER_NAME_COUNT; k++) {
        if (strncasecmp(name, SKIMMER_NAMES[k], strlen(SKIMMER_NAMES[k])) == 0) {
          bleHit(CAT_SKIMMER, M_SKIMMER, 3, mac, rssi, name);
          return;
        }
      }
      if (droneName(name)) {                           // DJI/Autel/etc. in BLE
        bleHit(CAT_DRONE, M_DRONE_SSID, 3, mac, rssi, name);
        return;
      }
      if (uint8_t tc = trackerName(name)) {            // named item trackers
        bleHit(CAT_TRACKER, M_TRACKER_NAME, tc, mac, rssi, name);
        return;
      }
    }

    for (int i = 0; i < dev->getServiceUUIDCount(); i++) {
      NimBLEUUID u = dev->getServiceUUID(i);
      if (u.bitSize() == 16) {
        uint16_t v = u.getNative()->u16.value;
        if ((v & 0xFFF0) == FLIPPER_SVC_BASE) {       // Flipper Zero, any name
          const char* color = v == 0x3081 ? "black" : v == 0x3082 ? "white" : v == 0x3083 ? "clear" : "";
          char fd[40];
          snprintf(fd, sizeof(fd), "Flipper Zero %s", color);
          bleHit(CAT_ATTACK, M_FLIPPER, 4, mac, rssi, fd);
          return;
        }
        if (v == HID_SVC_UUID && flipperOui) {        // Flipper running BadKB/BadBT keyboard injection
          bleHit(CAT_ATTACK, M_FLIPPER, 4, mac, rssi, "Flipper BadKB (fake keyboard)");
          return;
        }
        if (v >= RAVEN_SVC_MIN && v <= RAVEN_SVC_MAX) {
          snprintf(detail, sizeof(detail), "svc 0x%04X", v);
          bleHit(CAT_RAVEN, M_BLE_SVC, 3, mac, rssi, detail);
          return;
        }
        if (v == SVC_TILE || v == SVC_TILE_ALT) { bleHit(CAT_TRACKER, M_TILE, 2, mac, rssi, ""); return; }
        if (v == SVC_SMARTTAG) { bleHit(CAT_TRACKER, M_SMARTTAG, 2, mac, rssi, ""); return; }
        if (v == SVC_CHIPOLO)  { bleHit(CAT_TRACKER, M_CHIPOLO, 2, mac, rssi, ""); return; }
        if (v == SVC_META)     { bleHit(CAT_GLASSES, M_BLE_SVC, 2, mac, rssi, "Meta wearable"); return; }
      } else if (u.equals(flockGatt)) {
        bleHit(CAT_FLOCK, M_BLE_SVC, 4, mac, rssi, "Flock GATT service");
        return;
      } else if (u.equals(meshtastic)) {
        bleHit(CAT_MESH, M_MESHTASTIC, 3, mac, rssi, "Meshtastic");
        return;
      }
    }

    for (int i = 0; i < dev->getServiceDataCount(); i++) {
      NimBLEUUID u = dev->getServiceDataUUID(i);
      if (u.bitSize() != 16) continue;
      uint16_t v = u.getNative()->u16.value;
      std::string sd = dev->getServiceData(i);
      if (v == SVC_SMARTTAG) { bleHit(CAT_TRACKER, M_SMARTTAG, 2, mac, rssi, ""); return; }
      if (v == ODID_BLE_SVC && !sd.empty() && (uint8_t)sd[0] == 0x0D) {
        bleHit(CAT_DRONE, M_ODID_BLE, 4, mac, rssi, "Remote ID (BLE)");
        return;
      }
      if (v == SVC_FASTPAIR || v == SVC_NEARBY) { memcpy(bleSpamMac, mac, 6); bleSpamCount++; return; }
      if (v == SVC_EDDYSTONE && !sd.empty()) {
        uint8_t frame = (uint8_t)sd[0];
        if (frame == 0x40 || frame == 0x41) {
          bleHit(CAT_TRACKER, M_FMDN, 2, mac, rssi, "");
        } else {
          const char* kind = frame == 0x00 ? "UID" : frame == 0x10 ? "URL"
                           : frame == 0x20 ? "TLM" : frame == 0x30 ? "EID" : "?";
          bleHit(CAT_BEACON, M_EDDYSTONE, 1, mac, rssi, kind);
        }
        return;
      }
    }

    if (dev->haveManufacturerData()) {
      std::string md = dev->getManufacturerData();
      if (md.size() < 2) return;
      const uint8_t* d = (const uint8_t*)md.data();
      uint16_t cid = d[0] | (d[1] << 8);
      if (cid == BLE_CID_XUNTONG) {
        sanitize(detail, sizeof(detail), d + 2, md.size() - 2);
        bleHit(CAT_FLOCK, M_BLE_MFG, 3, mac, rssi, detail);
      } else if (cid == BLE_CID_APPLE && md.size() >= 25 && d[2] == 0x02 && d[3] == 0x15) {
        char* o = detail;
        for (int k = 0; k < 16; k++) o += sprintf(o, "%02X", d[4 + k]);
        snprintf(o, sizeof(detail) - 32, " %u/%u", (d[20] << 8) | d[21], (d[22] << 8) | d[23]);
        bleHit(CAT_BEACON, M_IBEACON, 1, mac, rssi, detail);
      } else if (cid == BLE_CID_APPLE && md.size() >= 4 && d[2] == 0x12 && d[3] == 0x19) {
        // Long Find My frame: the tag is away from its owner's phone.
        bleHit(CAT_TRACKER, M_FINDMY, 2, mac, rssi, "separated from owner");
      } else if (cid == BLE_CID_APPLE && md.size() >= 4 &&
                 (d[2] == APPLE_PROX_PAIR || d[2] == APPLE_NEARBY_ACT)) {
        // These Continuity sub-types are what BLE-spam tools flood; the rate
        // test in loop() decides, since one real device emits them too.
        memcpy(bleSpamMac, mac, 6);
        bleSpamCount++;
      } else if (cid == BLE_CID_META || cid == BLE_CID_META_TECH) {
        bleHit(CAT_GLASSES, M_BLE_MFG, 2, mac, rssi, "Meta wearable");
      }
    }

    // Nothing specific matched, but the radio is an ST part like the Flipper's.
    // Too broad to alarm on, so it is listed quietly at low confidence.
    if (flipperOui) bleHit(CAT_ATTACK, M_FLIPPER, 2, mac, rssi, "STM radio (maybe Flipper)");
  }
};

class ServerCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, ble_gap_conn_desc*) override {
    appMtu = 23;
    appConnected = true;
  }
  void onDisconnect(NimBLEServer*) override {
    appConnected = false;
    if (!stealthOn) NimBLEDevice::startAdvertising();
  }
  void onMTUChange(uint16_t mtu, ble_gap_conn_desc*) override { appMtu = mtu; }
};

class RxCB : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c) override {
    std::string v = c->getValue();
    if (v.rfind("list", 0) == 0) wantList = true;
    else if (v.rfind("clear", 0) == 0) wantClear = true;
    else if (v.rfind("mute 1", 0) == 0) muted = true;
    else if (v.rfind("mute 0", 0) == 0) muted = false;
    else if (v.rfind("canary ", 0) == 0) { strlcpy(canaryPending, v.c_str() + 7, sizeof(canaryPending)); wantCanary = true; }
    else if (v == "canary") { canaryPending[0] = '\0'; wantCanary = true; }
  }
};

static void bleStart() {
  NimBLEDevice::init("MeshWatch");
  NimBLEDevice::setMTU(247);

  NimBLEServer* server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCB());
  NimBLEService* svc = server->createService(SVC_UUID);
  txChr = svc->createCharacteristic(TX_UUID, NIMBLE_PROPERTY::NOTIFY);
  NimBLECharacteristic* rx =
      svc->createCharacteristic(RX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  rx->setCallbacks(new RxCB());
  svc->start();

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(SVC_UUID);
  adv->setScanResponse(true);
  adv->start();

  // Active scanning is needed to read device names, which several signatures
  // depend on. The 50% duty cycle leaves the shared radio free for WiFi.
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setAdvertisedDeviceCallbacks(new ScanCB(), true);
  scan->setActiveScan(true);
  scan->setInterval(160);
  scan->setWindow(80);
  scan->setMaxResults(0);
  scan->start(0, nullptr, false);
}

// Stealth: stop emitting detectable RF. Active scanning sends scan requests and
// our GATT server advertises "MeshWatch", so both are turned off; WiFi stays
// receive-only and the radio link is a low-duty connection, not a beacon.
static void applyStealth() {
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->stop();
  scan->setActiveScan(!stealthOn);
  scan->start(0, nullptr, false);
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (stealthOn) adv->stop();
  else if (!appConnected) adv->start();
  if (stealthOn) muted = true;
}

// ------------------------------------------------------------------- output
static void sendLine(const char* line) {
  Serial.println(line);
  if (!appConnected || !txChr) return;
  size_t len = strlen(line);
  size_t chunk = appMtu > 23 ? (size_t)appMtu - 3 : 20;
  for (size_t off = 0; off <= len; off += chunk) {
    size_t n = len - off;
    bool last = n < chunk;
    if (!last) n = chunk;
    uint8_t buf[250];
    memcpy(buf, line + off, n);
    if (last) buf[n++] = '\n';
    txChr->setValue(buf, n);
    txChr->notify();
    delay(4);
    if (last) break;
  }
}

static void emitDev(const Dev& d, const char* ev) {
  uint32_t now = millis();
  char line[320];
  snprintf(line, sizeof(line),
    "{\"t\":\"det\",\"ev\":\"%s\",\"id\":%u,\"cat\":\"%s\",\"m\":\"%s\",\"lbl\":\"%s\","
    "\"mac\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"rssi\":%d,\"pk\":%d,\"conf\":%u,"
    "\"n\":%lu,\"ch\":%u,\"age\":%lu,\"dur\":%lu,\"persist\":%d,\"rot\":%d,\"hp\":%d,\"lat\":%.6f,\"lon\":%.6f,\"d\":\"%s\"}",
    ev, d.id, CAT_KEY[d.cat], METHOD_KEY[d.method], labelFor(d.cat, d.method),
    d.mac[0], d.mac[1], d.mac[2], d.mac[3], d.mac[4], d.mac[5], d.rssi, d.peak, d.conf,
    (unsigned long)d.count, d.ch, (unsigned long)((now - d.last) / 1000),
    (unsigned long)((d.last - d.first) / 1000), d.persist ? 1 : 0, d.rotated ? 1 : 0,
    d.hasPos ? 1 : 0, d.hasPos ? d.lat : 0, d.hasPos ? d.lon : 0, d.detail);
  sendLine(line);
}

static int activeCount(uint8_t cat) {
  uint32_t now = millis();
  int n = 0;
  for (auto& d : devs) if (d.used && d.cat == cat && now - d.last < ACTIVE_MS) n++;
  return n;
}

static void emitStatus() {
  char line[200];
  snprintf(line, sizeof(line),
    "{\"t\":\"st\",\"fw\":\"%s\",\"up\":%lu,\"bat\":%d,\"mute\":%d,\"ch\":%u,"
    "\"flock\":%d,\"raven\":%d,\"axon\":%d,\"tracker\":%d,\"glasses\":%d,\"beacon\":%d}",
    FW_VERSION, (unsigned long)(millis() / 1000), (int)M5.Power.getBatteryLevel(), muted ? 1 : 0,
    curChannel, activeCount(CAT_FLOCK), activeCount(CAT_RAVEN), activeCount(CAT_AXON),
    activeCount(CAT_TRACKER), activeCount(CAT_GLASSES), activeCount(CAT_BEACON));
  sendLine(line);
}

static void alertSound(uint8_t cat, bool persist) {
  if (muted) return;
  if (persist) {
    M5.Speaker.tone(1800, 120);
    M5.Speaker.tone(1800, 120, -1, false);
    M5.Speaker.tone(1800, 120, -1, false);
    return;
  }
  // A distinct signature per threat class, so the category is recognisable by
  // ear without looking at the screen.
  switch (cat) {
    case CAT_FLOCK:                         // rising two-tone: fixed ALPR camera
    case CAT_RAVEN:
      M5.Speaker.tone(2000, 70);
      M5.Speaker.tone(2800, 110, -1, false);
      break;
    case CAT_AXON:                          // double chirp: body cam
      M5.Speaker.tone(2600, 70);
      M5.Speaker.tone(2600, 70, -1, false);
      break;
    case CAT_TRACKER:                       // soft low-high pair: item tracker
      M5.Speaker.tone(1200, 90);
      M5.Speaker.tone(1700, 90, -1, false);
      break;
    case CAT_GLASSES:                       // high single: wearable camera
      M5.Speaker.tone(3200, 120);
      break;
    case CAT_DEAUTH:                         // low buzz: active WiFi attack
      M5.Speaker.tone(900, 250);
      break;
    case CAT_ROGUE:                          // warble: rogue AP / Pineapple
      M5.Speaker.tone(1500, 70);
      M5.Speaker.tone(1050, 70, -1, false);
      M5.Speaker.tone(1500, 70, -1, false);
      break;
    case CAT_ATTACK:                         // fast triple high: Flipper / spam
      M5.Speaker.tone(3000, 55);
      M5.Speaker.tone(3000, 55, -1, false);
      M5.Speaker.tone(3000, 55, -1, false);
      break;
    case CAT_SKIMMER:                        // low double: card-skimmer module
      M5.Speaker.tone(1000, 90);
      M5.Speaker.tone(1000, 90, -1, false);
      break;
    case CAT_CAMERA:                         // mid falling: WiFi camera
      M5.Speaker.tone(2400, 80);
      M5.Speaker.tone(1800, 110, -1, false);
      break;
    case CAT_DRONE:                          // rising sweep feel: drone
      M5.Speaker.tone(1600, 60);
      M5.Speaker.tone(2200, 60, -1, false);
      M5.Speaker.tone(2800, 90, -1, false);
      break;
    case CAT_CANARY:                         // urgent high-low: evil twin / bait
      M5.Speaker.tone(3400, 90);
      M5.Speaker.tone(2000, 130, -1, false);
      break;
    default:
      M5.Speaker.tone(1400, 60);
  }
}

// -------------------------------------------------------------------- table
static int findDev(const Hit& h) {
  for (int i = 0; i < MAX_DEVS; i++)
    if (devs[i].used && devs[i].cat == h.cat && memcmp(devs[i].mac, h.mac, 6) == 0) return i;
  return -1;
}

// No exact MAC match: look for the same unit under a rotated address. Match on
// the identity fingerprint, but only when the candidate's current address has
// gone quiet (its advertising stopped), which is what a rotation looks like;
// two of the same device advertising at once both stay active and are not
// merged. Returns its index (caller adopts the new MAC), or -1.
#define ROTATE_QUIET_MS 4000
static int findDevRotated(const Hit& h) {
  if (!h.fp) return -1;
  uint32_t now = millis();
  int best = -1;
  for (int i = 0; i < MAX_DEVS; i++) {
    Dev& d = devs[i];
    if (!d.used || d.cat != h.cat || d.fp != h.fp) continue;
    if (memcmp(d.mac, h.mac, 6) == 0) continue;
    if (now - d.last < ROTATE_QUIET_MS) continue;          // still active = a twin
    if (best < 0 || (int32_t)(d.last - devs[best].last) > 0) best = i;
  }
  return best;
}

// Free slot, else the stalest entry, preferring to evict non-threats.
static int allocDev() {
  int victim = -1;
  bool victimThreat = true;
  for (int i = 0; i < MAX_DEVS; i++) {
    if (!devs[i].used) return i;
    bool t = isThreat(devs[i].cat);
    if (victim < 0 || (victimThreat && !t) ||
        (victimThreat == t && (int32_t)(devs[i].last - devs[victim].last) < 0)) {
      victim = i;
      victimThreat = t;
    }
  }
  return victim;
}

static void wake() {
  lastInput = millis();
  if (asleep && getCpuFrequencyMhz() < 240) setCpuFrequencyMhz(240);
  asleep = false;                     // the backlight glides up in loop()
}

static void raise(int idx, bool persist) {
  wake();
  bannerDev = idx;
  bannerConv = -1;
  bannerConvoy = 0;
  devs[idx].fwdPending = true;
  bannerUntil = millis() + BANNER_MS;
  const Dev& rd = devs[idx];
  if (closeAlarm && !muted && isThreat(rd.cat) && rd.rssi >= CLOSE_RSSI) {
    M5.Speaker.tone(3000, 90);                       // urgent: threat is very close
    M5.Speaker.tone(2200, 90, -1, false);
    M5.Speaker.tone(3000, 90, -1, false);
  } else {
    alertSound(rd.cat, persist);
  }
}

static void handleHit(const Hit& h) {
  if (!(scanMask & (1 << h.cat))) return;
  uint32_t now = millis();
  int i = findDev(h);
  bool fresh = false;
  bool upgraded = false;

  if (i < 0) {                                   // same unit under a rotated MAC?
    i = findDevRotated(h);
    if (i >= 0) { memcpy(devs[i].mac, h.mac, 6); devs[i].rotated = true; }
  }
  if (i < 0) {
    i = allocDev();
    Dev& d = devs[i];
    memset(&d, 0, sizeof(d));
    d.used = true;
    d.id = nextId++;
    d.cat = h.cat; d.method = h.method; d.conf = h.conf;
    memcpy(d.mac, h.mac, 6);
    d.fp = h.fp;
    d.first = now;
    d.peak = h.rssi;
    d.lastMinute = UINT32_MAX;
    strlcpy(d.detail, h.detail, sizeof(d.detail));
    fresh = true;
  }

  Dev& d = devs[i];
  if (!fresh && now - d.last > REDISCOVER_MS) fresh = true;
  if (h.conf > d.conf) {
    upgraded = d.conf < CONF_ALERT && h.conf >= CONF_ALERT;
    d.conf = h.conf;
    d.method = h.method;
    if (h.detail[0]) strlcpy(d.detail, h.detail, sizeof(d.detail));
  } else if (!d.detail[0] && h.detail[0]) {
    strlcpy(d.detail, h.detail, sizeof(d.detail));
  }
  d.rssi = h.rssi;
  if (h.rssi > d.peak) d.peak = h.rssi;
  d.ch = h.ch;
  d.last = now;
  d.count++;

  uint16_t mh = macHash(h.mac);
  if (baselineState == BL_LEARNING) blAdd(mh);
  d.known = baselineState == BL_ACTIVE && blKnown(mh);
  d.ign = ignored(mh);
  double gla, glo;
  if (mesh::pos(&gla, &glo)) {
    d.lat = gla; d.lon = glo; d.hasPos = true;
    if (!d.hadFirstPos) { d.firstLat = gla; d.firstLon = glo; d.hadFirstPos = true; }
    else {
      float m = distM(d.firstLat, d.firstLon, (float)gla, (float)glo);
      if (m > d.movedM) d.movedM = m;
    }
  }

  uint32_t minute = now / 60000;
  bool nowPersistent = false;
  if (minute != d.lastMinute) {
    d.lastMinute = minute;
    d.minutes++;
    if (!d.persist && isFollowing(d)) {
      d.persist = true;
      nowPersistent = true;
    }
  }

  bool suppress = (baselineState == BL_ACTIVE && d.known) || d.ign;
  if (nowPersistent && !suppress) {
    raise(i, true);
    d.lastEmit = now;
    emitDev(d, "persist");
  } else if (fresh || upgraded) {
    bool doAlert;
    if (d.ign) doAlert = false;
    else if (baselineState == BL_ACTIVE) doAlert = fresh && !d.known;   // anything new to the area
    else doAlert = isThreat(d.cat) && d.conf >= CONF_ALERT;
    if (doAlert) {
      d.isNew = baselineState == BL_ACTIVE && !d.known;
      raise(i, false);
    }
    d.lastEmit = now;
    emitDev(d, "new");
  } else if (now - d.lastEmit > UPDATE_EMIT_MS) {
    d.lastEmit = now;
    emitDev(d, "upd");
  }
}

#include "ui.h"

// USB serial debug commands: "a" / "b" click, "A" / "B" hold, "pick NAME" chooses
// the radio whose name contains NAME, "pin 123456" sets the radio PIN,
// "fake" injects a test beacon, "clear" empties the detection list, "canary
// <ssid>" arms the canary bait name (bare "canary" clears it), "lockoff" clears
// the device lock, "shot" dumps the screen as RGB565 hex, "perf" prints frame
// statistics since the last "perf", "zone N" picks a time zone from ZONES.
static bool simA, simB, simAHold, simBHold;
static struct { uint32_t frames, drawUs, drawMax, gapMax, since; } perf;

static void serialCommands() {
  static char cmd[64];
  static uint8_t n = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') {
      if (n < sizeof(cmd) - 1) cmd[n++] = c;
      continue;
    }
    cmd[n] = '\0';
    n = 0;
    if (!strcmp(cmd, "a")) simA = true;
    else if (!strcmp(cmd, "b")) simB = true;
    else if (!strcmp(cmd, "A")) simAHold = true;
    else if (!strcmp(cmd, "B")) simBHold = true;
    else if (!strncmp(cmd, "pick ", 5)) {
      mesh::Radio list[6];
      int n = mesh::radios(list, 6);
      for (int i = 0; i < n; i++)
        if (strstr(list[i].name, cmd + 5)) { mesh::choose(list[i].slot); break; }
    }
    else if (!strcmp(cmd, "clear")) wantClear = true;
    else if (!strncmp(cmd, "canary ", 7)) setCanary(cmd + 7);
    else if (!strcmp(cmd, "canary")) setCanary("");
    else if (!strcmp(cmd, "home")) goHome();
    else if (!strcmp(cmd, "summary")) { goHome(); openScreen(SCR_SUMMARY); }
    else if (!strcmp(cmd, "blescan")) bleDebugUntil = millis() + 25000;
    else if (!strcmp(cmd, "lockoff")) {
      lockOn = false; locked = false;
      uiPrefs.putBool("lockon", false);
    }
    else if (!strcmp(cmd, "fake")) {
      // synthetic beacon for testing the UI without real hardware nearby
      static const uint8_t mac[6] = {0x02, 0x00, 0x00, 0xfa, 0xce, 0x01};
      pushHit(CAT_BEACON, M_IBEACON, 1, mac, -45 - (int)(millis() / 400 % 40), 0, "TEST BEACON");
    }
    else if (!strcmp(cmd, "fakecam")) {
      static const uint8_t m[6] = {0xec, 0x71, 0xdb, 0x11, 0x22, 0x33};
      pushHit(CAT_CAMERA, M_CAM_SSID, 3, m, -55, 6, "Reolink-Cam");
    }
    else if (!strcmp(cmd, "fakedrone")) {
      static const uint8_t m[6] = {0x3c, 0x1a, 0x2b, 0x44, 0x55, 0x66};
      pushHit(CAT_DRONE, M_ODID_WIFI, 4, m, -60, 6, "Remote ID (beacon)");
    }
    else if (!strcmp(cmd, "fakebspam")) {
      static const uint8_t m[6] = {0xde, 0xad, 0xbe, 0xef, 0x00, 0x01};
      pushHit(CAT_ATTACK, M_BEACON_SPAM, 3, m, -48, 6, "61 fake APs / 3 s");
    }
    else if (!strcmp(cmd, "fakehandshake")) {
      static const uint8_t m[6] = {0xa0, 0x63, 0x91, 0x12, 0x34, 0x56};
      pushHit(CAT_ATTACK, M_HANDSHAKE, 4, m, -53, 6, "deauth + EAPOL capture");
    }
    else if (!strcmp(cmd, "fakedronewifi")) {
      static const uint8_t m[6] = {0x60, 0x60, 0x1f, 0x11, 0x22, 0x33};
      pushHit(CAT_DRONE, M_DRONE_SSID, 3, m, -58, 6, "Mavic-Air-2S");
    }
    else if (!strcmp(cmd, "faketracker")) {
      static const uint8_t m[6] = {0x02, 0x7b, 0xee, 0x44, 0x55, 0x66};
      pushHit(CAT_TRACKER, M_TRACKER_NAME, 3, m, -62, 0, "PebbleBee Clip");
    }
    else if (!strcmp(cmd, "fakeconvoy")) wantFakeConvoy = true;
    else if (!strcmp(cmd, "fakerot")) {
      // same named unit, a new MAC each call: tests MAC-rotation grouping
      static uint8_t seq = 0;
      uint8_t m[6] = {0x02, 0x11, 0x22, 0x33, 0x44, (uint8_t)(0x50 + seq++)};
      pushHit(CAT_AXON, M_BLE_NAME, 3, m, -61, 0, "RotUnit-77");
    }
    else if (!strncmp(cmd, "fakeap ", 7)) {
      net::ApSeen a = {}; int sec = 0, pmf = 0, wps = 0, off = 0;
      sscanf(cmd + 7, "%d %d %d %n", &sec, &pmf, &wps, &off);
      static uint8_t seq = 0; seq++;
      uint8_t b[6] = {0x24, 0xa4, 0x3c, 0x10, 0x20, seq}; memcpy(a.bssid, b, 6);
      strlcpy(a.ssid, cmd + 7 + off, sizeof(a.ssid));
      a.channel = 6; a.rssi = -40 - seq; a.sec = sec; a.pmf = pmf; a.wps = wps;
      a.cipher = sec >= net::SEC_WPA2 ? net::CIP_CCMP : sec == net::SEC_WPA ? net::CIP_TKIP : net::CIP_NONE;
      auditOn = true; net::apSubmit(a);
    }
    else if (!strcmp(cmd, "fakecanary")) {
      static const uint8_t m[6] = {0x02, 0xca, 0x11, 0x7a, 0xb1, 0x70};
      pushHit(CAT_CANARY, M_CANARY_AP, 4, m, -57, 6, canarySsid[0] ? canarySsid : "my-canary");
    }
    else if (!strcmp(cmd, "fakefollow")) wantFakeFollow = true;
    else if (!strncmp(cmd, "zone ", 5)) { setZone(atoi(cmd + 5)); uiPrefs.putUChar("zone", zone); Serial.printf("{\"t\":\"dbg\",\"msg\":\"zone %s\"}\n", ZONES[zone].name); }
    else if (!strncmp(cmd, "pin ", 4)) mesh::setPin(strtoul(cmd + 4, nullptr, 10));
    else if (!strcmp(cmd, "perf")) {
      uint32_t ms = millis() - perf.since;
      Serial.printf("{\"t\":\"perf\",\"fps\":%.1f,\"draw_us\":%lu,\"draw_max_us\":%lu,\"gap_max_ms\":%lu,\"heap\":%lu}\n",
                    perf.frames * 1000.0f / (ms ? ms : 1), (unsigned long)(perf.frames ? perf.drawUs / perf.frames : 0),
                    (unsigned long)perf.drawMax, (unsigned long)perf.gapMax, (unsigned long)ESP.getFreeHeap());
      perf = {};
      perf.since = millis();
    }
    else if (!strcmp(cmd, "shot")) {
      const uint8_t* px = (const uint8_t*)g::fb;
      static const char HEX_DIGITS[] = "0123456789abcdef";
      char row[962];
      Serial.println("SHOT 240 135");
      for (int y = 0; y < 135; y++) {
        for (int x = 0; x < 480; x++) {
          row[x * 2] = HEX_DIGITS[px[y * 480 + x] >> 4];
          row[x * 2 + 1] = HEX_DIGITS[px[y * 480 + x] & 15];
        }
        row[960] = '\n'; row[961] = '\0';
        Serial.print(row);
      }
      Serial.println("END");
    }
  }
}

static bool inputSeen = false;        // draw the response right away
static void readButtons() {
  static uint32_t aDown = 0, bDown = 0;
  static bool swallow = false;        // the press that woke the screen does nothing else
  uint32_t now = millis();
  bool pa = M5.BtnA.isPressed(), pb = M5.BtnB.isPressed();
  if (!pa) aDown = 0; else if (!aDown) aDown = now;
  if (!pb) bDown = 0; else if (!bDown) bDown = now;

  bool ca = M5.BtnA.wasClicked(), cb = M5.BtnB.wasClicked(), ha = M5.BtnA.wasHold(), hb = M5.BtnB.wasHold();
  if (ca || cb || ha || hb)
    Serial.printf("{\"t\":\"btn\",\"a\":%d,\"b\":%d,\"hold\":%d}\n", ca || ha, cb || hb, ha || hb);
  Input in = {ca || simA, cb || simB, ha || simAHold, hb || simBHold,
              aDown ? now - aDown + 1 : 0, bDown ? now - bDown + 1 : 0};
  simA = simB = simAHold = simBHold = false;
  bool event = in.a || in.b || in.aHold || in.bHold;
  if (pa || pb || event) {
    if (asleep) swallow = true;
    wake();
  }
  if (swallow) {
    if (!pa && !pb) swallow = false;  // released, and its click is dropped with it
    in = {};
  }
  if (event) inputSeen = true;
  handleInput(in);
}

// Hands the finished frame to the display by DMA and returns at once; the next
// frame is only drawn when frameSent() says the buffer is free again.
static bool pushing = false;
static bool frameSent() {
  if (!pushing) return true;
  if (M5.Display.dmaBusy()) return false;
  M5.Display.endWrite();
  pushing = false;
  return true;
}
static void pushFrame() {
  M5.Display.startWrite();
  M5.Display.pushImageDMA(0, 0, g::W, g::H, (const lgfx::swap565_t*)g::fb);
  pushing = true;
}

// Sends pending alerts to the mesh, spaced out to respect LoRa airtime.
static void forwardAlerts() {
  static uint32_t lastSent = 0;
  uint32_t now = millis();
  if (lastSent && now - lastSent < FWD_GAP_MS) return;
  for (int i = 0; i < MAX_DEVS; i++) {
    Dev& d = devs[i];
    if (!d.used || !d.fwdPending) continue;
    if (!fwdOn || (d.lastFwd && now - d.lastFwd < FWD_COOLDOWN_MS)) { d.fwdPending = false; continue; }
    if (mesh::state() != mesh::READY) continue;
    int target = -1;
    for (int k = 0; k < MESH_MAX_CONVS; k++) {
      const mesh::Conv& c = mesh::conv(k);
      if (c.used && c.channel && c.chIdx == fwdCh) target = k;
    }
    if (target < 0) return;
    char text[MESH_TEXT_MAX + 1];
    snprintf(text, sizeof(text), "[MW] %s%s c%u %ddBm %02x:%02x:%02x:%02x:%02x:%02x %s",
             d.persist ? "Following? " : "", labelFor(d.cat, d.method), d.conf, d.rssi, d.mac[0],
             d.mac[1], d.mac[2], d.mac[3], d.mac[4], d.mac[5], d.cat == CAT_TRACKER ? "" : d.detail);
    mesh::send(target, text);
    d.fwdPending = false;
    d.lastFwd = now ? now : 1;
    lastSent = now;
    return;
  }
}

static int fwdConvIndex() {
  for (int k = 0; k < MESH_MAX_CONVS; k++) {
    const mesh::Conv& c = mesh::conv(k);
    if (c.used && c.channel && c.chIdx == fwdCh) return k;
  }
  return -1;
}

// Periodic compact summary of what is in range, sent to the mesh so a team or
// base station keeps a picture without anyone touching the stick.
#define REPORT_INTERVAL_MS 300000   // 5 minutes
static void autoReport() {
  static uint32_t lastReport = 0;
  uint32_t now = millis();
  if (!reportOn || mesh::state() != mesh::READY) return;
  if (lastReport && now - lastReport < REPORT_INTERVAL_MS) return;
  int target = fwdConvIndex();
  if (target < 0) return;
  lastReport = now;

  char text[MESH_TEXT_MAX + 1];
  int o = snprintf(text, sizeof(text), "[MW] in range:");
  bool any = false;
  for (uint8_t c = 0; c < CAT_COUNT && o < (int)sizeof(text) - 12; c++) {
    if (!isThreat(c)) continue;
    int n = activeCount(c);
    if (!n) continue;
    o += snprintf(text + o, sizeof(text) - o, " %d%s", n, CAT_SHORT[c]);
    any = true;
  }
  if (!any) o += snprintf(text + o, sizeof(text) - o, " clear");
  double la, lo;
  if (mesh::pos(&la, &lo) && o < (int)sizeof(text) - 26)
    snprintf(text + o, sizeof(text) - o, " @%.5f,%.5f", la, lo);
  mesh::send(target, text);
}

// A device counts toward a convoy if it is a person/vehicle-borne unit (not
// fixed infrastructure, not an environmental event), seen across 2+ separate
// minute-windows and still around. Already-"following" units are included.
static bool convoyCat(uint8_t c) {
  return !fixedCat(c) && c != CAT_DEAUTH && c != CAT_ROGUE && c != CAT_CANARY;
}
static int convoyUnits() {
  uint32_t now = millis();
  int n = 0;
  for (auto& d : devs) {
    if (!d.used || d.ign || d.known) continue;
    if (!convoyCat(d.cat)) continue;
    if (d.minutes < 2 || now - d.last > CONVOY_WINDOW_MS) continue;
    n++;
  }
  return n;
}

static void raiseNetAlert(int kind) {
  wake();
  bannerAlert = true; bannerConvoy = 0; bannerConv = -1; bannerDev = -1;
  strlcpy(alertTitle, kind == 1 ? "Evil twin" : "Network weakened", sizeof(alertTitle));
  strlcpy(alertLine, net::watchText, sizeof(alertLine));
  bannerUntil = millis() + BANNER_MS + 2500;
  if (!muted) { M5.Speaker.tone(2600, 110); M5.Speaker.tone(1700, 150, -1, false); }
  char line[96];
  snprintf(line, sizeof(line), "{\"t\":\"netalert\",\"kind\":%d}", kind);
  sendLine(line);
  if (fwdOn && mesh::state() == mesh::READY) {
    int target = fwdConvIndex();
    if (target >= 0) {
      char text[MESH_TEXT_MAX + 1];
      snprintf(text, sizeof(text), "[MW] NETWORK: %s (%s)", alertTitle, net::myName);
      mesh::send(target, text);
    }
  }
}

static void raiseConvoy(int n) {
  uint32_t now = millis();
  wake();
  bannerConvoy = n; bannerDev = -1; bannerConv = -1;
  bannerUntil = now + BANNER_MS + 2000;
  if (!muted) {                                       // urgent descending triple
    M5.Speaker.tone(2600, 110);
    M5.Speaker.tone(2000, 110, -1, false);
    M5.Speaker.tone(1500, 160, -1, false);
  }
  char line[64];
  snprintf(line, sizeof(line), "{\"t\":\"convoy\",\"n\":%d}", n);
  sendLine(line);

  if (fwdOn && mesh::state() == mesh::READY) {        // tell the team
    int target = fwdConvIndex();
    if (target >= 0) {
      char text[MESH_TEXT_MAX + 1];
      int o = snprintf(text, sizeof(text), "[MW] CONVOY: %d units tailing you", n);
      double la, lo;
      if (mesh::pos(&la, &lo) && o < (int)sizeof(text) - 26)
        snprintf(text + o, sizeof(text) - o, " @%.5f,%.5f", la, lo);
      mesh::send(target, text);
    }
  }
}

// Watch for a coordinated tail: several mobile units that keep recurring around
// you. No single one need trip "following"; together they do.
static void convoyCheck() {
  static uint32_t lastEval = 0, armAt = 0;
  uint32_t now = millis();
  if (now - lastEval < 3000) return;                 // cheap, every few seconds
  lastEval = now;
  int n = convoyUnits();
  if (n < CONVOY_MIN || now < armAt) return;
  armAt = now + CONVOY_COOLDOWN_MS;
  raiseConvoy(n);
}

// --------------------------------------------------------------------- main
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  sessionStart = millis();
  { const char* rr[] = {"unknown","poweron","ext","sw","panic","int_wdt","task_wdt",
                        "wdt","deepsleep","brownout","sdio"};
    int r = (int)esp_reset_reason();
    Serial.printf("{\"t\":\"boot\",\"reset\":\"%s\"}\n", (r>=0 && r<=10) ? rr[r] : "?"); }
  uiPrefs.begin("mwui", false);
  fwdOn = uiPrefs.getBool("fwd", false);
  fwdCh = uiPrefs.getUChar("fwdch", 0);
  brightness = uiPrefs.getUChar("bri", 90);
  scanMask = uiPrefs.getUShort("scan3", SCAN_ALL) & SCAN_ALL;
  // Categories added since this was last saved default to on, so a new
  // detector is never silently disabled by an old stored selection.
  uint8_t storedCats = uiPrefs.getUChar("scancnt", 0);
  if (storedCats < CAT_COUNT) scanMask |= SCAN_ALL & ~((1u << storedCats) - 1);
  uiPrefs.putUChar("scancnt", CAT_COUNT);
  screenOffSecs = uiPrefs.getUShort("soff", 0);
  stealthOn = uiPrefs.getBool("stealth", false);
  reportOn = uiPrefs.getBool("report", false);
  closeAlarm = uiPrefs.getBool("close", false);
  uiPrefs.getString("canssid", canarySsid, sizeof(canarySsid));
  canaryOn = uiPrefs.getBool("canon", false) && canarySsid[0];
  size_t ignBytes = uiPrefs.getBytesLength("ign");
  if (ignBytes && ignBytes <= sizeof(ignHashes) && ignBytes % 2 == 0) {
    uiPrefs.getBytes("ign", ignHashes, ignBytes);
    ignCount = ignBytes / 2;
  }
  if (uiPrefs.getBytesLength("mybss") == 6) {         // restore the pinned network
    uint8_t b[6];
    uiPrefs.getBytes("mybss", b, 6);
    String nm = uiPrefs.getString("myssid", "");
    net::restorePin(b, nm.c_str(), uiPrefs.getUChar("mysec", net::SEC_WPA2),
                    uiPrefs.getUChar("mypmf", 0), uiPrefs.getBool("mywps", false));
    auditOn = true;
  }
  lockOn = uiPrefs.getBool("lockon", false);
  lockPin = uiPrefs.getUInt("lockpin", 0);
  duressPin = uiPrefs.getUInt("duress", 0);
  uiPrefs.remove("evlog");   // drop any evidence log saved by older firmware
  setZone(uiPrefs.getUChar("zone", 0));
  applyTheme(uiPrefs.getUChar("theme", 0));
  M5.Display.setRotation(1);
  M5.Display.setBrightness(brightness);
  M5.BtnA.setHoldThresh(HOLD_MS);
  M5.BtnB.setHoldThresh(HOLD_MS);
  g::fb = (uint16_t*)heap_caps_calloc(g::W * g::H, 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  prevFb = (uint16_t*)ps_malloc(g::W * g::H * 2);     // without it, screens simply cut
  if (!g::fb) { Serial.println("{\"t\":\"dbg\",\"msg\":\"no memory for the screen\"}"); delay(1000); ESP.restart(); }
  M5.Speaker.setVolume(160);

  // boot splash (plays over the radio/scanner init that follows)
  M5.Speaker.tone(1500, 70);
  M5.Speaker.tone(2200, 90, -1, false);
  uint32_t t0 = millis();
  while (millis() - t0 < 1300) {
    M5.update();
    if (M5.BtnA.wasClicked() || M5.BtnB.wasClicked()) break;   // tap to skip
    if (frameSent()) { drawSplash((millis() - t0) / 1300.0f); pushFrame(); }
    delay(1);
  }
  while (!frameSent()) delay(1);
  drawSplash(1.0f);
  pushFrame();

  hitQ = xQueueCreate(48, sizeof(Hit));
  apQ = xQueueCreate(24, sizeof(net::ApSeen));
  wifiStart();
  bleStart();
  mesh::begin();
  if (stealthOn) applyStealth();
  emitStatus();

  batLevel = constrain((int)M5.Power.getBatteryLevel(), 0, 100);
  batCharging = M5.Power.isCharging();
  radarInit();
  goHome();                           // slides in over the splash
  if (lockOn && lockPin) {
    locked = true;
    startTyping(TYPE_UNLOCK);
  }
  lastInput = millis();
}

void loop() {
  static uint32_t lastHop = 0, lastDraw = 0, lastStatus = 0, lastDeauth = 0, lastFwdCheck = 0;
  static size_t hopIdx = 0;
  static mesh::State lastMeshState = mesh::SEARCHING;
  uint32_t now = millis();

  M5.update();
  serialCommands();
  readButtons();

  // While tracking a WiFi device, stay on its channel instead of hopping.
  finding = screen == SCR_TRACK;
  bool tracking = finding && findValid();
  uint8_t lockCh = tracking ? devs[findIdx].ch : 0;
  if (lockCh) {
    if (curChannel != lockCh) {
      curChannel = lockCh;
      esp_wifi_set_channel(curChannel, WIFI_SECOND_CHAN_NONE);
    }
  } else if (now - lastHop >= CHANNEL_DWELL_MS) {
    lastHop = now;
    if (curChannel >= 1 && curChannel <= 13) {         // smooth this channel's frame load
      chanLoad[curChannel] = chanLoad[curChannel] * 0.7f + chanPkts[curChannel] * 0.3f;
      chanPkts[curChannel] = 0;
    }
    hopIdx = (hopIdx + 1) % HOP_COUNT;
    curChannel = HOP[hopIdx];
    esp_wifi_set_channel(curChannel, WIFI_SECOND_CHAN_NONE);
  }

  // Geiger-style ticks: faster and higher as the signal gets stronger.
  static uint32_t lastTick = 0;
  if (tracking && !muted && now - devs[findIdx].last < 4000) {
    int r = constrain(devs[findIdx].rssi, -95, -35);
    uint32_t gap = map(r, -95, -35, 1200, 90);
    if (now - lastTick >= gap) {
      lastTick = now;
      M5.Speaker.tone(map(r, -95, -35, 900, 3200), 25);
    }
  }

  // Signed delta: wake() stamps lastInput with a millis() read taken a few ms
  // after this loop's `now`, so an unsigned `now - lastInput` underflows to a
  // huge value and the device would re-sleep on the very iteration it woke on —
  // leaving draw() gated off forever (a frozen, back-lit frame). A signed
  // compare reads that "just woke" case as a small negative idle, not a timeout.
  if (!asleep && screenOffSecs && !tracking && now >= bannerUntil &&
      (int32_t)(now - lastInput) > (int32_t)(screenOffSecs * 1000UL)) {
    asleep = true;
    setCpuFrequencyMhz(160);          // scanner stays sharp; render is gated off anyway
  }

  if (baselineState == BL_LEARNING && (int32_t)(now - blLearnUntil) >= 0) baselineState = BL_ACTIVE;

  Hit h;
  while (xQueueReceive(hitQ, &h, 0) == pdTRUE) handleHit(h);
  net::ApSeen ap;
  while (xQueueReceive(apQ, &ap, 0) == pdTRUE) net::apSubmit(ap);

  if (now - lastDeauth >= DEAUTH_WINDOW_MS) {
    lastDeauth = now;
    uint32_t n = deauthCount;
    deauthCount = 0;
    if (n >= DEAUTH_THRESHOLD) {
      Hit dh = {};
      dh.cat = CAT_DEAUTH; dh.method = M_DEAUTH; dh.conf = 3; dh.ch = curChannel;
      memcpy(dh.mac, deauthBssid, 6);
      snprintf(dh.detail, sizeof(dh.detail), "%lu frames / 5 s", (unsigned long)n);
      handleHit(dh);
    }
  }

  static uint32_t lastSpam = 0;
  if (now - lastSpam >= 3000) {
    lastSpam = now;
    uint32_t n = bleSpamCount;
    bleSpamCount = 0;
    if (n >= BLE_SPAM_THRESHOLD) {
      Hit sh = {};
      sh.cat = CAT_ATTACK; sh.method = M_BLE_SPAM; sh.conf = 3; sh.rssi = -50;
      memcpy(sh.mac, bleSpamMac, 6);
      snprintf(sh.detail, sizeof(sh.detail), "%lu adverts / 3 s", (unsigned long)n);
      handleHit(sh);
    }
    uint32_t bn = beaconSpamCount;
    beaconSpamCount = 0;
    if (bn >= WIFI_BEACON_SPAM_THRESHOLD) {
      Hit bh = {};
      bh.cat = CAT_ATTACK; bh.method = M_BEACON_SPAM; bh.conf = 3; bh.rssi = -50;
      bh.ch = curChannel;
      memcpy(bh.mac, beaconSpamMac, 6);
      snprintf(bh.detail, sizeof(bh.detail), "%lu fake APs / 3 s", (unsigned long)bn);
      handleHit(bh);
    }
    uint32_t en = eapolCount;
    eapolCount = 0;
    // A burst of handshakes with no recent deauth (e.g. a PMKID sweep). The
    // deauth-correlated case already alerted immediately in the sniffer.
    if (en >= EAPOL_BURST && (!lastDeauthMs || now - lastDeauthMs > DEAUTH_RECENT_MS)) {
      Hit eh = {};
      eh.cat = CAT_ATTACK; eh.method = M_PMKID; eh.conf = 3; eh.rssi = -50;
      eh.ch = curChannel;
      memcpy(eh.mac, eapolBssid, 6);
      snprintf(eh.detail, sizeof(eh.detail), "%lu EAPOL / 3 s", (unsigned long)en);
      handleHit(eh);
    }
  }

  mesh::loop();
  if (mesh::state() != lastMeshState) {
    lastMeshState = mesh::state();
    char line[96];
    snprintf(line, sizeof(line), "{\"t\":\"mesh\",\"state\":%d,\"radio\":\"%s\"}", (int)lastMeshState,
             mesh::radioName());
    sendLine(line);
  }

  int inc = mesh::takeIncoming();
  if (inc >= 0 && mesh::state() == mesh::READY && !(screen == SCR_THREAD && curConv == inc)) {
    wake();
    bannerConv = inc;
    bannerConvoy = 0;
    const mesh::Msg* nm = mesh::message(inc, 0);
    bannerTeam = nm && strncmp(nm->text, "[MW]", 4) == 0;   // alert from another MeshWatch
    bannerUntil = now + (bannerTeam ? BANNER_MS + 2500 : BANNER_MS);
    if (!muted) {
      if (bannerTeam) {                                     // same tone as a local threat
        M5.Speaker.tone(2000, 70);
        M5.Speaker.tone(2800, 110, -1, false);
      } else {
        M5.Speaker.tone(1600, 60);
        M5.Speaker.tone(2100, 60, -1, false);
      }
    }
  }
  if (now - lastFwdCheck >= 1000) {
    lastFwdCheck = now;
    forwardAlerts();
    autoReport();
  }
  convoyCheck();
  if (int wk = net::takeWatch()) raiseNetAlert(wk);

  if (wantClear) {
    wantClear = false;
    clearDevs();
  }
  // The app asked for everything: one device per pass, so the screen keeps moving.
  static int listAt = -1;
  if (wantList) { wantList = false; listAt = 0; emitStatus(); }
  if (listAt >= 0) {
    while (listAt < MAX_DEVS && !devs[listAt].used) listAt++;
    if (listAt < MAX_DEVS) emitDev(devs[listAt++], "list");
    else { listAt = -1; sendLine("{\"t\":\"end\"}"); }
  }
  if (wantFakeFollow) {
    wantFakeFollow = false;
    // synthesise a body cam that has shadowed you for several minutes
    int i = -1;
    for (int k = 0; k < MAX_DEVS; k++) if (!devs[k].used) { i = k; break; }
    if (i >= 0) {
      Dev& d = devs[i];
      memset(&d, 0, sizeof(d));
      d.used = true; d.id = nextId++;
      d.cat = CAT_AXON; d.method = M_BLE_OUI; d.conf = 4;
      static const uint8_t m[6] = {0x00, 0x25, 0xdf, 0xab, 0xcd, 0xef};
      memcpy(d.mac, m, 6);
      d.rssi = d.peak = -58; d.ch = 0;
      d.first = now - 300000; d.last = now;
      d.minutes = FOLLOW_MINUTES; d.lastMinute = now / 60000;
      d.count = 42;
      strlcpy(d.detail, "Axon body cam", sizeof(d.detail));
      d.persist = isFollowing(d);
      raise(i, true);
      d.lastEmit = now;
      emitDev(d, "persist");
    }
  }
  if (wantFakeConvoy) {
    wantFakeConvoy = false;
    // synthesise three distinct mobile units recurring around you
    static const uint8_t cats[3] = {CAT_TRACKER, CAT_AXON, CAT_GLASSES};
    int made = 0;
    for (int u = 0; u < 3; u++) {
      int i = -1;
      for (int k = 0; k < MAX_DEVS; k++) if (!devs[k].used) { i = k; break; }
      if (i < 0) break;
      Dev& d = devs[i];
      memset(&d, 0, sizeof(d));
      d.used = true; d.id = nextId++;
      d.cat = cats[u]; d.method = M_BLE_MFG; d.conf = 3;
      uint8_t m[6] = {0x02, 0xc0, 0x17, 0x00, 0x00, (uint8_t)(0xa0 + u)};
      memcpy(d.mac, m, 6);
      d.rssi = d.peak = -60 - u * 4; d.ch = 0;
      d.first = now - 240000; d.last = now;
      d.minutes = 3; d.lastMinute = now / 60000;
      d.count = 20;
      made++;
    }
    int n = convoyUnits();
    if (made && n >= CONVOY_MIN) raiseConvoy(n);
  }
  if (wantCanary) { wantCanary = false; setCanary(canaryPending); }
  if (now - lastStatus >= STATUS_EMIT_MS) {
    lastStatus = now;
    emitStatus();
  }
  static uint32_t lastBat = 0;
  if (now - lastBat >= 3000) {
    lastBat = now;
    batLevel = constrain((int)M5.Power.getBatteryLevel(), 0, 100);
    batCharging = M5.Power.isCharging();
  }

  // The backlight always glides: waking, dimming, sleeping, changing brightness.
  static float light = -1;
  static uint32_t lastLight = 0;
  bool dim = !asleep && (int32_t)(now - lastInput) > 20000;   // half-lit while unattended
  float goal = asleep ? 0 : dim ? fmaxf(brightness * 0.35f, 8.0f) : brightness;
  if (light < 0) light = goal;
  if (light != goal && now - lastLight >= 10) {
    light += (goal - light) * (1 - expf(-(float)min((uint32_t)50, now - lastLight) / 70.0f));
    if (fabsf(goal - light) < 1) light = goal;
    M5.Display.setBrightness((uint8_t)light);
    lastLight = now;
  }

  // Full rate while something moves, slower for gentle ambient motion, slower
  // still when nobody has touched the stick for a while.
  static uint32_t lastFrame = 0;
  uint32_t t = millis();
  bool idle = (int32_t)(t - lastInput) > 30000;
  uint32_t interval = uiMoving ? 16 : uiAmbient && !idle ? 40 : 100;
  if (uiMoving && idle && !tracking) interval = 40;       // the radar left running
  if ((holdA || holdB || sheetP > 0) && interval > 33) interval = 33;
  static bool wasMoving = false;
  if ((!asleep || light > 0) && (inputSeen || t - lastFrame >= interval) && frameSent()) {
    inputSeen = false;
    if (wasMoving && t - lastFrame > perf.gapMax) perf.gapMax = t - lastFrame;
    lastFrame = t;
    uint32_t us = micros();
    drawFrame(millis());
    us = micros() - us;
    pushFrame();
    wasMoving = uiMoving;
    perf.frames++; perf.drawUs += us;
    if (us > perf.drawMax) perf.drawMax = us;
  }
  delay(asleep ? 20 : idle ? 4 : 1);
}
