#include "app.h"

#include <algorithm>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace app {

using lgfx::LovyanGFX;
using lgfx::textdatum_t;

// ---------------------------------------------------------------- look

static constexpr uint32_t C_BG = 0x0E1116u, C_PANEL = 0x1A202Au, C_PANEL2 = 0x232B38u, C_LINE = 0x2F3A48u;
static constexpr uint32_t C_TEXT = 0xE6EDF3u, C_DIM = 0x8B98A9u, C_ACCENT = 0x35C2FFu;
static constexpr uint32_t C_GOOD = 0x3DDC84u, C_WARN = 0xFFB020u, C_BAD = 0xFF5A3Cu, C_BLACK = 0x000000u;
static constexpr uint32_t C_BLE = 0xB69CFFu;

static const lgfx::IFont* const F18 = &fonts::DejaVu18;
static const lgfx::IFont* const F24 = &fonts::DejaVu24;
static const lgfx::IFont* const F40 = &fonts::DejaVu40;
static const lgfx::IFont* const F72 = &fonts::DejaVu72;

constexpr int TOP_H = 64;
constexpr int LIST_Y = 136, ROW_H = 60, FOOT_H = 96;
constexpr int MAP_X = 16, MAP_Y = 80, MAP_S = 624;
constexpr int CX = 350, CY = 400, CR = 262;

enum {
  A_TAB = 0,
  A_FILTER = 10,
  A_RADIO = 14,   // + RADIO_WIFI / RADIO_BLE
  A_HIDE = 16,
  A_CLEAR = 20, A_HUNT, A_MAP, A_STOP, A_CAL, A_MUTE, A_CH_DN, A_CH_UP,
  A_N_DN, A_N_UP, A_AREA, A_UNDO, A_CLRPTS, A_EVEN, A_RESETCAL, A_GPS, A_REMOTES, A_FLIP,
  A_FWOPEN, A_FWGO, A_FWALL, A_FWAGAIN, A_FWSTOP, A_FWCLOSE,
  A_ANG_DN = 100,
  A_ANG_UP = 120,
  A_ROW = 1000,
};

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float level(float rssi) { return clamp01((rssi + 95.0f) / 60.0f); }

static uint32_t blend(uint32_t a, uint32_t b, float t) {
  t = clamp01(t);
  uint32_t out = 0;
  for (int s = 16; s >= 0; s -= 8) {
    const float ca = (a >> s) & 0xFF, cb = (b >> s) & 0xFF;
    out |= (uint32_t)(ca + (cb - ca) * t + 0.5f) << s;
  }
  return out;
}

// cold blue -> green -> yellow -> hot red
static uint32_t heatColor(float t) {
  t = clamp01(t);
  if (t < 0.35f) return blend(0x2D6CDFu, 0x3DDC84u, t / 0.35f);
  if (t < 0.65f) return blend(0x3DDC84u, 0xFFD23Cu, (t - 0.35f) / 0.30f);
  return blend(0xFFD23Cu, 0xFF4B2Bu, (t - 0.65f) / 0.35f);
}

static void txt(LovyanGFX& g, const char* s, int x, int y, const lgfx::IFont* f, uint32_t c,
                textdatum_t d = textdatum_t::top_left) {
  g.setFont(f);
  g.setTextColor(c);
  g.setTextDatum(d);
  g.drawString(s, x, y);
}

static void txtf(LovyanGFX& g, int x, int y, const lgfx::IFont* f, uint32_t c, textdatum_t d, const char* fmt, ...)
    __attribute__((format(printf, 7, 8)));
static void txtf(LovyanGFX& g, int x, int y, const lgfx::IFont* f, uint32_t c, textdatum_t d, const char* fmt, ...) {
  char buf[128];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  txt(g, buf, x, y, f, c, d);
}

static void hit(App& a, int x, int y, int w, int h, int id) {
  a.btns.push_back({(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, id});
}

static void button(App& a, LovyanGFX& g, int x, int y, int w, int h, const char* label, int id,
                   bool active = false, uint32_t activeColor = C_ACCENT) {
  g.fillRoundRect(x, y, w, h, 10, active ? activeColor : C_PANEL2);
  if (!active) g.drawRoundRect(x, y, w, h, 10, C_LINE);
  txt(g, label, x + w / 2, y + h / 2, F24, active ? C_BLACK : C_TEXT, textdatum_t::middle_center);
  hit(a, x, y, w, h, id);
}

static void toast(App& a, uint32_t now, const char* msg) {
  snprintf(a.toast, sizeof(a.toast), "%s", msg);
  a.toastUntil = now + 2500;
}

static void macStr(const uint8_t* m, char* out) {
  sprintf(out, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static const char* kindLabel(uint8_t k) {
  return k == WSL_KIND_AP ? "AP" : k == WSL_KIND_STA ? "CLIENT" : k == WSL_KIND_BLE ? "BLE" : "?";
}

static void devName(const Dev& d, char* out, size_t n) {
  const char* type = d.kind == WSL_KIND_BLE ? wsl_ble_tag_name(wsl_ble_info_tag(d.ble)) : nullptr;
  if (d.ssid[0]) snprintf(out, n, "%s", d.ssid);
  else if (d.ssidMask && !type) snprintf(out, n, "...");   // it has a name: a node is about to tell us
  else if (d.kind == WSL_KIND_BLE) snprintf(out, n, "%s", type ? type : "(no name)");
  else if (d.kind == WSL_KIND_AP) snprintf(out, n, "(hidden network)");
  else if (d.kind == WSL_KIND_STA) snprintf(out, n, (d.mac[0] & 0x02) ? "Client (private MAC)" : "Client device");
  else snprintf(out, n, "Unknown device");
}

// Nothing to tell it from the next one by: a WiFi network that hides its
// name, or a Bluetooth device that sends neither a name nor a type we know.
static bool unnamed(const Dev& d) {
  if (d.ssid[0] || d.ssidMask) return false;   // named, or its name is on the way
  if (d.kind == WSL_KIND_BLE) return !wsl_ble_tag_name(wsl_ble_info_tag(d.ble));
  return d.kind == WSL_KIND_AP;
}

// What to expect of a Bluetooth device's address.
static const char* bleAddrText(uint8_t info, bool brief) {
  if (wsl_ble_info_class(info) == WSL_BLE_ADDR_PRIVATE)
    return brief ? "address changes" : "changes its address every few minutes";
  return brief ? "fixed address" : "keeps its address";
}

// ---------------------------------------------------------------- state

App::App() {
  for (auto& h : hist) h = -128;
  devs.reserve(MAX_DEVS);
  order.reserve(MAX_DEVS);
  survey.reserve(MAX_SURVEY);
  surveyN.reserve(MAX_SURVEY);
}

static Dev* findDev(App& a, const uint8_t* mac) {
  for (auto& d : a.devs)
    if (memcmp(d.mac, mac, 6) == 0) return &d;
  return nullptr;
}

// Antenna i of an N-antenna ring points i/N of the way round. N follows the
// highest node number seen and only grows by itself, so a node that drops out
// for a moment does not shift every other antenna.
static void evenAngles(App& a, bool recount) {
  int top = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++)
    if (a.nodes[i].present) top = i + 1;
  if (recount || top > a.ringN) a.ringN = (uint8_t)top;
  if (!a.ringN) return;
  for (int i = 0; i < WSL_MAX_WIRED; i++) a.nodes[i].angle = i < a.ringN ? i * 360.0f / a.ringN : 0;
}

// Scan-list time: stands still while tracking, when nobody refreshes the list.
static uint32_t scanClock(const App& a, uint32_t now) { return now - a.scanHoldMs; }

void nodePresence(App& a, int node, bool present, uint8_t chip, uint32_t now) {
  if (node < 0 || node >= WSL_MAX_NODES) return;
  Node& n = a.nodes[node];
  if (present) {
    n.lastOkMs = now;
    n.chip = chip;
  }
  if (n.present == present) return;
  n.present = present;
  n.filt.reset();
  n.fwKnown = false;   // whoever is there now may run something else
  n.fwVersion = 0;
  if (!present) n.caps = 0;
  if (node < WSL_MAX_WIRED) {
    if (present && !a.anglesCustom) evenAngles(a, false);
  } else if (present && n.mx == 0 && n.my == 0) {
    const int k = node - WSL_MAX_WIRED;   // park new remote nodes near the corners
    n.mx = a.vx0 + a.vspan * (0.12f + 0.76f * (k & 1) + 0.1f * (k >> 2));
    n.my = a.vy0 + a.vspan * (0.12f + 0.76f * ((k >> 1) & 1));
  }
}

void notice(App& a, uint32_t now, const char* msg) { toast(a, now, msg); }

void busStuck(App& a, uint32_t now) {
  for (int i = 0; i < WSL_MAX_WIRED; i++)
    if (a.nodes[i].present) nodePresence(a, i, false, 0, now);
  toast(a, now, "Node bus is stuck: check the SDA and SCL wiring");
}

void mergeDevice(App& a, int node, const WslDevEntry& e, uint32_t now) {
  if (node < 0 || node >= WSL_MAX_WIRED || e.age_s > 60) return;
  const uint8_t kind = e.kind & WSL_KIND_MASK;
  // A node that has not changed radio yet (or cannot) still lists the other kind.
  if ((kind == WSL_KIND_BLE) != (a.radio == RADIO_BLE)) return;
  Dev* d = findDev(a, e.mac);
  if (!d) {
    if ((int)a.devs.size() >= MAX_DEVS) return;
    a.devs.emplace_back();
    d = &a.devs.back();
    memcpy(d->mac, e.mac, 6);
    for (auto& r : d->rssi) r = -128;
    for (auto& s : d->seenMs) s = 0;
  }
  if (kind == WSL_KIND_BLE) {
    d->kind = kind;
    d->ble = wsl_ble_info(wsl_ble_info_class(e.channel),
                          wsl_ble_better_tag(wsl_ble_info_tag(d->ble), wsl_ble_info_tag(e.channel)));
  } else {
    if (kind == WSL_KIND_AP || d->kind == WSL_KIND_UNKNOWN) {
      if (kind != WSL_KIND_UNKNOWN) d->kind = kind;
    }
    if (e.channel && (kind == WSL_KIND_AP || !d->channel || e.rssi >= d->best - 3)) d->channel = e.channel;
  }
  if (e.kind & WSL_KIND_HAS_SSID) d->ssidMask |= 1 << node;
  d->rssi[node] = e.rssi;
  const uint32_t age = e.age_s * 1000u, sn = scanClock(a, now);
  d->seenMs[node] = sn > age ? sn - age : 1;
  if (e.rssi > d->best) d->best = e.rssi;
}

void setSsid(App& a, const uint8_t* mac, const char* ssid, int len) {
  Dev* d = findDev(a, mac);
  if (!d) return;
  d->ssidMask = 0;   // asked; do not ask again
  if (len <= 0 || len > 32) return;
  int o = 0;
  for (int i = 0; i < len; i++) d->ssid[o++] = (ssid[i] >= 32 && ssid[i] < 127) ? ssid[i] : '?';
  d->ssid[o] = 0;
  if (a.hasTarget && memcmp(a.target, mac, 6) == 0) snprintf(a.targetName, sizeof(a.targetName), "%s", d->ssid);
}

static uint32_t heardMs(const App& a);

void feedTrack(App& a, int node, uint32_t count, int32_t sum, uint32_t now) {
  if (node < 0 || node >= WSL_MAX_NODES) return;
  // Bluetooth: each advertisement moves the reading 40 % of the way at most,
  // so a slow advertiser's level is an average of its last few.
  a.nodes[node].filt.update(count, sum, now, 600.0f, a.targetKind == WSL_KIND_BLE ? 0.4f : 1.0f, heardMs(a));
}

// How long after its last frame a target still counts as heard. A Bluetooth
// device advertises far less often than an access point sends beacons: a
// tracker away from its owner, once every two seconds.
static uint32_t heardMs(const App& a) { return a.hasTarget && a.targetKind == WSL_KIND_BLE ? 7000 : 3000; }
static bool heard(const App& a, const Node& n, uint32_t now) { return n.filt.live(now, heardMs(a)); }

static void resetTrackState(App& a) {
  for (auto& n : a.nodes) n.filt.reset();
  for (auto& h : a.hist) h = -128;
  a.bvx = a.bvy = 0;
  a.bearing = wsl::Bearing();
  a.headLive = false;
  a.calRunning = false;
}

// ---------------------------------------------------------------- GPS + map readings

bool gpsMode(const App& a) { return a.useGps && a.gps.present; }

static void clearSurvey(App& a) {
  a.survey.clear();
  a.surveyN.clear();
  a.binRadius = 1.5f;
  a.spanBoost = 0;
  a.mapRes = wsl::MapResult();
  a.mapFlat = a.mapFar = false;
  a.heatValid = false;
  a.lastMapMs = 0;
}

void gpsStatus(App& a, bool present, const char* port) {
  a.gps.present = present;
  snprintf(a.gps.port, sizeof(a.gps.port), "%s", port ? port : "");
  if (!present) {
    a.gps.fix = false;
    a.posValid = false;
    a.headingValid = false;
  }
}

void gpsUpdate(App& a, const wsl::GpsFix& f, uint32_t now) {
  a.gps.timeValid = f.timeValid;
  a.gps.dateValid = f.dateValid;
  a.gps.year = f.year;
  a.gps.month = f.month;
  a.gps.day = f.day;
  a.gps.hour = f.hour;
  a.gps.minute = f.minute;
  a.gps.second = f.second;
  a.gps.quality = f.quality;
  a.gps.sats = f.sats;
  a.gps.hdop = f.hdop;
  if (!f.valid) {
    a.gps.fix = false;
    return;
  }
  a.gps.lat = f.lat;
  a.gps.lon = f.lon;
  a.gps.lastFixMs = now;
  a.gps.fix = true;

  // Local metres are measured from an origin. Keep the remembered one while we
  // are still at the same site, so remote nodes stay where they were put.
  float x = 0, y = 0;
  if (a.originSet) wsl::geoToLocal(f.lat, f.lon, a.lat0, a.lon0, x, y);
  if (!a.originSet || fabsf(x) > 2000 || fabsf(y) > 2000) {
    if (a.surveyGps) clearSurvey(a);
    a.lat0 = f.lat;
    a.lon0 = f.lon;
    a.originSet = true;
    a.prefsDirty = true;
    x = y = 0;
  }
  a.posX = x;
  a.posY = y;
  a.posValid = true;
  if (f.courseValid && f.speed >= 0.5f) {   // walking: direction of travel is meaningful
    a.heading = f.course;
    a.headingValid = true;
    a.headingMs = now;
  }
}

// When the reading list is full, average neighbours together over a wider radius.
static void coarsenSurvey(App& a) {
  a.binRadius *= 1.5f;
  const float r2 = a.binRadius * a.binRadius;
  for (size_t i = 0; i < a.survey.size(); i++) {
    for (size_t j = i + 1; j < a.survey.size();) {
      wsl::MapPoint &p = a.survey[i], &q = a.survey[j];
      const float dx = p.x - q.x, dy = p.y - q.y;
      if (dx * dx + dy * dy >= r2) {
        j++;
        continue;
      }
      const float np = a.surveyN[i], nq = a.surveyN[j], w = nq / (np + nq);
      p.x += (q.x - p.x) * w;
      p.y += (q.y - p.y) * w;
      p.rssi += (q.rssi - p.rssi) * w;
      a.surveyN[i] = (uint16_t)std::min(1000.0f, np + nq);
      a.survey.erase(a.survey.begin() + j);
      a.surveyN.erase(a.surveyN.begin() + j);
    }
  }
}

// GPS mode: fold the current signal strength into the reading for this spot.
static void recordGpsReading(App& a) {
  int best = -1;
  float bestD = a.binRadius * a.binRadius;
  for (size_t i = 0; i < a.survey.size(); i++) {
    const float dx = a.survey[i].x - a.posX, dy = a.survey[i].y - a.posY, d = dx * dx + dy * dy;
    if (d < bestD) {
      bestD = d;
      best = (int)i;
    }
  }
  if (best >= 0) {
    wsl::MapPoint& p = a.survey[best];
    uint16_t& n = a.surveyN[best];
    if (n < 100) n++;
    const float w = 1.0f / n;
    p.x += (a.posX - p.x) * w;
    p.y += (a.posY - p.y) * w;
    p.rssi += (a.headRssi - p.rssi) * w;
    return;
  }
  if ((int)a.survey.size() >= MAX_SURVEY) coarsenSurvey(a);
  if ((int)a.survey.size() >= MAX_SURVEY) return;
  a.survey.push_back({a.posX, a.posY, a.headRssi});
  a.surveyN.push_back(1);
}

// Decide which square of the world the map shows (and the solver searches).
static void updateView(App& a) {
  if (!a.surveyGps) {   // tap mode: a fixed area, the user's own frame
    a.vx0 = a.vy0 = 0;
    a.vspan = a.mapSize;
    a.vnorth = false;
    return;
  }
  float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
  auto add = [&](float x, float y) {
    x0 = std::min(x0, x); x1 = std::max(x1, x);
    y0 = std::min(y0, y); y1 = std::max(y1, y);
  };
  for (auto& p : a.survey) add(p.x, p.y);
  if (a.posValid) add(a.posX, a.posY);
  for (int i = WSL_MAX_WIRED; i < WSL_MAX_NODES; i++)
    if (a.nodes[i].present) add(a.nodes[i].mx, a.nodes[i].my);
  if (x0 > x1) x0 = x1 = y0 = y1 = 0;
  // Twice the walked extent, because the source is often outside the walk.
  float want = (std::max(x1 - x0, y1 - y0) * 2.0f + 10.0f) * powf(1.5f, (float)a.spanBoost);
  static const float NICE[] = {10, 20, 30, 50, 75, 100, 150, 200, 300, 500, 750, 1000, 1500, 2000, 3000, 5000};
  float span = NICE[15];
  for (float v : NICE)
    if (v >= want) { span = v; break; }
  const float snap = span / 20.0f;   // move the view in steps so it does not creep
  const float cx = roundf((x0 + x1) * 0.5f / snap) * snap, cy = roundf((y0 + y1) * 0.5f / snap) * snap;
  a.vx0 = cx - span * 0.5f;
  a.vy0 = cy - span * 0.5f;
  a.vspan = span;
  a.vnorth = true;
}

static void solveMapNow(App& a, uint32_t now) {
  updateView(a);
  wsl::MapPoint pts[64];
  int n = 0;
  for (size_t i = 0; i < a.survey.size() && n < 64; i++)
    if (!a.surveyGps || a.surveyN[i] >= 3) pts[n++] = a.survey[i];   // skip spots we only brushed past
  for (int i = WSL_MAX_WIRED; i < WSL_MAX_NODES && n < 64; i++) {
    const Node& nd = a.nodes[i];
    if (nd.present && heard(a, nd, now)) pts[n++] = {nd.mx, nd.my, nd.filt.value + nd.cal};
  }
  a.mapRes = wsl::solveMap(pts, n, a.vx0, a.vy0, a.vspan, a.nExp, MAP_GRID, a.heat);
  a.heatValid = a.mapRes.valid;
  // The solver always names a best spot. Whether to believe it is another matter.
  a.mapFlat = a.mapRes.valid && !wsl::mapLocated(a.mapRes);
  a.mapFar = false;
  if (!a.surveyGps || !a.mapRes.valid) return;
  if (a.mapFlat) {   // nothing to chase: keep the view on the walk
    if (a.spanBoost > 0) a.spanBoost--;
    return;
  }
  // Much further off than the walk is long: the direction is worth having, the
  // distance is not (it rests on a fraction of a dB between one end and the other).
  float bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
  for (int i = 0; i < n; i++) {
    bx0 = std::min(bx0, pts[i].x); bx1 = std::max(bx1, pts[i].x);
    by0 = std::min(by0, pts[i].y); by1 = std::max(by1, pts[i].y);
  }
  const float walked = std::max(std::max(bx1 - bx0, by1 - by0), 5.0f);
  const float fx = a.mapRes.x - (bx0 + bx1) * 0.5f, fy = a.mapRes.y - (by0 + by1) * 0.5f;
  a.mapFar = fx * fx + fy * fy > 9.0f * walked * walked;
  // Estimate pinned to the edge: the source is probably further out, so widen
  // the search next time. Comfortably central again: narrow it back.
  const float u = (a.mapRes.x - a.vx0) / a.vspan, v = (a.mapRes.y - a.vy0) / a.vspan;
  const float edge = std::min(std::min(u, 1 - u), std::min(v, 1 - v));
  if (edge < 0.05f && a.spanBoost < 6 && !a.mapFar) a.spanBoost++;
  else if (edge > 0.3f && a.spanBoost > 0) a.spanBoost--;
}

// The map has a spot for the source that is worth showing as one.
static bool mapKnows(const App& a) { return a.mapRes.valid && !a.mapFlat && !a.mapFar; }

void setTarget(App& a, const Dev& d) {
  a.hasTarget = true;
  memcpy(a.target, d.mac, 6);
  a.targetCh = d.kind == WSL_KIND_BLE ? 0 : d.channel >= 1 && d.channel <= 13 ? d.channel : 1;
  a.targetKind = d.kind;
  a.targetBle = d.ble;
  devName(d, a.targetName, sizeof(a.targetName));
  clearSurvey(a);
  resetTrackState(a);
}

// (Not while the nodes are being given new firmware: they are busy with that.)
bool tracking(const App& a) { return a.hasTarget && a.screen != SCR_SCAN && a.fw.dialog != FWD_RUNNING; }

void desiredMode(const App& a, bool relay, WslModeArgs& out) {
  memset(&out, 0, sizeof(out));
  out.mode = tracking(a) ? WSL_MODE_TRACK : WSL_MODE_SCAN;
  out.channel = a.targetCh;
  memcpy(out.mac, a.target, 6);
  // Remote nodes are WiFi only: they need that radio to hear their orders.
  if (a.radio == RADIO_BLE) out.flags = WSL_FLAG_BLE;
  else out.flags = relay && a.remotes ? WSL_FLAG_RELAY : 0;
  out.hop_10ms = 25;
}

void setRadio(App& a, uint8_t radio, uint32_t now) {
  if (radio == a.radio) return;
  int wired = 0, able = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    wired += a.nodes[i].present;
    able += a.nodes[i].present && nodeCanBle(a.nodes[i]);
  }
  if (radio == RADIO_BLE && wired && !able) {
    toast(a, now, "Bluetooth needs newer firmware on the sensor nodes");
    return;
  }
  a.radio = radio;
  a.devs.clear();
  a.order.clear();
  a.hasSel = false;
  a.scrollY = 0;
  a.filter = 0;
  a.hasTarget = false;
  resetTrackState(a);
  if (radio == RADIO_BLE && able < wired) {
    char msg[80];
    snprintf(msg, sizeof(msg), "Only %d of %d nodes have firmware that knows Bluetooth", able, wired);
    toast(a, now, msg);
  } else {
    toast(a, now, radio == RADIO_BLE ? "Switching the nodes to Bluetooth..." : "Switching the nodes to WiFi...");
  }
}

int beepIntervalMs(const App& a, int* freqOut) {
  if (a.screen != SCR_HUNT || a.mute || !a.hasTarget || !a.headLive) return 0;
  const float l = level(a.headRssi);
  if (freqOut) *freqOut = 700 + (int)(1500 * l);
  return 900 - (int)(800 * l);
}

static void sortDevices(App& a, uint32_t wallNow) {
  const uint32_t now = scanClock(a, wallNow);
  // Forget devices nobody has heard for a while (but never the ones in use).
  for (size_t i = 0; i < a.devs.size();) {
    Dev& d = a.devs[i];
    d.best = -128;
    d.lastMs = 0;
    for (int n = 0; n < WSL_MAX_WIRED; n++) {
      if (!d.seenMs[n]) continue;
      if (d.seenMs[n] > d.lastMs) d.lastMs = d.seenMs[n];
      if (now - d.seenMs[n] < 20000 && d.rssi[n] > d.best) d.best = d.rssi[n];
    }
    if (d.best == -128) d.sortRssi = -128;
    else if (d.sortRssi == -128 || abs(d.best - d.sortRssi) >= 3) d.sortRssi = d.best;
    const bool keep = (a.hasSel && !memcmp(a.selMac, d.mac, 6)) || (a.hasTarget && !memcmp(a.target, d.mac, 6));
    if (!keep && now - d.lastMs > 90000) {
      d = a.devs.back();
      a.devs.pop_back();
    } else {
      i++;
    }
  }
  a.order.clear();
  for (size_t i = 0; i < a.devs.size(); i++) {
    const Dev& d = a.devs[i];
    if (a.radio == RADIO_BLE) {
      if (a.filter == 1 && !wsl_ble_is_tracker(wsl_ble_info_tag(d.ble))) continue;
    } else {
      if (a.filter == 1 && d.kind != WSL_KIND_AP) continue;
      if (a.filter == 2 && d.kind == WSL_KIND_AP) continue;
    }
    // (The selected device and the target stay, so they cannot vanish from under a finger.)
    const bool pinned = (a.hasSel && !memcmp(a.selMac, d.mac, 6)) || (a.hasTarget && !memcmp(a.target, d.mac, 6));
    if (a.hideUnnamed && !pinned && unnamed(d)) continue;
    a.order.push_back((uint16_t)i);
  }
  std::sort(a.order.begin(), a.order.end(), [&](uint16_t x, uint16_t y) {
    const Dev &dx = a.devs[x], &dy = a.devs[y];
    if (dx.sortRssi != dy.sortRssi) return dx.sortRssi > dy.sortRssi;
    return memcmp(dx.mac, dy.mac, 6) < 0;
  });
}

static void finishCal(App& a, uint32_t now) {
  a.calRunning = false;
  float mean[WSL_MAX_WIRED], off[WSL_MAX_WIRED];
  bool valid[WSL_MAX_WIRED];
  int used = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    valid[i] = a.nodes[i].present && a.calTicks && a.calN[i] >= a.calTicks / 2;
    mean[i] = valid[i] ? a.calSum[i] / a.calN[i] : 0;
    used += valid[i];
  }
  if (used < 2) {
    toast(a, now, "Calibration failed: not enough signal");
    return;
  }
  wsl::spinCalOffsets(mean, valid, WSL_MAX_WIRED, off);
  for (int i = 0; i < WSL_MAX_WIRED; i++)
    if (valid[i]) a.nodes[i].cal = off[i];
  a.prefsDirty = true;
  toast(a, now, "Calibration saved");
}

static void fwOffer(App& a, uint32_t now);

void tick(App& a, uint32_t now) {
  if (now - a.lastTickMs < 100) return;
  if (a.lastTickMs && tracking(a)) a.scanHoldMs += now - a.lastTickMs;
  a.lastTickMs = now;
  fwOffer(a, now);

  for (int i = WSL_MAX_WIRED; i < WSL_MAX_NODES; i++)
    if (a.nodes[i].present && now - a.nodes[i].lastOkMs > 4000) nodePresence(a, i, false, 0, now);

  // Not under a finger, nor just after one: rows must not move as they are tapped.
  if (!a.tDown && (!a.lastTouchMs || now - a.lastTouchMs >= 2000) && now - a.lastSortMs >= 1500) {
    a.lastSortMs = now;
    sortDevices(a, now);
  }
  if (a.gps.fix && (int32_t)(now - a.gps.lastFixMs) > 3000) a.gps.fix = false;
  if (a.headingValid && (int32_t)(now - a.headingMs) > 3000) a.headingValid = false;
  if (!a.hasTarget) return;

  // Handheld head: strongest calibrated antenna + bearing.
  float ang[WSL_MAX_WIRED], rssi[WSL_MAX_WIRED], brssi[WSL_MAX_WIRED];
  bool valid[WSL_MAX_WIRED], bvalid[WSL_MAX_WIRED];
  a.headLive = false;
  a.headRssi = -127;
  float weakest = 1e9f;
  int live = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    const Node& n = a.nodes[i];
    valid[i] = bvalid[i] = n.present && heard(a, n, now);
    ang[i] = n.angle;
    rssi[i] = brssi[i] = n.filt.value + n.cal;
    if (!valid[i]) continue;
    live++;
    if (rssi[i] < weakest) weakest = rssi[i];
    if (rssi[i] > a.headRssi) {
      a.headRssi = rssi[i];
      a.headLive = true;
    }
  }
  // An antenna that is listening and hears nothing still tells us something:
  // the target is weaker there than wherever it is heard. Without this a faint
  // target heard by a single antenna would give no direction at all.
  if (live) {
    const float floorDb = fminf(weakest - 3.0f, a.headRssi - 12.0f);
    for (int i = 0; i < WSL_MAX_WIRED; i++) {
      const Node& n = a.nodes[i];
      if (valid[i] || !n.present || !n.filt.listening(now)) continue;
      bvalid[i] = true;
      brssi[i] = floorDb;
    }
  }
  a.bearing = wsl::estimateBearing(ang, brssi, bvalid, WSL_MAX_WIRED);
  if (live < 2) a.bearing.confidence = fminf(a.bearing.confidence, 0.5f);   // one antenna's word only
  if (a.bearing.valid) {
    const float r = wsl::deg2rad(a.bearing.deg);
    a.bvx += (a.bearing.confidence * sinf(r) - a.bvx) * 0.25f;
    a.bvy += (a.bearing.confidence * cosf(r) - a.bvy) * 0.25f;
  } else {
    a.bvx *= 0.9f;
    a.bvy *= 0.9f;
  }

  if (now - a.lastHistMs >= 250) {
    a.lastHistMs = now;
    a.hist[a.histPos] = a.headLive ? (int8_t)lroundf(fmaxf(a.headRssi, -127.0f)) : -128;
    a.histPos = (a.histPos + 1) % HIST_N;
  }

  if (a.calRunning) {
    a.calTicks++;
    for (int i = 0; i < WSL_MAX_WIRED; i++) {
      if (!valid[i]) continue;
      a.calSum[i] += a.nodes[i].filt.value;
      a.calN[i]++;
    }
    if (now - a.calStartMs >= CAL_MS) finishCal(a, now);
  }

  // Map readings. Tapped and GPS readings live in different coordinate
  // frames, so changing the position source starts a fresh set.
  const bool gm = gpsMode(a);
  if (!a.survey.empty() && a.surveyGps != gm) {
    clearSurvey(a);
    toast(a, now, "Position source changed - readings cleared");
  }
  if (a.survey.empty()) a.surveyGps = gm;
  // A position that is itself several metres out would only smear the map.
  // (Receivers that do not report HDOP show 99 and are taken on trust.)
  const bool sharp = a.gps.hdop <= 3.0f || a.gps.hdop >= 50.0f;
  if (gm && tracking(a) && a.gps.fix && a.posValid && a.headLive && sharp) recordGpsReading(a);

  const uint32_t every = a.survey.size() > 24 ? 1000 : 500;
  if (a.screen == SCR_MAP && now - a.lastMapMs >= every) {
    a.lastMapMs = now;
    solveMapNow(a, now);
  }
}

// ---------------------------------------------------------------- SD card log

void sdStatus(App& a, const SdCard& s, uint32_t now) {
  const SdCard was = a.sd;
  a.sd = s;
  char msg[80];
  if (s.state == SD_LOGGING && (was.state != SD_LOGGING || was.fileNo != s.fileNo)) {
    snprintf(msg, sizeof(msg), "Logging to SD card: hunt%04u.csv", s.fileNo);
    toast(a, now, msg);
  } else if (s.state == SD_FULL && was.state != SD_FULL) {
    toast(a, now, "SD card is full or locked: nothing is being logged");
  } else if (was.state == SD_LOGGING && s.state < SD_READY) {
    toast(a, now, "SD card gone: logging stopped");
  }
}

void logContext(const App& a, char* out, size_t n) {
  char mac[18];
  macStr(a.target, mac);
  int o = snprintf(out, n, "# target=%s name=\"%s\" kind=%s channel=%u path_n=%.1f antennas(deg/cal_db):", mac,
                   a.targetName, kindLabel(a.targetKind), a.targetCh, a.nExp);
  for (int i = 0; i < WSL_MAX_WIRED && o > 0 && (size_t)o < n; i++) {
    const Node& nd = a.nodes[i];
    if (nd.present) o += snprintf(out + o, n - o, " a%d=%d/%+.1f", i, (int)lroundf(nd.angle), nd.cal);
  }
  if (o > 0 && (size_t)o < n - 1) snprintf(out + o, n - o, "\n");
  else if (n >= 2) out[n - 2] = '\n', out[n - 1] = 0;
}

void logRow(const App& a, uint32_t now, wsl::LogRow& r) {
  r = wsl::LogRow();
  r.ms = now;
  r.timeValid = a.gps.present && a.gps.timeValid;
  r.dateValid = r.timeValid && a.gps.dateValid;
  r.year = a.gps.year;
  r.month = a.gps.month;
  r.day = a.gps.day;
  r.hour = a.gps.hour;
  r.minute = a.gps.minute;
  r.second = a.gps.second;
  r.fix = a.gps.present && a.gps.fix;
  r.lat = a.gps.lat;
  r.lon = a.gps.lon;
  r.quality = a.gps.quality;
  r.sats = a.gps.sats;
  r.hdop = a.gps.hdop;
  r.courseValid = a.headingValid;
  r.course = a.heading;

  r.live = a.headLive;
  r.rssi = a.headRssi;
  const float conf = sqrtf(a.bvx * a.bvx + a.bvy * a.bvy);
  r.bearingValid = conf > 0.02f;
  r.bearing = wsl::wrap360(wsl::rad2deg(atan2f(a.bvx, a.bvy)));
  r.conf = conf;
  r.rawValid = a.bearing.valid;
  r.rawBearing = a.bearing.deg;
  r.rawConf = a.bearing.confidence;
  for (int i = 0; i < WSL_MAX_WIRED && i < wsl::LOG_ANTENNAS; i++) {
    const Node& nd = a.nodes[i];
    r.antValid[i] = nd.present && heard(a, nd, now);
    r.ant[i] = nd.filt.value + nd.cal;
  }

  r.posValid = a.surveyGps && a.posValid && a.gps.fix;
  r.posX = a.posX;
  r.posY = a.posY;
  r.estValid = mapKnows(a);
  r.estX = a.mapRes.x;
  r.estY = a.mapRes.y;
  r.estGeo = a.surveyGps && a.originSet;
  if (r.estValid && r.estGeo) wsl::localToGeo(a.mapRes.x, a.mapRes.y, a.lat0, a.lon0, r.estLat, r.estLon);
  r.readings = (int)a.survey.size();
}

// ---------------------------------------------------------------- new firmware for the nodes
//
// The hardware layer reads the node firmware files on the SD card and says what
// it found (fwCard); the nodes say what they run (nodeFirmware). When a node
// runs something older than the card holds, the update is offered - once for
// each time a card is read - and "Update nodes" on the Nodes tab brings the
// same dialog up at any time. The sending itself is wsl::FwSender's work.

// Of two files that cannot be used, the one more worth mentioning.
static int fwBadRank(uint8_t why) {
  switch (why) {
    case wsl::FW_FILE_DAMAGED:
    case wsl::FW_FILE_MIXED_UP: return 4;
    case wsl::FW_FILE_TOO_NEW:
    case wsl::FW_FILE_TOO_OLD:
    case wsl::FW_FILE_NO_TAG: return 3;
    case wsl::FW_FILE_REMOTE: return 2;
    case wsl::FW_FILE_OTHER_CHIP: return 1;
    default: return 0;
  }
}

bool fwCardAdd(FwCard& c, const char* name, const wsl::FwFileInfo& info, const uint8_t* program) {
  if (!info.ok()) {
    if (!c.badName[0] || fwBadRank(info.why) > fwBadRank(c.why)) {
      c.why = info.why;
      snprintf(c.badName, sizeof(c.badName), "%s", name);
    }
    return false;
  }
  FwFile& f = c.chip[info.chip & 3];
  if (f.data && f.version >= info.version) return false;   // the one listed is as new
  f.data = program;
  f.size = info.size;
  f.crc32 = info.crc32;
  f.version = info.version;
  snprintf(f.name, sizeof(f.name), "%s", name);
  return true;
}

// Not to be called while fwBusy: the sender is reading from the files listed.
void fwCard(App& a, const FwCard& c) {
  a.fw.card = c;
  a.fw.cardGen++;
}

uint8_t nodeFirmware(App& a, int node, const WslFwResp& r) {
  if (node < 0 || node >= WSL_MAX_WIRED) return 0;
  // Still waiting for the rest of an update that nobody is sending any more
  // (it was stopped while the node could not hear, say): back to work.
  if (r.state == WSL_FW_RECEIVING || r.state == WSL_FW_FAILED) return WSL_CMD_FW_ABORT;
  if (r.state != WSL_FW_IDLE) return 0;                   // finishing one: ask again in a moment
  if (r.flags & WSL_FWF_TRIAL) return WSL_CMD_FW_KEEP;    // new firmware, and we hear it: it may stay
  a.nodes[node].fwKnown = true;
  a.nodes[node].fwVersion = r.version;
  return 0;
}

bool fwBusy(const App& a) { return a.fw.dialog == FWD_RUNNING; }

static const FwFile& fwFileFor(const App& a, int node) { return a.fw.card.chip[a.nodes[node].chip & 3]; }

// What the card means for one node, as things stand.
static uint8_t fwPlan(const App& a, int i) {
  const Node& n = a.nodes[i];
  if (!n.present) return FWN_ABSENT;
  if (!(n.caps & WSL_FLAG_CAN_UPDATE)) return FWN_OLD;
  const FwFile& f = fwFileFor(a, i);
  if (!f.data) return FWN_NO_FILE;
  return n.fwKnown && f.version > n.fwVersion ? FWN_DUE : FWN_SAME;
}

static void fwOpen(App& a, uint32_t now) {
  a.fw.dialog = FWD_OFFER;
  a.fw.openedMs = now;
  a.fw.offeredGen = a.fw.cardGen;
}

// Offers the update by itself: when the card holds something newer than a node
// runs, every node has been heard on the matter, and nobody is in the middle
// of something.
static void fwOffer(App& a, uint32_t now) {
  const Fw& f = a.fw;
  if (f.dialog != FWD_NONE || f.offeredGen == f.cardGen) return;
  if (a.tDown || (a.lastTouchMs && now - a.lastTouchMs < 1500) || a.calRunning || tracking(a)) return;
  int due = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    const Node& n = a.nodes[i];
    if (!n.present || !(n.caps & WSL_FLAG_CAN_UPDATE)) continue;
    if (!n.fwKnown) return;
    due += fwPlan(a, i) == FWN_DUE;
  }
  if (due) fwOpen(a, now);
}

enum { FW_GO_DUE, FW_GO_ALL, FW_GO_AGAIN };   // the older ones / all that can take it / those that failed last time

static void fwStart(App& a, int what, uint32_t now) {
  Fw& f = a.fw;
  int n = 0;
  f.totalBytes = f.doneBytes = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    const uint8_t plan = fwPlan(a, i), was = f.state[i];
    const bool can = plan == FWN_DUE || plan == FWN_SAME;
    bool go = plan == FWN_DUE || (what == FW_GO_ALL && plan == FWN_SAME);
    if (what == FW_GO_AGAIN) {
      if (was == FWN_OK) continue;   // done, and stays on screen as such
      go = can && (was == FWN_FAILED || was == FWN_NOT_SENT);
    }
    f.state[i] = go ? (uint8_t)FWN_DUE : plan;
    f.why[i] = f.nodeErr[i] = 0;
    // (A node that has just been tried has not been asked again yet: it runs what it ran.)
    f.from[i] = a.nodes[i].fwKnown ? a.nodes[i].fwVersion : what == FW_GO_AGAIN ? f.from[i] : (uint16_t)0;
    f.to[i] = can ? fwFileFor(a, i).version : 0;
    if (go) {
      f.totalBytes += fwFileFor(a, i).size;
      n++;
    }
  }
  if (!n) return;
  f.cur = -1;
  f.stopping = false;
  f.startMs = now;
  f.endMs = 0;
  f.offeredGen = f.cardGen;
  f.dialog = FWD_RUNNING;   // from here on fwStep does the work
  resetTrackState(a);
}

void fwStep(App& a, wsl::FwBus& bus, uint32_t now) {
  Fw& f = a.fw;
  if (f.dialog != FWD_RUNNING) return;
  if (f.cur >= 0) {
    if (f.stopping) f.tx.stop(bus);   // (leaves a node alone that has it all and is finishing)
    f.tx.step(bus, now);
    if (f.tx.running()) return;
    f.state[f.cur] = f.tx.ok() ? FWN_OK : FWN_FAILED;
    f.why[f.cur] = f.tx.why;
    f.nodeErr[f.cur] = f.tx.nodeError;
    f.doneBytes += f.tx.size;
    a.nodes[f.cur].fwKnown = false;   // whatever it runs now, it is asked again
    f.cur = -1;
  }
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    if (f.state[i] != FWN_DUE) continue;
    if (f.stopping) {
      f.state[i] = FWN_NOT_SENT;
      continue;
    }
    const FwFile& file = fwFileFor(a, i);
    f.state[i] = FWN_NOW;
    f.cur = (int8_t)i;
    f.tx.start((uint8_t)i, file.data, file.size, file.crc32, a.nodes[i].chip, now);
    return;
  }
  bus.speed(wsl::FwSender::NORMAL_HZ);   // all done: the bus goes back to normal
  f.dialog = FWD_RESULT;
  f.openedMs = now;
  f.endMs = now;
  resetTrackState(a);
}

// ---------------------------------------------------------------- drawing

static const char* const TAB_NAMES[4] = {"Scan", "Hunt", "Map", "Nodes"};
static const char* const CHIP_NAME[4] = {"ESP32", "XIAO C3", "XIAO S3", "XIAO C6"};

static void drawTopBar(App& a, LovyanGFX& g, uint32_t now) {
  g.fillRect(0, 0, SCREEN_W, TOP_H, C_PANEL);
  for (int i = 0; i < 4; i++) {
    const int x = 8 + i * 168;
    const bool on = a.screen == i;
    if (on) g.fillRoundRect(x, 8, 160, TOP_H - 16, 10, C_ACCENT);
    txt(g, TAB_NAMES[i], x + 80, TOP_H / 2, F24, on ? C_BLACK : C_TEXT, textdatum_t::middle_center);
    hit(a, x, 0, 160, TOP_H, A_TAB + i);
  }
  int wired = 0, remote = 0;
  for (int i = 0; i < WSL_MAX_NODES; i++)
    if (a.nodes[i].present) (i < WSL_MAX_WIRED ? wired : remote)++;
  char buf[96];
  if (fwBusy(a)) snprintf(buf, sizeof(buf), "Updating the nodes");
  else if (a.radio == RADIO_BLE) snprintf(buf, sizeof(buf), tracking(a) ? "Tracking Bluetooth LE" : "Scanning Bluetooth LE");
  else if (tracking(a)) snprintf(buf, sizeof(buf), "Tracking on ch %u", a.targetCh);
  else snprintf(buf, sizeof(buf), "Scanning ch 1-13");
  txt(g, buf, SCREEN_W - 16, 20, F18, tracking(a) ? C_GOOD : C_DIM, textdatum_t::middle_right);
  if (a.batt.known) {
    const int x = SCREEN_W - 16 - g.textWidth(buf) - 28;
    const uint32_t c = a.batt.charging ? C_GOOD : a.batt.percent <= 15 ? C_BAD : a.batt.percent <= 30 ? C_WARN : C_TEXT;
    txtf(g, x, 20, F18, c, textdatum_t::middle_right, a.batt.charging ? "Battery %u%%, charging" : "Battery %u%%",
         a.batt.percent);
  }
  if (remote) snprintf(buf, sizeof(buf), "%d wired + %d remote nodes", wired, remote);
  else snprintf(buf, sizeof(buf), "%d node%s", wired, wired == 1 ? "" : "s");
  txt(g, buf, SCREEN_W - 16, 44, F18, wired ? C_TEXT : C_BAD, textdatum_t::middle_right);
  if (a.gps.present) {
    const int x = SCREEN_W - 16 - g.textWidth(buf) - 28;
    if (a.gps.fix)
      txtf(g, x, 44, F18, a.gps.quality == 4 ? C_GOOD : C_TEXT, textdatum_t::middle_right, "GPS %s, %u sat",
           wsl::gpsQualityName(a.gps.quality), a.gps.sats);
    else
      txt(g, "GPS no fix", x, 44, F18, C_WARN, textdatum_t::middle_right);
  }
  (void)now;
}

static void drawNoNodes(LovyanGFX& g, int y) {
  txt(g, "No sensor nodes found", SCREEN_W / 2, y, F40, C_WARN, textdatum_t::middle_center);
  txt(g, "Connect the XIAO nodes to the Tab5's Port A (Grove): SDA, SCL, 5V, GND.", SCREEN_W / 2, y + 60,
      F24, C_DIM, textdatum_t::middle_center);
  txt(g, "Each node needs its own id 0-7 (I2C address 0x30 + id).", SCREEN_W / 2, y + 100, F24, C_DIM,
      textdatum_t::middle_center);
}

static bool anyWired(const App& a) {
  for (int i = 0; i < WSL_MAX_WIRED; i++)
    if (a.nodes[i].present) return true;
  return false;
}

static void drawScan(App& a, LovyanGFX& g, uint32_t now) {
  const int listBottom = SCREEN_H - (a.hasSel ? FOOT_H : 0);
  const int rows = (int)a.order.size();
  const int maxScroll = std::max(0, rows * ROW_H - (listBottom - LIST_Y));
  a.scrollY = std::min(std::max(a.scrollY, 0), maxScroll);

  if (!rows) {
    if (!anyWired(a)) {
      drawNoNodes(g, 330);
    } else if (!a.devs.empty()) {   // heard, but filtered out
      txt(g, "Nothing to show", SCREEN_W / 2, 340, F40, C_DIM, textdatum_t::middle_center);
      txtf(g, SCREEN_W / 2, 400, F24, C_DIM, textdatum_t::middle_center, "%d device%s left out by the filters above",
           (int)a.devs.size(), a.devs.size() == 1 ? " is" : "s are");
    } else {
      txt(g, a.radio == RADIO_BLE ? "Listening for Bluetooth..." : "Listening...", SCREEN_W / 2, 360, F40, C_DIM,
          textdatum_t::middle_center);
    }
  }

  a.rowMacs.clear();
  g.setClipRect(0, LIST_Y, SCREEN_W, listBottom - LIST_Y);
  for (int i = 0; i < rows; i++) {
    const int y = LIST_Y + i * ROW_H - a.scrollY;
    if (y + ROW_H <= LIST_Y || y >= listBottom) continue;
    const Dev& d = a.devs[a.order[i]];
    const bool sel = a.hasSel && !memcmp(a.selMac, d.mac, 6);
    const bool stale = d.best == -128;
    if (sel) g.fillRect(0, y, SCREEN_W, ROW_H - 2, 0x17384Au);
    else if (i & 1) g.fillRect(0, y, SCREEN_W, ROW_H - 2, 0x12161Du);
    const int my = y + ROW_H / 2 - 1;

    const bool ble = d.kind == WSL_KIND_BLE;
    const uint32_t kc = ble ? C_BLE : d.kind == WSL_KIND_AP ? C_ACCENT : d.kind == WSL_KIND_STA ? C_GOOD : C_DIM;
    g.drawRoundRect(16, y + 12, 96, ROW_H - 26, 8, kc);
    txt(g, kindLabel(d.kind), 64, my, F18, kc, textdatum_t::middle_center);

    char name[48], mac[20];
    devName(d, name, sizeof(name));
    macStr(d.mac, mac);
    g.setClipRect(0, std::max(y, LIST_Y), 600, std::min(y + ROW_H, listBottom) - std::max(y, LIST_Y));
    txt(g, name, 132, my, F24, stale ? C_DIM : C_TEXT, textdatum_t::middle_left);
    g.setClipRect(0, LIST_Y, SCREEN_W, listBottom - LIST_Y);
    txt(g, mac, 616, my, F18, C_DIM, textdatum_t::middle_left);
    if (ble) {
      if (wsl_ble_info_class(d.ble) == WSL_BLE_ADDR_PRIVATE)
        txt(g, "private", 884, my, F18, C_DIM, textdatum_t::middle_right);
    } else if (d.channel) {
      txtf(g, 878, my, F18, C_DIM, textdatum_t::middle_right, "ch %u", d.channel);
    }

    g.fillRoundRect(904, y + 22, 260, 14, 7, C_PANEL2);
    if (!stale) {
      const float l = level(d.best);
      g.fillRoundRect(904, y + 22, std::max(14, (int)(260 * l)), 14, 7, heatColor(l));
      txtf(g, SCREEN_W - 16, my, F24, C_TEXT, textdatum_t::middle_right, "%d", d.best);
    } else {
      txt(g, "--", SCREEN_W - 16, my, F24, C_DIM, textdatum_t::middle_right);
    }
    std::array<uint8_t, 6> rm;
    memcpy(rm.data(), d.mac, 6);
    a.rowMacs.push_back(rm);
    hit(a, 0, std::max(y, LIST_Y), SCREEN_W, std::min(y + ROW_H, listBottom) - std::max(y, LIST_Y),
        A_ROW + (int)a.rowMacs.size() - 1);
  }
  g.clearClipRect();

  if (maxScroll > 0) {   // scroll position
    const int trackH = listBottom - LIST_Y;
    const int barH = std::max(40, trackH * trackH / (rows * ROW_H));
    g.fillRoundRect(SCREEN_W - 6, LIST_Y + (trackH - barH) * a.scrollY / maxScroll, 4, barH, 2, C_DIM);
  }

  // Filter row: which radio, which kind of device, and whether to bother with
  // the ones that have no name. Each pill is as wide as its label needs.
  g.setFont(F24);
  int x = 16;
  auto pill = [&](const char* label, bool on, int id, uint32_t onColor) {
    const int w = g.textWidth(label) + 36;
    g.fillRoundRect(x, TOP_H + 12, w, 48, 24, on ? onColor : C_PANEL2);
    txt(g, label, x + w / 2, TOP_H + 36, F24, on ? C_BLACK : C_TEXT, textdatum_t::middle_center);
    hit(a, x, TOP_H + 4, w, 64, id);
    x += w;
  };
  const bool bt = a.radio == RADIO_BLE;
  pill("WiFi", !bt, A_RADIO + (int)RADIO_WIFI, C_ACCENT);
  x += 4;
  pill("Bluetooth", bt, A_RADIO + (int)RADIO_BLE, C_BLE);
  x += 22;
  static const char* const WIFI_FILTERS[3] = {"All", "Access points", "Clients"};
  static const char* const BLE_FILTERS[2] = {"All", "Trackers"};
  for (int i = 0; i < (bt ? 2 : 3); i++) {
    pill(bt ? BLE_FILTERS[i] : WIFI_FILTERS[i], a.filter == i, A_FILTER + i, C_TEXT);
    x += 8;
  }
  x += 14;
  pill("Hide unnamed", a.hideUnnamed, A_HIDE, C_WARN);
  const int total = (int)a.devs.size();
  if (rows != total) txtf(g, x + 16, TOP_H + 36, F18, C_DIM, textdatum_t::middle_left, "%d of %d", rows, total);
  else txtf(g, x + 16, TOP_H + 36, F18, C_DIM, textdatum_t::middle_left, "%d device%s", rows, rows == 1 ? "" : "s");
  button(a, g, SCREEN_W - 126, TOP_H + 12, 110, 48, "Clear", A_CLEAR);

  if (a.hasSel) {
    const Dev* d = findDev(a, a.selMac);
    g.fillRect(0, listBottom, SCREEN_W, FOOT_H, C_PANEL);
    g.drawFastHLine(0, listBottom, SCREEN_W, C_LINE);
    if (d) {
      char name[48], mac[20];
      devName(*d, name, sizeof(name));
      macStr(d->mac, mac);
      g.setClipRect(0, listBottom, 760, FOOT_H);
      txt(g, name, 24, listBottom + 30, F24, C_TEXT, textdatum_t::middle_left);
      g.clearClipRect();
      if (d->kind == WSL_KIND_BLE) {
        const char* type = d->ssid[0] ? wsl_ble_tag_name(wsl_ble_info_tag(d->ble)) : nullptr;   // not already the name
        txtf(g, 24, listBottom + 66, F18, C_DIM, textdatum_t::middle_left, "%s   %s%s%s", mac, type ? type : "",
             type ? "   " : "", bleAddrText(d->ble, false));
      } else {
        txtf(g, 24, listBottom + 66, F18, C_DIM, textdatum_t::middle_left, "%s   %s   channel %u", mac,
             kindLabel(d->kind), d->channel);
      }
    }
    button(a, g, SCREEN_W - 496, listBottom + 16, 232, 64, "Hunt", A_HUNT, true);
    button(a, g, SCREEN_W - 248, listBottom + 16, 232, 64, "Map", A_MAP, true);
  }
  (void)now;
}

static void drawTargetHeader(App& a, LovyanGFX& g, int x, int y, int w) {
  char mac[20];
  macStr(a.target, mac);
  g.setClipRect(x, y, w, 80);
  txt(g, a.targetName, x, y, F24, C_TEXT);
  g.clearClipRect();
  if (a.targetKind == WSL_KIND_BLE)
    txtf(g, x, y + 36, F18, C_DIM, textdatum_t::top_left, "%s   Bluetooth LE   %s", mac, bleAddrText(a.targetBle, true));
  else
    txtf(g, x, y + 36, F18, C_DIM, textdatum_t::top_left, "%s   %s   channel %u", mac, kindLabel(a.targetKind),
         a.targetCh);
}

static void drawNoTarget(LovyanGFX& g) {
  txt(g, "No target selected", SCREEN_W / 2, 340, F40, C_DIM, textdatum_t::middle_center);
  txt(g, "Pick a device on the Scan tab, then tap Hunt or Map.", SCREEN_W / 2, 400, F24, C_DIM,
      textdatum_t::middle_center);
}

static void quad(LovyanGFX& g, float x0, float y0, float x1, float y1, float halfW, uint32_t c) {
  const float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
  if (len < 1) return;
  const float px = -dy / len * halfW, py = dx / len * halfW;
  g.fillTriangle(x0 + px, y0 + py, x0 - px, y0 - py, x1 + px, y1 + py, c);
  g.fillTriangle(x0 - px, y0 - py, x1 - px, y1 - py, x1 + px, y1 + py, c);
}

static void drawHunt(App& a, LovyanGFX& g, uint32_t now) {
  if (!a.hasTarget) return drawNoTarget(g);

  // --- compass
  g.fillCircle(CX, CY, CR, C_PANEL);
  for (int r = CR; r > 60; r -= 67) g.drawCircle(CX, CY, r, C_LINE);
  for (int d = 0; d < 360; d += 45) {
    const float s = sinf(wsl::deg2rad(d)), c = cosf(wsl::deg2rad(d));
    g.drawLine(CX + s * 60, CY - c * 60, CX + s * CR, CY - c * CR, C_LINE);
  }
  txt(g, "FRONT", CX, CY - CR - 6, F18, C_DIM, textdatum_t::bottom_center);

  // One wedge per antenna: longer and hotter = stronger.
  int wired = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) wired += a.nodes[i].present;
  const float half = wired ? std::min(40.0f, 180.0f / wired - 5.0f) : 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    const Node& n = a.nodes[i];
    if (!n.present) continue;
    const bool live = heard(a, n, now);
    const float l = live ? level(n.filt.value + n.cal) : 0;
    const int r1 = 64 + (int)((CR - 70) * std::max(l, 0.04f));
    const float a0 = n.angle - 90 - half, a1 = n.angle - 90 + half;
    g.fillArc(CX, CY, 64, r1, a0, a1, live ? blend(C_PANEL, heatColor(l), 0.8f) : C_LINE);
    const float s = sinf(wsl::deg2rad(n.angle)), c = cosf(wsl::deg2rad(n.angle));
    const int lx = CX + s * (CR - 30), ly = CY - c * (CR - 30);
    g.fillCircle(lx, ly, 22, C_BG);
    g.drawCircle(lx, ly, 22, live ? C_TEXT : C_LINE);
    txtf(g, lx, ly, F18, live ? C_TEXT : C_DIM, textdatum_t::middle_center, "%d", i);
  }

  // Arrow.
  const float conf = sqrtf(a.bvx * a.bvx + a.bvy * a.bvy);
  const bool have = a.headLive && conf > 0.08f;
  if (have) {
    const float s = a.bvx / conf, c = a.bvy / conf;
    const uint32_t col = conf > 0.45f ? C_ACCENT : blend(C_DIM, C_ACCENT, conf / 0.45f);
    const float tipX = CX + s * (CR - 58), tipY = CY - c * (CR - 58);
    const float baseX = CX + s * (CR - 130), baseY = CY - c * (CR - 130);
    quad(g, CX - s * 40, CY + c * 40, baseX, baseY, 11, col);
    g.fillTriangle(tipX, tipY, baseX - c * 40, baseY - s * 40, baseX + c * 40, baseY + s * 40, col);
  }
  g.fillCircle(CX, CY, 56, C_BG);
  g.drawCircle(CX, CY, 56, C_LINE);
  if (have) {
    float deg = wsl::wrap360(wsl::rad2deg(atan2f(a.bvx, a.bvy)));
    txtf(g, CX, CY, F40, C_TEXT, textdatum_t::middle_center, "%d", (int)lroundf(deg) % 360);
  } else {
    txt(g, "?", CX, CY, F40, C_DIM, textdatum_t::middle_center);
  }

  // --- right panel
  const int px = 696, pw = SCREEN_W - px - 16;
  drawTargetHeader(a, g, px, 80, pw);

  if (a.headLive) {
    const float l = level(a.headRssi);
    txtf(g, px, 152, F72, heatColor(l), textdatum_t::top_left, "%d", (int)lroundf(a.headRssi));
    txt(g, "dBm", px + 200, 200, F24, C_DIM);
    g.fillRoundRect(px, 246, pw, 28, 14, C_PANEL2);
    g.fillRoundRect(px, 246, std::max(28, (int)(pw * l)), 28, 14, heatColor(l));
  } else {
    txt(g, "no signal", px, 164, F40, C_DIM);
    txt(g,
        a.targetKind != WSL_KIND_BLE ? "Target is quiet or on another channel"
        : wsl_ble_info_class(a.targetBle) == WSL_BLE_ADDR_PRIVATE ? "Target is quiet, gone, or has changed its address"
                                                                 : "Target is quiet or out of range",
        px, 216, F18, C_DIM);
    g.fillRoundRect(px, 246, pw, 28, 14, C_PANEL2);
  }

  // direction in words + confidence
  if (have) {
    const float deg = wsl::angleDiff(wsl::rad2deg(atan2f(a.bvx, a.bvy)), 0);
    const float ad = fabsf(deg);
    char words[40];
    if (ad < 20) snprintf(words, sizeof(words), "Straight ahead");
    else if (ad > 160) snprintf(words, sizeof(words), "Behind you");
    else snprintf(words, sizeof(words), "%d deg to the %s", (int)lroundf(ad), deg > 0 ? "right" : "left");
    txt(g, words, px + pw, 150, F24, C_TEXT, textdatum_t::top_right);
    txtf(g, px + pw, 186, F18, conf > 0.45f ? C_GOOD : C_WARN, textdatum_t::top_right, "%s direction (%d%%)",
         conf > 0.45f ? "confident" : "weak", (int)(conf * 100));
  } else if (a.headLive) {
    txt(g, "No clear direction", px + pw, 150, F24, C_DIM, textdatum_t::top_right);
    txt(g, "turn slowly / move on", px + pw, 186, F18, C_DIM, textdatum_t::top_right);
  }

  // signal history
  const int hx = px, hy = 296, hw = pw, hh = 150;
  g.fillRoundRect(hx, hy, hw, hh, 8, C_PANEL);
  txt(g, "last 60 s", hx + hw - 10, hy + 8, F18, C_DIM, textdatum_t::top_right);
  int prevX = -1, prevY = 0;
  for (int i = 0; i < HIST_N; i++) {
    const int8_t v = a.hist[(a.histPos + i) % HIST_N];
    if (v == -128) { prevX = -1; continue; }
    const int x = hx + 6 + (hw - 12) * i / (HIST_N - 1);
    const int y = hy + hh - 8 - (int)((hh - 16) * level(v));
    if (prevX >= 0) {
      g.drawLine(prevX, prevY, x, y, C_ACCENT);
      g.drawLine(prevX, prevY + 1, x, y + 1, C_ACCENT);
    }
    prevX = x;
    prevY = y;
  }

  // per-antenna readout
  int col = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    const Node& n = a.nodes[i];
    if (!n.present) continue;
    const int x = px + (col % 4) * (pw / 4), y = 458 + (col / 4) * 30;
    if (heard(a, n, now))
      txtf(g, x, y, F18, C_TEXT, textdatum_t::top_left, "#%d  %d dBm", i, (int)lroundf(n.filt.value + n.cal));
    else
      txtf(g, x, y, F18, C_DIM, textdatum_t::top_left, "#%d  --", i);
    col++;
  }

  // controls
  const int bw = (pw - 2 * 12) / 3;
  if (a.targetKind == WSL_KIND_BLE) {   // nothing to tune: advertisements go out on all three channels
    txt(g, "Bluetooth LE: listening on all three advertising channels", px + pw / 2, 572, F18, C_DIM,
        textdatum_t::middle_center);
  } else {
    button(a, g, px, 540, 84, 64, "-", A_CH_DN);
    txtf(g, px + 84 + (pw - 168) / 2, 572, F24, C_TEXT, textdatum_t::middle_center, "Channel %u", a.targetCh);
    button(a, g, px + pw - 84, 540, 84, 64, "+", A_CH_UP);
  }
  if (a.calRunning) {
    const float t = clamp01((now - a.calStartMs) / (float)CAL_MS);
    g.fillRoundRect(px, 632, bw, 64, 10, C_PANEL2);
    g.fillRoundRect(px, 632, std::max(20, (int)(bw * t)), 64, 10, C_WARN);
    txt(g, "Turning...", px + bw / 2, 664, F24, C_TEXT, textdatum_t::middle_center);
  } else {
    button(a, g, px, 632, bw, 64, "Spin cal", A_CAL);
  }
  button(a, g, px + bw + 12, 632, bw, 64, a.mute ? "Sound off" : "Sound on", A_MUTE);
  button(a, g, px + 2 * (bw + 12), 632, bw, 64, "Stop", A_STOP);
  if (a.calRunning)
    txt(g, "Turn one full circle on the spot, holding the Tab5 level", CX, SCREEN_H - 8, F18, C_WARN,
        textdatum_t::bottom_center);
}

static int mapSX(const App& a, float x) { return MAP_X + (int)lroundf((x - a.vx0) / a.vspan * MAP_S); }
static int mapSY(const App& a, float y) {
  const float t = (y - a.vy0) / a.vspan;
  return MAP_Y + (int)lroundf((a.vnorth ? 1.0f - t : t) * MAP_S);
}
static void mapWorld(const App& a, int sx, int sy, float& x, float& y) {
  const float u = clamp01((sx - MAP_X) / (float)MAP_S), v = clamp01((sy - MAP_Y) / (float)MAP_S);
  x = a.vx0 + u * a.vspan;
  y = a.vy0 + (a.vnorth ? 1.0f - v : v) * a.vspan;
}

static void drawMap(App& a, LovyanGFX& g, uint32_t now) {
  if (!a.hasTarget) return drawNoTarget(g);
  const bool gps = a.surveyGps;

  g.fillRect(MAP_X, MAP_Y, MAP_S, MAP_S, C_PANEL);
  if (a.heatValid) {   // where the readings say the source probably is
    float mn = 1e30f;
    for (float v : a.heat) mn = std::min(mn, v);
    const float sigma2 = wsl::kMapNoise2;
    for (int j = 0; j < MAP_GRID; j++) {
      const int r = a.vnorth ? MAP_GRID - 1 - j : j;   // north-up maps put row 0 at the bottom
      const int y0 = MAP_Y + r * MAP_S / MAP_GRID, y1 = MAP_Y + (r + 1) * MAP_S / MAP_GRID;
      for (int i = 0; i < MAP_GRID; i++) {
        const float l = expf(-(a.heat[j * MAP_GRID + i] - mn) / sigma2);
        if (l < 0.04f) continue;
        const int x0 = MAP_X + i * MAP_S / MAP_GRID, x1 = MAP_X + (i + 1) * MAP_S / MAP_GRID;
        g.fillRect(x0, y0, x1 - x0, y1 - y0, blend(C_PANEL, heatColor(l), 0.25f + 0.6f * l));
      }
    }
  }
  for (int k = 1; k < 4; k++) {
    g.drawFastVLine(MAP_X + k * MAP_S / 4, MAP_Y, MAP_S, C_LINE);
    g.drawFastHLine(MAP_X, MAP_Y + k * MAP_S / 4, MAP_S, C_LINE);
  }
  g.drawRect(MAP_X, MAP_Y, MAP_S, MAP_S, C_LINE);
  txtf(g, MAP_X + 8, MAP_Y + MAP_S - 8, F18, C_DIM, textdatum_t::bottom_left, "%g m x %g m   grid %g m", a.vspan,
       a.vspan, a.vspan / 4);
  if (gps) {   // north arrow
    g.fillTriangle(MAP_X + 24, MAP_Y + 10, MAP_X + 15, MAP_Y + 28, MAP_X + 33, MAP_Y + 28, C_DIM);
    txt(g, "N", MAP_X + 24, MAP_Y + 32, F18, C_DIM, textdatum_t::top_center);
  }

  g.setClipRect(MAP_X, MAP_Y, MAP_S, MAP_S);
  for (size_t i = 0; i < a.survey.size(); i++) {
    const wsl::MapPoint& s = a.survey[i];
    const int x = mapSX(a, s.x), y = mapSY(a, s.y);
    g.fillCircle(x, y, gps ? 8 : 11, C_BG);
    g.fillCircle(x, y, gps ? 6 : 8, heatColor(level(s.rssi)));
  }
  for (int i = WSL_MAX_WIRED; i < WSL_MAX_NODES; i++) {
    const Node& n = a.nodes[i];
    if (!n.present) continue;
    const bool live = heard(a, n, now);
    const int x = mapSX(a, n.mx), y = mapSY(a, n.my);
    g.fillCircle(x, y, 24, C_BG);
    g.drawCircle(x, y, 24, live ? heatColor(level(n.filt.value + n.cal)) : C_DIM);
    g.drawCircle(x, y, 23, live ? heatColor(level(n.filt.value + n.cal)) : C_DIM);
    txtf(g, x, y, F18, live ? C_TEXT : C_DIM, textdatum_t::middle_center, "R%d", i - WSL_MAX_WIRED);
  }
  if (mapKnows(a)) {
    const int x = mapSX(a, a.mapRes.x), y = mapSY(a, a.mapRes.y);
    for (int r = 26; r <= 28; r++) g.drawCircle(x, y, r, C_TEXT);
    quad(g, x - 40, y, x - 14, y, 1.5f, C_TEXT);
    quad(g, x + 14, y, x + 40, y, 1.5f, C_TEXT);
    quad(g, x, y - 40, x, y - 14, 1.5f, C_TEXT);
    quad(g, x, y + 14, x, y + 40, 1.5f, C_TEXT);
  }
  if (gps && a.posValid) {   // you are here
    const int x = mapSX(a, a.posX), y = mapSY(a, a.posY);
    const uint32_t col = a.gps.fix ? C_ACCENT : C_DIM;
    if (a.headingValid) {
      // While walking we know which way the Tab5 is travelling, so the hunt
      // arrow can be laid on the map (assuming it is held facing forward).
      const float conf = sqrtf(a.bvx * a.bvx + a.bvy * a.bvy);
      if (a.headLive && conf > 0.45f) {
        const float b = wsl::deg2rad(a.heading + wsl::rad2deg(atan2f(a.bvx, a.bvy)));
        quad(g, x + sinf(b) * 22, y - cosf(b) * 22, x + sinf(b) * 260, y - cosf(b) * 260, 1.5f, blend(C_PANEL, C_ACCENT, 0.7f));
      }
      const float h = wsl::deg2rad(a.heading), s = sinf(h), c = cosf(h);
      g.fillCircle(x, y, 17, C_BG);
      g.fillTriangle(x + s * 16, y - c * 16, x - s * 10 - c * 11, y + c * 10 - s * 11, x - s * 10 + c * 11,
                     y + c * 10 + s * 11, col);
    } else {
      g.fillCircle(x, y, 13, C_BG);
      g.fillCircle(x, y, 9, col);
    }
  }
  g.clearClipRect();

  // --- right panel
  const int px = 664, pw = SCREEN_W - px - 16, px2 = px + pw / 2;
  drawTargetHeader(a, g, px, 80, pw);

  txt(g, "Signal where you are", px, 150, F18, C_DIM);
  if (a.headLive) txtf(g, px, 174, F40, heatColor(level(a.headRssi)), textdatum_t::top_left, "%d dBm",
                       (int)lroundf(a.headRssi));
  else txt(g, "no signal", px, 174, F40, C_DIM);
  if (gps) {
    if (a.gps.fix)
      txtf(g, px, 224, F18, a.gps.quality == 4 ? C_GOOD : C_TEXT, textdatum_t::top_left, "GPS: %s, %u satellites",
           wsl::gpsQualityName(a.gps.quality), a.gps.sats);
    else
      txtf(g, px, 224, F18, C_WARN, textdatum_t::top_left, "GPS: no fix (%u satellites)", a.gps.sats);
  }

  txt(g, "Estimated source", px2, 150, F18, C_DIM);
  int used = 0;
  for (size_t i = 0; i < a.survey.size(); i++) used += !gps || a.surveyN[i] >= 3;
  for (int i = WSL_MAX_WIRED; i < WSL_MAX_NODES; i++) used += a.nodes[i].present && heard(a, a.nodes[i], now);
  if (a.mapFlat) {   // a best spot exists, and means nothing
    txt(g, "can't tell yet", px2, 180, F24, C_WARN);
    txtf(g, px2, 224, F18, C_DIM, textdatum_t::top_left, "%d readings, all much alike", used);
  } else if (a.mapFar) {
    const float dx = a.mapRes.x - a.posX, dy = a.mapRes.y - a.posY;
    if (a.posValid) txtf(g, px2, 174, F40, C_WARN, textdatum_t::top_left, "far off, %s",
                         wsl::compassName(wsl::rad2deg(atan2f(dx, dy))));
    else txt(g, "far off", px2, 174, F40, C_WARN);
    txtf(g, px2, 224, F18, C_DIM, textdatum_t::top_left, "%d readings: too far to place", used);
  } else if (a.mapRes.valid) {
    if (!gps) {
      txtf(g, px2, 174, F40, C_TEXT, textdatum_t::top_left, "%.1f, %.1f m", a.mapRes.x, a.mapRes.y);
    } else if (a.posValid) {
      const float dx = a.mapRes.x - a.posX, dy = a.mapRes.y - a.posY, d = sqrtf(dx * dx + dy * dy);
      txtf(g, px2, 174, F40, C_TEXT, textdatum_t::top_left, d < 10 ? "%.1f m %s" : "%.0f m %s", d,
           wsl::compassName(wsl::rad2deg(atan2f(dx, dy))));
    } else {
      txt(g, "--", px2, 174, F40, C_DIM);
    }
    const uint32_t c = a.mapRes.rmsDb < 4 ? C_GOOD : a.mapRes.rmsDb < 7 ? C_WARN : C_BAD;
    txtf(g, px2, 224, F18, c, textdatum_t::top_left, "%d readings, fit error %.1f dB", used, a.mapRes.rmsDb);
    if (gps && a.originSet) {
      double lat, lon;
      wsl::localToGeo(a.mapRes.x, a.mapRes.y, a.lat0, a.lon0, lat, lon);
      txtf(g, px2, 250, F18, C_TEXT, textdatum_t::top_left, "%.7f, %.7f", lat, lon);
    }
  } else {
    txt(g, "need 3 readings", px2, 180, F24, C_DIM);
    txtf(g, px2, 224, F18, C_DIM, textdatum_t::top_left, "have %d", used);
  }

  if (a.mapFlat) {
    txt(g, "The signal is about the same wherever you have been, so", px, 284, F18, C_WARN);
    txt(g, gps ? "it could be anywhere. Walk further, in two directions." : "it could be anywhere. Add stops that are further apart.",
        px, 310, F18, C_WARN);
  } else if (a.mapFar) {
    txt(g, "It is well beyond where you have walked: the direction", px, 284, F18, C_WARN);
    txt(g, "is a guide, the distance is not. Head that way.", px, 310, F18, C_WARN);
  } else if (!gps) {
    txt(g, "Walk around. At each stop, wait 2 s, then tap the map", px, 284, F18, C_DIM);
    txt(g, "where you are standing. More spread-out stops = better.", px, 310, F18, C_DIM);
  } else if (a.gps.fix) {
    txt(g, "Just walk: readings are recorded where GPS says you are.", px, 284, F18, C_DIM);
    txt(g, "Cover two directions (an L or a loop), not one straight line.", px, 310, F18, C_DIM);
  } else {
    txt(g, "Waiting for a GPS fix. The antenna needs open sky.", px, 284, F18, C_WARN);
    txt(g, "Indoors? Switch Position to taps (bottom left).", px, 310, F18, C_DIM);
  }
  txt(g, "Drag remote nodes (R0, R1...) to where they really are.", px, 336, F18, C_DIM);

  int col = 0;
  for (int i = WSL_MAX_WIRED; i < WSL_MAX_NODES; i++) {
    const Node& n = a.nodes[i];
    if (!n.present) continue;
    const int x = px + (col % 4) * (pw / 4), y = 376 + (col / 4) * 30;
    if (heard(a, n, now))
      txtf(g, x, y, F18, C_TEXT, textdatum_t::top_left, "R%d  %d dBm", i - WSL_MAX_WIRED,
           (int)lroundf(n.filt.value + n.cal));
    else
      txtf(g, x, y, F18, C_DIM, textdatum_t::top_left, "R%d  --", i - WSL_MAX_WIRED);
    col++;
  }

  button(a, g, px, 448, 84, 64, "-", A_N_DN);
  txtf(g, px + pw / 2, 468, F24, C_TEXT, textdatum_t::middle_center, "Path loss n = %.1f", a.nExp);
  txt(g, a.nExp < 2.4f ? "open space" : a.nExp < 3.3f ? "indoors, few walls" : "many walls", px + pw / 2, 496, F18,
      C_DIM, textdatum_t::middle_center);
  button(a, g, px + pw - 84, 448, 84, 64, "+", A_N_UP);

  const int bw = (pw - 2 * 12) / 3;
  if (gps) {
    txt(g, "Auto zoom", px + bw / 2, 572, F24, C_DIM, textdatum_t::middle_center);
  } else {
    char area[24];
    snprintf(area, sizeof(area), "Area %g m", a.mapSize);
    button(a, g, px, 540, bw, 64, area, A_AREA);
  }
  button(a, g, px + bw + 12, 540, bw, 64, "Undo", A_UNDO);
  button(a, g, px + 2 * (bw + 12), 540, bw, 64, "Clear", A_CLRPTS);
  if (a.gps.present) {   // only offer the choice when there is a GPS to choose
    const int hw = (pw - 12) / 2;
    button(a, g, px, 632, hw, 64, a.useGps ? "Position: GPS" : "Position: taps", A_GPS, a.useGps);
    button(a, g, px + hw + 12, 632, hw, 64, "Stop", A_STOP);
  } else {
    button(a, g, px, 632, pw, 64, "Stop", A_STOP);
  }
}

static void drawNodes(App& a, LovyanGFX& g, uint32_t now) {
  // GPS receiver status (useful when wiring one up).
  char gps[128];
  uint32_t gc = C_DIM;
  if (!a.gps.present) {
    snprintf(gps, sizeof(gps), "GPS   %s", a.gps.port[0] ? a.gps.port : "not found");
  } else if (!a.gps.fix) {
    snprintf(gps, sizeof(gps), "GPS   on %s   no fix yet, %u satellites", a.gps.port, a.gps.sats);
    gc = C_WARN;
  } else {
    snprintf(gps, sizeof(gps), "GPS   on %s   %s, %u satellites, HDOP %.1f   %.7f, %.7f", a.gps.port,
             wsl::gpsQualityName(a.gps.quality), a.gps.sats, a.gps.hdop, a.gps.lat, a.gps.lon);
    gc = C_TEXT;
  }
  txt(g, gps, 24, 566, F18, gc);
  const int gpsRight = 24 + g.textWidth(gps);

  // SD card, on the same line if there is room beside the GPS text.
  char sd[96];
  uint32_t sc = C_DIM;
  switch (a.sd.state) {
    case SD_NONE: snprintf(sd, sizeof(sd), "SD card   none"); break;
    case SD_UNREADABLE:
      snprintf(sd, sizeof(sd), "SD card   not readable: format it as FAT32");
      sc = C_WARN;
      break;
    case SD_FULL:
      snprintf(sd, sizeof(sd), "SD card   full or locked: nothing is logged");
      sc = C_WARN;
      break;
    case SD_READY:
      snprintf(sd, sizeof(sd), "SD card   ready: each hunt is logged");
      sc = C_TEXT;
      break;
    case SD_LOGGING:
      if (a.sd.dropped)
        snprintf(sd, sizeof(sd), "SD card   hunt%04u.csv   %u rows, %u lost", a.sd.fileNo, (unsigned)a.sd.rows,
                 (unsigned)a.sd.dropped);
      else
        snprintf(sd, sizeof(sd), "SD card   hunt%04u.csv   %u rows", a.sd.fileNo, (unsigned)a.sd.rows);
      sc = a.sd.dropped ? C_WARN : C_GOOD;
      break;
  }
  g.setFont(F18);
  const bool beside = SCREEN_W - 24 - g.textWidth(sd) >= gpsRight + 24;
  txt(g, sd, SCREEN_W - 24, beside ? 566 : 536, F18, sc, textdatum_t::top_right);

  int count = 0;
  for (auto& n : a.nodes) count += n.present;
  if (!count) {
    drawNoNodes(g, 300);
    return;
  }
  const int y0 = 84;
  txt(g, "Node", 24, y0, F18, C_DIM);
  txt(g, "Board", 104, y0, F18, C_DIM);
  txt(g, "Signal", 364, y0, F18, C_DIM);
  txt(g, "Frames/s", 504, y0, F18, C_DIM);
  txt(g, "Cal", 640, y0, F18, C_DIM);
  txt(g, "Errors", 740, y0, F18, C_DIM);
  txt(g, "Antenna direction", 900, y0, F18, C_DIM);
  int row = 0;
  for (int i = 0; i < WSL_MAX_NODES && row < 8; i++) {
    const Node& n = a.nodes[i];
    if (!n.present) continue;
    const int y = y0 + 34 + row * 60, my = y + 28;
    if (row & 1) g.fillRect(0, y, SCREEN_W, 58, 0x12161Du);
    const bool wired = i < WSL_MAX_WIRED;
    txtf(g, 24, my, F24, C_TEXT, textdatum_t::middle_left, wired ? "#%d" : "R%d", wired ? i : i - WSL_MAX_WIRED);
    const char* board = wired ? CHIP_NAME[n.chip & 3] : "remote";
    txt(g, board, 104, my, F24, C_TEXT, textdatum_t::middle_left);
    if (wired) {   // its firmware version, and what it is listening for when that is not plain WiFi
      int tx = 104 + g.textWidth(board) + 10;
      if (n.fwKnown) {
        char v[12];
        snprintf(v, sizeof(v), "v%u", n.fwVersion);
        txt(g, v, tx, my + 2, F18, C_DIM, textdatum_t::middle_left);
        tx += g.textWidth(v) + 10;
      }
      if (n.caps & WSL_FLAG_BLE_FAIL) txt(g, "BLE failed", tx, my + 2, F18, C_BAD, textdatum_t::middle_left);
      else if (nodeInBle(n)) txt(g, "Bluetooth", tx, my + 2, F18, C_BLE, textdatum_t::middle_left);
      else if (a.radio == RADIO_BLE)
        txt(g, nodeCanBle(n) ? "changing" : "WiFi only", tx, my + 2, F18, nodeCanBle(n) ? C_DIM : C_WARN,
            textdatum_t::middle_left);
    }
    if (heard(a, n, now)) {
      txtf(g, 364, my, F24, C_TEXT, textdatum_t::middle_left, "%d dBm", (int)lroundf(n.filt.value + n.cal));
      txtf(g, 504, my, F24, C_TEXT, textdatum_t::middle_left, n.filt.rate < 9.95f ? "%.1f" : "%.0f", n.filt.rate);
    } else {
      txt(g, tracking(a) ? "--" : "scanning", 364, my, F24, C_DIM, textdatum_t::middle_left);
    }
    txtf(g, 640, my, F24, C_TEXT, textdatum_t::middle_left, "%+.1f", n.cal);
    txtf(g, 740, my, F24, n.errors ? C_WARN : C_DIM, textdatum_t::middle_left, "%u", (unsigned)n.errors);
    if (wired) {
      button(a, g, 900, y + 4, 72, 50, "-", A_ANG_DN + i);
      txtf(g, 1040, my, F24, C_TEXT, textdatum_t::middle_center, "%d deg", (int)lroundf(n.angle));
      button(a, g, 1108, y + 4, 72, 50, "+", A_ANG_UP + i);
    } else {
      txtf(g, 900, my, F24, C_DIM, textdatum_t::middle_left, "map %.1f, %.1f m", n.mx, n.my);
    }
    row++;
  }
  txt(g, "Antenna direction: 0 = straight ahead (top of this screen), clockwise from above.", 24, 596, F18,
      C_DIM);
  int due = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) due += fwPlan(a, i) == FWN_DUE;
  button(a, g, 24, 632, 222, 64, "Even spacing", A_EVEN);
  button(a, g, 258, 632, 262, 64, "Reset calibration", A_RESETCAL);
  button(a, g, 532, 632, 268, 64, a.remotes ? "Remote nodes: on" : "Remote nodes: off", A_REMOTES, a.remotes);
  button(a, g, 812, 632, 200, 64, "Flip screen", A_FLIP);
  button(a, g, 1024, 632, 232, 64, "Update nodes", A_FWOPEN, due > 0);   // lit: the SD card holds something newer
  if (a.perf.fps)
    txtf(g, SCREEN_W - 24, 596, F18, C_DIM, textdatum_t::top_right, "draw %u + %u ms   %u fps   bus %u%%",
         a.perf.drawMs, a.perf.pushMs, a.perf.fps, a.perf.busPct);
}

// ---------------------------------------------------------------- the update dialog

static const char* fwWhyText(uint8_t why, uint8_t err) {
  switch (why) {
    case wsl::FW_WHY_SILENT: return "did not answer";
    case wsl::FW_WHY_REFUSED:
      switch (err) {
        case WSL_FW_ERR_CHIP: return "the file is for another kind of board";
        case WSL_FW_ERR_SIZE: return "the file does not fit in this node";
        case WSL_FW_ERR_ROOM: return "could not make room for it";
        case WSL_FW_ERR_WRITE: return "its memory would not take it";
        case WSL_FW_ERR_CRC: return "arrived damaged";
        case WSL_FW_ERR_IMAGE: return "the node found the file faulty";
        case WSL_FW_ERR_BOOT: return "could not be switched over to it";
        default: return "refused by the node";
      }
    case wsl::FW_WHY_NO_ROOM: return "did not come back from making room";
    case wsl::FW_WHY_LINK: return "too much got lost on the wires";
    case wsl::FW_WHY_RESTARTED: return "restarted in the middle";
    case wsl::FW_WHY_NOT_BACK: return "has not been heard from since";
    case wsl::FW_WHY_OLD: return "went back to its old firmware";
    case wsl::FW_WHY_STOPPED: return "stopped";
    default: return "failed";
  }
}

static const char* fwFileWhyText(uint8_t why) {
  switch (why) {
    case wsl::FW_FILE_OTHER_CHIP: return "is not for a XIAO node";
    case wsl::FW_FILE_DAMAGED:
    case wsl::FW_FILE_MIXED_UP: return "is damaged or cut short: copy it again";
    case wsl::FW_FILE_NO_TAG: return "is not node firmware of version 4 or later";
    case wsl::FW_FILE_REMOTE: return "is for a remote node: those take new firmware over USB";
    case wsl::FW_FILE_TOO_NEW: return "needs newer Tab5 firmware: update the Tab5 first";
    case wsl::FW_FILE_TOO_OLD: return "is too old to work with this Tab5 firmware";
    default: return "is not firmware";
  }
}

static void fwClock(char* out, size_t n, uint32_t ms) {
  snprintf(out, n, "%u:%02u", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60));
}

static void drawFw(App& a, LovyanGFX& g, uint32_t now) {
  const Fw& f = a.fw;
  const bool offer = f.dialog == FWD_OFFER, running = f.dialog == FWD_RUNNING;
  uint8_t st[WSL_MAX_WIRED];
  int shown = 0, due = 0, same = 0, old = 0, noFile = 0, ok = 0, failed = 0, notSent = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    st[i] = offer ? fwPlan(a, i) : f.state[i];
    shown += st[i] != FWN_ABSENT;
    due += st[i] == FWN_DUE || st[i] == FWN_NOW;
    same += st[i] == FWN_SAME;
    old += st[i] == FWN_OLD;
    noFile += st[i] == FWN_NO_FILE;
    ok += st[i] == FWN_OK;
    failed += st[i] == FWN_FAILED;
    notSent += st[i] == FWN_NOT_SENT;
  }
  int files = 0;
  for (auto& c : f.card.chip) files += c.data != nullptr;
  const int X = 48;
  char buf[160];

  // What this is about.
  uint32_t tc = C_TEXT;
  if (offer) {
    snprintf(buf, sizeof(buf), "Update the nodes");
  } else if (running) {
    snprintf(buf, sizeof(buf), f.stopping ? "Stopping..." : "Updating the nodes");
  } else if (ok && !failed && !notSent) {
    snprintf(buf, sizeof(buf), ok == 1 ? "The node is updated" : "All %d nodes are updated", ok);
    tc = C_GOOD;
  } else {
    snprintf(buf, sizeof(buf), "%d of %d nodes updated", ok, ok + failed + notSent);
    tc = C_WARN;
  }
  txt(g, buf, X, 80, F40, tc);

  // What the card holds.
  if (files) {
    int n = snprintf(buf, sizeof(buf), "On the SD card:");
    for (int c = 1; c < 4; c++) {
      const FwFile& file = f.card.chip[c];
      if (!file.data || n >= (int)sizeof(buf)) continue;
      if (files == 1) n += snprintf(buf + n, sizeof(buf) - n, "  %s version %u  (%s)", CHIP_NAME[c], file.version, file.name);
      else n += snprintf(buf + n, sizeof(buf) - n, "  %s version %u ", CHIP_NAME[c], file.version);
    }
    txt(g, buf, X, 132, F18, C_TEXT);
  } else {
    txt(g, a.sd.state == SD_NONE ? "There is no SD card in the slot."
           : a.sd.state == SD_UNREADABLE ? "The SD card cannot be read: format it as FAT32."
           : "There is no node firmware on the SD card.",
        X, 132, F18, C_WARN);
  }
  if (f.card.badName[0] && (!files || noFile)) {   // a file that looks as if it was meant, and why it will not do
    snprintf(buf, sizeof(buf), "%s %s", f.card.badName, fwFileWhyText(f.card.why));
    txt(g, buf, X, 156, F18, C_WARN);
  }

  // Node by node.
  const int y0 = 190, RH = 46, SX = 520;
  if (shown) {
    txt(g, "Node", X, y0, F18, C_DIM);
    txt(g, "Board", X + 90, y0, F18, C_DIM);
    txt(g, "Runs", X + 250, y0, F18, C_DIM);
    txt(g, "Card", X + 350, y0, F18, C_DIM);
  } else {
    drawNoNodes(g, 330);
  }
  int row = 0;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    if (st[i] == FWN_ABSENT) continue;
    const Node& n = a.nodes[i];
    const int y = y0 + 26 + row * RH, my = y + RH / 2;
    if (row & 1) g.fillRect(0, y, SCREEN_W, RH - 2, 0x12161Du);
    row++;
    txtf(g, X, my, F24, C_TEXT, textdatum_t::middle_left, "#%d", i);
    txt(g, CHIP_NAME[n.chip & 3], X + 90, my, F24, C_TEXT, textdatum_t::middle_left);
    // What it runs: frozen when the update began, live while it is only being offered.
    const uint16_t runs = offer ? (n.fwKnown ? n.fwVersion : 0) : st[i] == FWN_OK ? f.to[i] : f.from[i];
    if (st[i] == FWN_OLD) txt(g, "old", X + 250, my, F24, C_WARN, textdatum_t::middle_left);
    else if (runs) txtf(g, X + 250, my, F24, st[i] == FWN_OK ? C_GOOD : C_TEXT, textdatum_t::middle_left, "v%u", runs);
    else txt(g, "?", X + 250, my, F24, C_DIM, textdatum_t::middle_left);
    const FwFile& file = fwFileFor(a, i);
    const uint16_t has = offer ? (file.data ? file.version : 0) : f.to[i];
    if (has) txtf(g, X + 350, my, F24, C_TEXT, textdatum_t::middle_left, "v%u", has);
    else txt(g, "-", X + 350, my, F24, C_DIM, textdatum_t::middle_left);

    const char* s = "";
    uint32_t c = C_DIM;
    switch (st[i]) {
      case FWN_OLD: s = "needs one more update over USB first"; c = C_WARN; break;
      case FWN_NO_FILE: s = "no file for this board on the card"; break;
      case FWN_SAME: s = !runs ? "not asked yet" : has > runs ? "left as it is" : has < runs ? "newer than the card's" : "up to date"; break;
      case FWN_DUE: s = offer ? "to be updated" : "waiting its turn"; c = offer ? C_ACCENT : C_TEXT; break;
      case FWN_OK: s = "updated"; c = C_GOOD; break;
      case FWN_FAILED: s = fwWhyText(f.why[i], f.nodeErr[i]); c = f.why[i] == wsl::FW_WHY_STOPPED ? C_WARN : C_BAD; break;
      case FWN_NOT_SENT: s = "not sent"; c = C_WARN; break;
      default: break;
    }
    if (st[i] != FWN_NOW) {
      txt(g, s, SX, my, F24, c, textdatum_t::middle_left);
      continue;
    }
    // The one in hand: a bar while the firmware travels, words before and after.
    const wsl::FwSender& tx = f.tx;
    const float part = tx.size ? (float)tx.sent / tx.size : 0;
    if (tx.phase == wsl::FwSender::PH_SEND || tx.phase == wsl::FwSender::PH_ACK || tx.phase == wsl::FwSender::PH_END) {
      const int bw = 380, bh = 22;
      g.fillRoundRect(SX, my - bh / 2, bw, bh, 6, C_PANEL2);
      g.fillRoundRect(SX, my - bh / 2, std::max(12, (int)(bw * part)), bh, 6, C_ACCENT);
      txtf(g, SX + bw + 16, my, F24, C_TEXT, textdatum_t::middle_left, "%d %%", (int)(part * 100));
      txtf(g, SCREEN_W - X, my + 2, F18, tx.errors ? C_WARN : C_DIM, textdatum_t::middle_right,
           tx.errors ? "%u kHz, %u repeated" : "%u kHz", (unsigned)(tx.hz / 1000), (unsigned)tx.errors);
    } else {
      s = tx.phase == wsl::FwSender::PH_ROOM ? "making room for it..."
          : tx.phase == wsl::FwSender::PH_PROBE ? "trying the wires for speed..."
          : tx.phase == wsl::FwSender::PH_CHECK ? "checking what arrived..."
          : tx.phase == wsl::FwSender::PH_BACK ? "restarting into it..."
          : "asking the node...";
      txt(g, s, SX, my, F24, C_ACCENT, textdatum_t::middle_left);
    }
  }

  // What to know, and what can be done.
  const int ny = 580, by = 640, bh = 60;
  if (offer) {
    if (due || same) {
      txt(g, "Takes a minute or two for each node, one after the other. Hunting waits meanwhile.", X, ny, F18, C_DIM);
      txt(g, "Keep the power on. A node that gets interrupted simply keeps the firmware it has.", X, ny + 24, F18, C_DIM);
    } else if (shown && old == shown) {
      txt(g, "These nodes run firmware from before updates over the wires (version 3 or older).", X, ny, F18, C_DIM);
      txt(g, "Flash each of them over USB one last time; from then on new firmware comes from the SD card.", X, ny + 24, F18, C_DIM);
    } else {
      txt(g, "Copy the node firmware file (.bin) onto the SD card: at the top, or into its wsl folder.", X, ny, F18, C_DIM);
      txt(g, "The card is read when it goes in, and the update is offered when a node runs something older.", X, ny + 24, F18, C_DIM);
    }
    int x = X;
    if (due) {
      snprintf(buf, sizeof(buf), due == 1 ? "Update 1 node" : "Update %d nodes", due);
      button(a, g, x, by, 300, bh, buf, A_FWGO, true);
      x += 316;
    }
    if (same) {
      if (due) snprintf(buf, sizeof(buf), "Send to all %d", due + same);
      else snprintf(buf, sizeof(buf), same == 1 ? "Send it anyway" : "Send to all %d anyway", same);
      button(a, g, x, by, due ? 240 : 340, bh, buf, A_FWALL);
    }
    button(a, g, SCREEN_W - X - 220, by, 220, bh, due ? "Not now" : "Close", A_FWCLOSE);
  } else if (running) {
    txt(g, "Keep the power on. If anything goes wrong, a node keeps the firmware it has.", X, ny, F18, C_DIM);
    char el[16];
    fwClock(el, sizeof(el), now - f.startMs);
    const uint32_t sent = f.doneBytes + (f.cur >= 0 ? f.tx.sent : 0);
    if (sent > 60000 && sent < f.totalBytes && !f.stopping) {
      const uint32_t left = (uint32_t)((uint64_t)(f.totalBytes - sent) * (now - f.startMs) / sent);
      if (left < 50000) snprintf(buf, sizeof(buf), "%s so far, under a minute to go", el);
      else snprintf(buf, sizeof(buf), "%s so far, about %u min to go", el, (unsigned)((left + 30000) / 60000));
    } else {
      snprintf(buf, sizeof(buf), "%s so far", el);
    }
    txt(g, buf, X, ny + 24, F18, C_TEXT);
    if (f.stopping) txt(g, "Stopping...", SCREEN_W - X - 110, by + bh / 2, F24, C_DIM, textdatum_t::middle_center);
    else button(a, g, SCREEN_W - X - 220, by, 220, bh, "Stop", A_FWSTOP);
  } else {
    char el[16];
    fwClock(el, sizeof(el), f.endMs - f.startMs);
    if (failed || notSent) {
      txt(g, "A node that was not updated still runs the firmware it had, and works as before.", X, ny, F18, C_DIM);
      snprintf(buf, sizeof(buf), "Took %s.", el);
      txt(g, buf, X, ny + 24, F18, C_DIM);
      button(a, g, X, by, 300, bh, "Try those again", A_FWAGAIN);
    } else {
      snprintf(buf, sizeof(buf), "Took %s. Each node kept its number and its place in the ring.", el);
      txt(g, buf, X, ny, F18, C_DIM);
    }
    button(a, g, SCREEN_W - X - 220, by, 220, bh, "Close", A_FWCLOSE, !(failed || notSent));
  }
}

void draw(App& a, LovyanGFX& g, uint32_t now) {
  a.btns.clear();
  g.fillScreen(C_BG);
  if (a.fw.dialog != FWD_NONE) {   // has the screen to itself: nothing behind it can be tapped
    drawTopBar(a, g, now);
    a.btns.clear();
    drawFw(a, g, now);
    return;
  }
  switch (a.screen) {
    case SCR_SCAN: drawScan(a, g, now); break;
    case SCR_HUNT: drawHunt(a, g, now); break;
    case SCR_MAP: drawMap(a, g, now); break;
    case SCR_NODES: drawNodes(a, g, now); break;
  }
  drawTopBar(a, g, now);
  if (a.toast[0] && now < a.toastUntil) {
    g.setFont(F24);
    const int w = g.textWidth(a.toast) + 56;
    // Over the compass / map on those screens so it never hides a button.
    const bool left = a.screen == SCR_HUNT || a.screen == SCR_MAP;
    const int cx = left ? CX : SCREEN_W / 2, ty = left ? SCREEN_H - 72 : SCREEN_H - 190;
    g.fillRoundRect(cx - w / 2, ty, w, 56, 28, C_TEXT);
    txt(g, a.toast, cx, ty + 28, F24, C_BLACK, textdatum_t::middle_center);
  }
}

// ---------------------------------------------------------------- input

static void act(App& a, int id, uint32_t now) {
  if (id >= A_ROW) {
    // By address, not by position: the list may have been re-sorted since
    // the rows were drawn.
    const int i = id - A_ROW;
    if (i < (int)a.rowMacs.size() && findDev(a, a.rowMacs[i].data())) {
      const uint8_t* mac = a.rowMacs[i].data();
      if (a.hasSel && !memcmp(a.selMac, mac, 6)) a.hasSel = false;
      else {
        a.hasSel = true;
        memcpy(a.selMac, mac, 6);
      }
    }
    return;
  }
  if (id >= A_ANG_DN && id < A_ANG_UP + WSL_MAX_WIRED) {
    const bool up = id >= A_ANG_UP;
    Node& n = a.nodes[id - (up ? A_ANG_UP : A_ANG_DN)];
    n.angle = wsl::wrap360(n.angle + (up ? 15 : -15));
    a.anglesCustom = true;
    a.prefsDirty = true;
    return;
  }
  if (id >= A_TAB && id < A_TAB + 4) {
    const bool was = tracking(a);
    a.screen = (Screen)(id - A_TAB);
    a.lastMapMs = 0;
    if (tracking(a) != was) resetTrackState(a);
    return;
  }
  if (id >= A_FILTER && id < A_FILTER + 3) {
    a.filter = id - A_FILTER;
    a.scrollY = 0;
    a.lastSortMs = 0;
    sortDevices(a, now);
    return;
  }
  if (id == A_RADIO + (int)RADIO_WIFI || id == A_RADIO + (int)RADIO_BLE) {
    setRadio(a, (uint8_t)(id - A_RADIO), now);
    return;
  }
  if (id == A_HIDE) {
    a.hideUnnamed = !a.hideUnnamed;
    a.prefsDirty = true;
    a.scrollY = 0;
    a.lastSortMs = 0;
    sortDevices(a, now);
    return;
  }
  switch (id) {
    case A_CLEAR:
      a.devs.clear();
      a.order.clear();
      a.hasSel = false;
      a.scrollY = 0;
      break;
    case A_HUNT:
    case A_MAP: {
      const Dev* d = findDev(a, a.selMac);
      if (!d) break;
      if (!a.hasTarget || memcmp(a.target, d->mac, 6) != 0) setTarget(a, *d);
      else resetTrackState(a);
      a.screen = id == A_HUNT ? SCR_HUNT : SCR_MAP;
      break;
    }
    case A_STOP:
      a.hasTarget = false;
      a.screen = SCR_SCAN;
      break;
    case A_CAL:
      if (!a.headLive) {
        toast(a, now, "No signal to calibrate on");
        break;
      }
      a.calRunning = true;
      a.calStartMs = now;
      a.calTicks = 0;
      for (int i = 0; i < WSL_MAX_WIRED; i++) a.calSum[i] = 0, a.calN[i] = 0;
      break;
    case A_MUTE:
      a.mute = !a.mute;
      a.prefsDirty = true;
      break;
    case A_CH_DN:
    case A_CH_UP:
      if (a.targetKind == WSL_KIND_BLE) break;
      a.targetCh = id == A_CH_UP ? a.targetCh % 13 + 1 : (a.targetCh + 11) % 13 + 1;
      resetTrackState(a);
      break;
    case A_N_DN:
    case A_N_UP:
      a.nExp = std::min(4.5f, std::max(1.8f, a.nExp + (id == A_N_UP ? 0.2f : -0.2f)));
      a.lastMapMs = 0;
      a.prefsDirty = true;
      break;
    case A_AREA: {
      static const float SIZES[] = {5, 10, 20, 50, 100};
      int k = 0;
      while (k < 5 && SIZES[k] <= a.mapSize) k++;
      a.mapSize = SIZES[k % 5];
      // Readings keep their real-world coordinates; remote nodes must stay on the map.
      for (int i = WSL_MAX_WIRED; i < WSL_MAX_NODES; i++) {
        a.nodes[i].mx = std::min(a.nodes[i].mx, a.mapSize);
        a.nodes[i].my = std::min(a.nodes[i].my, a.mapSize);
      }
      a.lastMapMs = 0;
      a.prefsDirty = true;
      break;
    }
    case A_UNDO:
      if (!a.survey.empty()) {
        a.survey.pop_back();
        a.surveyN.pop_back();
      }
      a.lastMapMs = 0;
      break;
    case A_CLRPTS:
      clearSurvey(a);
      break;
    case A_GPS:
      a.useGps = !a.useGps;
      clearSurvey(a);
      a.surveyGps = gpsMode(a);
      a.prefsDirty = true;
      toast(a, now, a.useGps ? "Positions from GPS" : "Positions from taps");
      break;
    case A_EVEN:
      a.anglesCustom = false;
      evenAngles(a, true);
      a.prefsDirty = true;
      break;
    case A_REMOTES:
      a.remotes = !a.remotes;
      a.prefsDirty = true;
      toast(a, now, a.remotes ? "Remote nodes on: the lowest wired node sends beacons while tracking"
                              : "Remote nodes off: the wired nodes only listen");
      break;
    case A_FLIP:   // the hardware layer turns the screen when it sees this change
      a.flip = !a.flip;
      a.prefsDirty = true;
      break;
    case A_RESETCAL:
      for (auto& n : a.nodes) n.cal = 0;
      a.prefsDirty = true;
      toast(a, now, "Calibration cleared");
      break;
    case A_FWOPEN: fwOpen(a, now); break;
    case A_FWGO: fwStart(a, FW_GO_DUE, now); break;
    case A_FWALL: fwStart(a, FW_GO_ALL, now); break;
    case A_FWAGAIN: fwStart(a, FW_GO_AGAIN, now); break;
    case A_FWSTOP: a.fw.stopping = true; break;
    case A_FWCLOSE: a.fw.dialog = FWD_NONE; break;
  }
}

// How far a finger may wander and still count as a tap (about 3 mm on the Tab5).
static constexpr int TAP_SLOP = 32;

static bool inMap(int x, int y) { return x >= MAP_X && x < MAP_X + MAP_S && y >= MAP_Y && y < MAP_Y + MAP_S; }

void touch(App& a, bool pressed, int x, int y, uint32_t now) {
  a.lastTouchMs = now | 1;
  if (pressed && !a.tDown) {   // finger down
    a.tDown = true;
    a.tMoved = false;
    a.tx0 = a.tx = x;
    a.ty0 = a.ty = y;
    a.tScroll0 = a.scrollY;
    const bool dialog = a.fw.dialog != FWD_NONE;   // the update dialog covers everything else
    a.tOnList = !dialog && a.screen == SCR_SCAN && y >= LIST_Y && y < SCREEN_H - (a.hasSel ? FOOT_H : 0);
    a.tDragNode = -1;
    if (!dialog && a.screen == SCR_MAP && a.hasTarget && inMap(x, y)) {
      int bestD = 44 * 44;
      for (int i = WSL_MAX_WIRED; i < WSL_MAX_NODES; i++) {
        if (!a.nodes[i].present) continue;
        const int dx = mapSX(a, a.nodes[i].mx) - x, dy = mapSY(a, a.nodes[i].my) - y;
        if (dx * dx + dy * dy < bestD) {
          bestD = dx * dx + dy * dy;
          a.tDragNode = i;
        }
      }
    }
  } else if (pressed) {        // finger moving
    a.tx = x;
    a.ty = y;
    if (abs(x - a.tx0) + abs(y - a.ty0) > TAP_SLOP) a.tMoved = true;
    if (a.tDragNode >= 0 && a.tMoved) {
      Node& n = a.nodes[a.tDragNode];
      mapWorld(a, x, y, n.mx, n.my);
      a.lastMapMs = 0;
    } else if (a.tOnList && a.tMoved) {
      a.scrollY = a.tScroll0 - (y - a.ty0);
    }
  } else if (a.tDown) {        // finger up
    a.tDown = false;
    if (a.tDragNode >= 0 && a.tMoved) {
      a.prefsDirty = true;
      return;
    }
    if (a.tMoved) return;
    // A dialog that has only just come up: this tap was on its way to what was there before.
    if (a.fw.dialog != FWD_NONE && now - a.fw.openedMs < 700) return;
    for (int i = (int)a.btns.size() - 1; i >= 0; i--) {
      const Btn& b = a.btns[i];
      if (a.tx0 >= b.x && a.tx0 < b.x + b.w && a.ty0 >= b.y && a.ty0 < b.y + b.h) {
        act(a, b.id, now);
        return;
      }
    }
    if (a.fw.dialog != FWD_NONE) return;
    if (a.screen == SCR_MAP && a.hasTarget && inMap(a.tx0, a.ty0)) {
      if (a.surveyGps) toast(a, now, "GPS mode: readings are added as you walk");
      else if (!a.headLive) toast(a, now, "No signal here - reading not added");
      else if ((int)a.survey.size() >= MAX_SURVEY) toast(a, now, "Reading limit reached - clear some");
      else {
        float wx, wy;
        mapWorld(a, a.tx0, a.ty0, wx, wy);
        a.survey.push_back({wx, wy, a.headRssi});
        a.surveyN.push_back(100);
        a.lastMapMs = 0;
        toast(a, now, "Reading added");
      }
    }
  }
}

}  // namespace app
