// WiFi Source Locator - M5Stack Tab5 firmware.
//
// Polls the XIAO sensor nodes over I2C on Port A (Grove: SDA=G53, SCL=G54),
// reads an optional GPS receiver, feeds both to the app, draws the UI, logs
// each hunt to the microSD card if there is one, and sends the nodes new
// firmware found on that card. All the interesting logic lives in app.cpp and
// ../common.
#include <M5Unified.h>
#include <Preferences.h>
#include <Wire.h>
#include <dirent.h>
#include <driver/gpio.h>
#include <driver/sdmmc_host.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_vfs_fat.h>
#include <fcntl.h>
#include <sd_pwr_ctrl_by_on_chip_ldo.h>
#include <sdmmc_cmd.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app.h"

static constexpr uint32_t I2C_FREQ = 100000;   // several nodes on Grove cables: keep it gentle
static constexpr uint16_t I2C_TIMEOUT_MS = 20;
// A piece of new firmware for a node is a frame of 246 bytes: 22 ms on the wire
// at 100 kHz, where every other exchange is over in a millisecond or two.
static constexpr uint16_t I2C_TIMEOUT_FW_MS = 100;

static app::App A;
static M5Canvas canvas(&M5.Display);
static bool useCanvas = false;
static Preferences prefs;

// ---------------------------------------------------------------- screen and touch
//
// The Tab5's panel is a portrait framebuffer. Pushing a landscape canvas to it
// goes through a per-pixel rotated copy, which takes long enough that a main
// loop which also reads the touch panel misses most quick taps. So:
//  - the canvas is kept in the panel's own layout and pixel format and drawn
//    into rotated, which turns the push into a plain block copy;
//  - the touch panel is read by its own task and taps are queued for the loop.

// Build with -DSCREEN_FLIP=1 to start with the screen turned 180 degrees (for a
// Tab5 mounted the other way up). "Flip screen" on the Nodes tab changes it later.
#ifndef SCREEN_FLIP
#define SCREEN_FLIP 0
#endif

static int baseRot = 0, landRot = 0, nativeRot = 0;   // landscape as built / in use now / the one that needs no rotating
static bool fastPush = false, flipApplied = false;
static SemaphoreHandle_t gfxLock;        // held while the screen rotation is switched for a push

struct TouchEvt {
  int16_t x, y;
  uint8_t down;
};
static QueueHandle_t touchQ;

// Battery state, read here too: the gauge sits on the same internal I2C bus as
// the touch panel, and this way the two never interleave.
static volatile int16_t battPct = -1;   // -1: no battery, or not read yet
static volatile bool battCharging = false;

static void readBattery() {
  const int mv = M5.Power.getBatteryVoltage();   // the two-cell pack, in mV
  battPct = mv > 5000 ? (int16_t)M5.Power.getBatteryLevel() : -1;
  battCharging = M5.Power.isCharging() == m5::Power_Class::is_charging;
}

static void touchTask(void*) {
  bool wasDown = false;
  int lx = -1, ly = -1;
  uint32_t lastContact = 0, lastBatt = 0;
  for (;;) {
    if (!lastBatt || millis() - lastBatt >= 5000) {
      lastBatt = millis() | 1;
      readBattery();
    }
    xSemaphoreTake(gfxLock, portMAX_DELAY);   // positions are in screen coordinates
    M5.update();
    const auto t = M5.Touch.getDetail();
    bool down = M5.Touch.getCount() > 0 && t.isPressed();
    const int x = t.x, y = t.y;
    xSemaphoreGive(gfxLock);

    // A finger counts as lifted only after 40 ms without contact, so a single
    // empty reading in the middle of a press or a drag does not split it.
    const uint32_t ms = millis();
    const bool contact = down;
    if (contact) lastContact = ms;
    else if (wasDown && ms - lastContact < 40) down = true;
    const bool moved = contact && wasDown && (x != lx || y != ly);
    if (down != wasDown || moved) {
      const TouchEvt e = {(int16_t)(contact ? x : lx), (int16_t)(contact ? y : ly), (uint8_t)down};
      if (xQueueSend(touchQ, &e, 0) == pdTRUE) {   // queue full: try again next time round
        wasDown = down;
        lx = e.x;
        ly = e.y;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(8));
  }
}

// How the panel itself is turned for a screen rotation (same arithmetic as the
// panel driver).
static int internalRot(int rot) {
  const int off = M5.Display.getPanel()->config().offset_rotation;
  return ((rot + off) & 3) | ((rot & 4) ^ (off & 4));
}

// Turns the picture and the touch coordinates the right way up, or the other.
static void setFlip(bool flip) {
  if (gfxLock) xSemaphoreTake(gfxLock, portMAX_DELAY);
  landRot = flip ? (baseRot + 2) & 3 : baseRot;
  M5.Display.setRotation(landRot);
  if (fastPush) canvas.setRotation(internalRot(landRot));
  if (gfxLock) xSemaphoreGive(gfxLock);
  flipApplied = flip;
}

static void setupScreen() {
  for (int rot : {3, 1, 0, 2}) {   // landscape, 1280 x 720
    M5.Display.setRotation(rot);
    baseRot = rot;
    if (M5.Display.width() > M5.Display.height()) break;
  }
  landRot = A.flip ? (baseRot + 2) & 3 : baseRot;
  flipApplied = A.flip;
  M5.Display.setRotation(landRot);
  canvas.setPsram(true);
  canvas.setColorDepth(M5.Display.getColorDepth());   // same pixel format: nothing to convert

  // The rotation at which the panel is not turned at all, and whether ours is one.
  const int off = M5.Display.getPanel()->config().offset_rotation;
  const int internal = internalRot(landRot);
  nativeRot = ((4 - (off & 3)) & 3) | (off & 4);
  if (internal != 0 && internalRot((landRot + 2) & 3) != 0) {
    M5.Display.setRotation(nativeRot);
    const int nw = M5.Display.width(), nh = M5.Display.height();
    M5.Display.setRotation(landRot);
    if (canvas.createSprite(nw, nh)) {
      canvas.setRotation(internal);
      if (canvas.width() == app::SCREEN_W && canvas.height() == app::SCREEN_H) fastPush = useCanvas = true;
      else {
        canvas.deleteSprite();
        canvas.setRotation(0);
      }
    }
  }
  if (!useCanvas) useCanvas = canvas.createSprite(app::SCREEN_W, app::SCREEN_H) != nullptr;

  gfxLock = xSemaphoreCreateMutex();
  touchQ = xQueueCreate(64, sizeof(TouchEvt));
  xTaskCreatePinnedToCore(touchTask, "touch", 8192, nullptr, 2, nullptr, 0);
}

static void pushCanvas() {
  if (!fastPush) {
    canvas.pushSprite(0, 0);
    return;
  }
  xSemaphoreTake(gfxLock, portMAX_DELAY);
  M5.Display.setRotation(nativeRot);
  canvas.pushSprite(0, 0);
  M5.Display.setRotation(landRot);
  xSemaphoreGive(gfxLock);
}

// ---------------------------------------------------------------- I2C bus

static bool busWrite(uint8_t node, const uint8_t* cmd, size_t len) {
  uint8_t buf[16];
  memcpy(buf, cmd, len);
  buf[len] = wsl_crc8(buf, len);
  Wire.beginTransmission((uint8_t)(WSL_I2C_BASE + node));
  Wire.write(buf, len + 1);
  return Wire.endTransmission(true) == 0;
}

template <typename T> static bool busRead(uint8_t node, uint8_t cmd, T& out) {
  const size_t got = Wire.requestFrom((uint8_t)(WSL_I2C_BASE + node), sizeof(T), true);
  const size_t n = Wire.readBytes((uint8_t*)&out, got < sizeof(T) ? got : sizeof(T));
  while (Wire.available()) Wire.read();
  return n == sizeof(T) && wsl_check(out, cmd);
}

// Send a command and read back its fixed-size reply. Anything that does not
// carry the right magic, command echo and CRC is thrown away. A reply that did
// not arrive is first asked for again (the node may just have been slow, and
// its answer is still waiting); only then is the whole command repeated.
// Every stumble counts as an error for that node, also the ones that recover.
template <typename T> static bool busGet(uint8_t node, const uint8_t* cmd, size_t len, T& out) {
  for (int attempt = 0; attempt < 2; attempt++) {
    if (busWrite(node, cmd, len)) {
      delay(2);   // let the node build its reply
      if (busRead(node, cmd[0], out)) return true;
      delay(3);
      if (busRead(node, cmd[0], out)) {
        if (A.nodes[node].present) A.nodes[node].errors++;
        return true;
      }
    }
    if (A.nodes[node].present) A.nodes[node].errors++;
  }
  return false;
}

// True if something acknowledges this address. Unlike a write that carries
// data, an empty one is not reported by the driver when nobody answers.
static uint8_t busProbe(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission(true);
}

// The bus as wsl::FwSender wants it, for sending a node new firmware.
struct NodeBus : wsl::FwBus {
  bool send(uint8_t node, const uint8_t* frame, size_t n) override {
    Wire.beginTransmission((uint8_t)(WSL_I2C_BASE + node));
    Wire.write(frame, n);
    return Wire.endTransmission(true) == 0;
  }
  bool status(uint8_t node, WslFwResp& r) override {   // (a stumble here is the sender's to count, not the node's)
    const uint8_t cmd[1] = {WSL_CMD_FW_STATUS};
    if (!busWrite(node, cmd, 1)) return false;
    delay(2);
    if (busRead(node, cmd[0], r)) return true;
    delay(3);
    return busRead(node, cmd[0], r);
  }
  void speed(uint32_t hz) override { Wire.setClock(hz); }
};
static NodeBus nodeBus;

static int relayNode() {
  for (int i = 0; i < WSL_MAX_WIRED; i++)
    if (A.nodes[i].present) return i;
  return -1;
}

static WslModeArgs sentMode;   // what the nodes were last told (relay flag aside)

// Changing between WiFi and Bluetooth makes the nodes restart (see the node
// firmware), which they do in turn, 0.3 s apart. Until the last one is back
// the bus is left alone, so nobody is counted as missing or faulty meanwhile.
static uint32_t radioHoldUntil = 0;

static void holdForRadioChange(uint32_t now) {
  int top = -1;
  for (int i = 0; i < WSL_MAX_WIRED; i++)
    if (A.nodes[i].present) top = i;
  if (top >= 0) radioHoldUntil = (now + 1300 + 300 * top) | 1;
}

static void sendModeAll(uint32_t now) {
  const uint8_t before = sentMode.flags;
  app::desiredMode(A, false, sentMode);
  if ((before ^ sentMode.flags) & WSL_FLAG_BLE) holdForRadioChange(now);
  const int relay = relayNode();
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    if (!A.nodes[i].present) continue;
    uint8_t cmd[1 + sizeof(WslModeArgs)] = {WSL_CMD_SET_MODE};
    WslModeArgs args;
    app::desiredMode(A, i == relay, args);
    memcpy(cmd + 1, &args, sizeof(args));
    busWrite(i, cmd, sizeof(cmd));
  }
}

// Once a second: look for nodes, drop dead ones, and (re)send everyone the
// current orders so a node that rebooted or was just plugged in falls in line.
static bool busStuck = false;        // a line is held low: leave the bus alone for a moment
static uint32_t busStuckAt = 0;

static void discover(uint32_t now) {
  // Some "I2C hubs" are really multiplexers (TCA9548A / PCA9548A, as in M5Stack's
  // PaHUB): they pass nothing until a channel is selected. Switch every channel
  // on, so such a board behaves like a plain splitter. On a plain hub nothing
  // answers at these addresses.
  int timeouts = 0;
  for (uint8_t mux = 0x70; mux <= 0x77; mux++) {
    const uint8_t err = busProbe(mux);
    if (err == 5 && ++timeouts >= 2) {   // timing out rather than "nobody there": the bus itself is stuck
      busStuck = true;
      busStuckAt = now;
      app::busStuck(A, now);
      return;
    }
    if (err != 0) continue;
    Wire.beginTransmission(mux);
    Wire.write(0xFF);
    Wire.endTransmission(true);
  }
  bool changing = false;
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    app::Node& n = A.nodes[i];
    if (!n.present && busProbe(WSL_I2C_BASE + i) != 0) continue;   // nobody at this address
    const uint8_t cmd[1] = {WSL_CMD_GET_STATUS};
    WslStatusResp st;
    if (busGet(i, cmd, 1, st) && st.proto == WSL_PROTO_VERSION) {
      n.fails = 0;
      app::nodePresence(A, i, true, st.chip, now);
      n.caps = st.flags;
      // Which firmware it runs: asked of nodes new enough to know the question,
      // until they have said. (New firmware on trial is told to stay here if the
      // update that brought it is no longer around to do so.)
      WslFwResp fr;
      if ((n.caps & WSL_FLAG_CAN_UPDATE) && !n.fwKnown && nodeBus.status(i, fr)) {
        const uint8_t say[1] = {app::nodeFirmware(A, i, fr)};
        if (say[0]) busWrite(i, say, 1);
      }
      // On the wrong radio (the Tab5 restarted, say): it changes over as soon as it has its orders.
      if (app::nodeCanBle(n) && app::nodeInBle(n) != (A.radio == app::RADIO_BLE)) changing = true;
    } else if (n.present && ++n.fails >= 3) {
      app::nodePresence(A, i, false, 0, now);
    }
  }
  sendModeAll(now);
  // Wait for them, but not for ever: a node that cannot make the change (it
  // restarts each time it is asked) must not keep the bus from all the others.
  static uint8_t changeRounds = 0;
  if (!changing) {
    changeRounds = 0;
  } else if (changeRounds < 3) {
    changeRounds++;
    holdForRadioChange(now);
  } else if (changeRounds == 3) {
    changeRounds = 4;
    app::notice(A, now, "A node is not changing radio: see the Nodes tab");
  }
}

static void pollTrack(uint32_t now) {
  const uint8_t cmd[1] = {WSL_CMD_GET_TRACK};
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    if (!A.nodes[i].present) continue;
    // A node whose Bluetooth radio did not start hears nothing: that is not a reading of "no signal".
    if (A.radio == app::RADIO_BLE && (A.nodes[i].caps & WSL_FLAG_BLE_FAIL)) continue;
    WslTrackResp r;
    if (!busGet(i, cmd, 1, r) || r.seq == A.nodes[i].lastSeq) continue;   // seq repeats = stale reply
    A.nodes[i].lastSeq = r.seq;
    if (r.channel == A.targetCh) app::feedTrack(A, i, r.count, r.sum, now);
  }
  const int relay = relayNode();
  if (relay < 0 || !A.remotes || A.radio == app::RADIO_BLE) return;   // remote nodes are WiFi only
  const uint8_t rc[1] = {WSL_CMD_GET_REMOTE};
  WslRemoteResp rr;
  if (!busGet(relay, rc, 1, rr)) return;
  for (int k = 0; k < rr.n && k < WSL_REMOTE_PER_RESP; k++) {
    const WslRemoteEntry& e = rr.e[k];
    if (e.node_id < WSL_MAX_WIRED || e.node_id >= WSL_MAX_NODES) continue;
    app::Node& n = A.nodes[e.node_id];
    app::nodePresence(A, e.node_id, true, 0, now);
    if (e.seq == n.lastSeq) continue;   // duplicate
    n.lastSeq = e.seq;
    if (e.channel == A.targetCh) app::feedTrack(A, e.node_id, e.count, e.sum, now);
  }
}

// One page of one node's device table per call, round-robin.
static void pollScan(uint32_t now) {
  static uint8_t node = 0, page = 0;
  for (int tries = 0; tries < WSL_MAX_WIRED && !A.nodes[node].present; tries++) {
    node = (node + 1) % WSL_MAX_WIRED;
    page = 0;
  }
  if (!A.nodes[node].present) return;

  const uint8_t cmd[2] = {WSL_CMD_GET_DEVICES, page};
  static WslDevResp r;
  uint8_t pages = 1;
  if (busGet(node, cmd, 2, r) && r.page == page) {
    pages = r.pages;
    for (int k = 0; k < r.n && k < WSL_DEV_PER_PAGE; k++) app::mergeDevice(A, node, r.e[k], now);
  }

  // Fetch a couple of network names this node knows and we do not.
  int asked = 0;
  for (auto& d : A.devs) {
    if (asked >= 2) break;
    if (d.ssid[0] || !(d.ssidMask & (1 << node))) continue;
    uint8_t sc[7] = {WSL_CMD_GET_SSID};
    memcpy(sc + 1, d.mac, 6);
    WslSsidResp sr;
    if (busGet(node, sc, 7, sr) && memcmp(sr.mac, d.mac, 6) == 0) app::setSsid(A, sr.mac, sr.ssid, sr.len);
    asked++;
  }

  if (++page >= pages) {
    page = 0;
    node = (node + 1) % WSL_MAX_WIRED;
  }
}

// ---------------------------------------------------------------- GPS receiver
//
// Any receiver that sends NMEA (GGA, ideally RMC too) on a 3.3 V serial line
// works: wire its TX to one of the header pins below and share ground. Only
// that one wire is used; nothing is ever sent to the receiver. The pin and
// baud rate are found automatically and remembered. To pin them down instead,
// build with e.g.  -DGPS_RX_PIN=38 -DGPS_BAUD=115200

#ifndef GPS_RX_PIN
#define GPS_RX_PIN -1
#endif
#ifndef GPS_BAUD
#define GPS_BAUD 0
#endif

// The Tab5's free M5-Bus GPIOs (taken from M5Unified's pin table), G7 first:
// it is the header's serial-in pin. Two are left out on purpose. G35 selects
// the boot mode, so a receiver holding it low at power-up would stop the Tab5
// from starting; G37 is the chip's own serial output, which would push against
// the receiver's.
static const uint8_t GPS_PINS[] = {7, 38, 16, 17, 6, 3, 4, 2, 48, 47, 51, 45, 52, 18, 19, 5};
static const uint32_t GPS_BAUDS[] = {115200, 38400, 9600, 460800, 230400, 57600, 921600};
static constexpr int GPS_NPINS = sizeof(GPS_PINS), GPS_NBAUDS = sizeof(GPS_BAUDS) / sizeof(GPS_BAUDS[0]);

struct EdgeCount {
  uint8_t pin;
  volatile uint16_t count;
};
static EdgeCount gpsEdges[GPS_NPINS];

static void IRAM_ATTR onGpsEdge(void* arg) {
  EdgeCount* e = (EdgeCount*)arg;
  const uint16_t c = e->count + 1;
  e->count = c;
  if (c >= 400) gpio_intr_disable((gpio_num_t)e->pin);   // plenty: stop interrupting
}

enum GpsState : uint8_t { GPS_SAVED, GPS_LISTEN, GPS_PROBE, GPS_RUN, GPS_WAIT };
static GpsState gpsState = GPS_SAVED;
static wsl::NmeaParser nmea;
static uint32_t gpsT0 = 0, gpsLastGood = 0, gpsBaud = 0;
static int gpsPin = -1;
static uint8_t gpsActive[GPS_NPINS];   // pins with traffic, to be probed
static int gpsActiveN = 0, gpsPinIdx = 0, gpsBaudIdx = 0;

// A multi-band receiver at ten fixes a second can fill a 460800 baud line: 46 kB
// every second. This holds what arrives while a slow screen is being drawn.
static constexpr size_t GPS_RX_BUF = 32768;

static void gpsOpen(int pin, uint32_t baud, uint32_t now) {
  Serial1.end();
  Serial1.setRxBufferSize(GPS_RX_BUF);
  Serial1.begin(baud, SERIAL_8N1, pin, -1);
  nmea.reset();
  gpsPin = pin;
  gpsBaud = baud;
  gpsT0 = now;
}

// Returns the parser's verdicts for everything received since the last call.
static int gpsPump(uint32_t now) {
  static uint8_t chunk[512];
  int best = wsl::NmeaParser::NONE;
  // Everything that is waiting, but no more than one buffer's worth, so a line
  // that never pauses cannot hold the loop up.
  for (size_t budget = GPS_RX_BUF; budget > 0;) {
    const size_t n = Serial1.read(chunk, std::min(budget, sizeof(chunk)));
    if (!n) break;
    budget -= n;
    for (size_t i = 0; i < n; i++) {
      const int r = nmea.feed((char)chunk[i]);
      if (r > best) best = r;
    }
  }
  if (best != wsl::NmeaParser::NONE) {
    gpsLastGood = now;
    if (gpsState == GPS_RUN) app::gpsUpdate(A, nmea.fix, now);   // the newest fix is the one that counts
  }
  return best;
}

static void gpsFound(uint32_t now) {
  char port[24];
  snprintf(port, sizeof(port), "G%d @ %lu", gpsPin, (unsigned long)gpsBaud);
  app::gpsStatus(A, true, port);
  gpsState = GPS_RUN;
  gpsLastGood = now;
  if (prefs.getChar("gpsPin", -1) != gpsPin || prefs.getUInt("gpsBaud", 0) != gpsBaud) {
    prefs.putChar("gpsPin", (int8_t)gpsPin);
    prefs.putUInt("gpsBaud", gpsBaud);
  }
}

static void gpsStartProbe(uint32_t now) {
  const uint32_t baud = GPS_BAUD ? (uint32_t)GPS_BAUD : GPS_BAUDS[gpsBaudIdx];
  gpsOpen(gpsActive[gpsPinIdx], baud, now);
  gpsState = GPS_PROBE;
  char msg[24];
  snprintf(msg, sizeof(msg), "trying G%d @ %lu", gpsPin, (unsigned long)baud);
  app::gpsStatus(A, false, msg);
}

// Watch every candidate pin for a moment: a receiver's TX line is the one that wiggles.
static void gpsStartListen(uint32_t now) {
  Serial1.end();
  gpsBaudIdx = 0;
  gpsPinIdx = 0;
  if (GPS_RX_PIN >= 0) {   // pin fixed at build time: nothing to look for
    gpsActive[0] = (uint8_t)GPS_RX_PIN;
    gpsActiveN = 1;
    gpsStartProbe(now);
    return;
  }
  for (int i = 0; i < GPS_NPINS; i++) {
    gpsEdges[i].pin = GPS_PINS[i];
    gpsEdges[i].count = 0;
    pinMode(GPS_PINS[i], INPUT_PULLUP);
    attachInterruptArg(GPS_PINS[i], onGpsEdge, &gpsEdges[i], FALLING);
  }
  gpsState = GPS_LISTEN;
  gpsT0 = now;
  app::gpsStatus(A, false, "searching...");
}

static void gpsLoop(uint32_t now) {
  switch (gpsState) {
    case GPS_SAVED: {   // first thing after boot: is it where it was last time?
      if (gpsT0 == 0) {
        const int pin = GPS_RX_PIN >= 0 ? GPS_RX_PIN : prefs.getChar("gpsPin", -1);
        const uint32_t baud = GPS_BAUD ? (uint32_t)GPS_BAUD : prefs.getUInt("gpsBaud", 0);
        if (pin < 0 || !baud) return gpsStartListen(now);
        gpsOpen(pin, baud, now ? now : 1);
        app::gpsStatus(A, false, "starting...");
      }
      gpsPump(now);
      if (nmea.good >= 2) gpsFound(now);
      else if (now - gpsT0 > 2500) gpsStartListen(now);
      break;
    }
    case GPS_LISTEN: {
      if (now - gpsT0 < 1500) break;
      gpsActiveN = 0;
      for (int i = 0; i < GPS_NPINS; i++) {
        detachInterrupt(GPS_PINS[i]);
        pinMode(GPS_PINS[i], INPUT);
        if (gpsEdges[i].count >= 20) gpsActive[gpsActiveN++] = GPS_PINS[i];
      }
      if (!gpsActiveN) {
        app::gpsStatus(A, false, "not found");
        gpsState = GPS_WAIT;
        gpsT0 = now;
      } else {
        gpsStartProbe(now);
      }
      break;
    }
    case GPS_PROBE: {
      gpsPump(now);
      if (nmea.good >= 2) return gpsFound(now);
      if (now - gpsT0 < 1500) break;
      if (!GPS_BAUD && ++gpsBaudIdx < GPS_NBAUDS) return gpsStartProbe(now);   // next speed
      gpsBaudIdx = 0;
      if (++gpsPinIdx < gpsActiveN) return gpsStartProbe(now);                 // next pin
      Serial1.end();
      char msg[24];
      snprintf(msg, sizeof(msg), "G%d: no NMEA", gpsPin);   // something talks there, but not in NMEA
      app::gpsStatus(A, false, msg);
      gpsState = GPS_WAIT;
      gpsT0 = now;
      break;
    }
    case GPS_RUN:
      gpsPump(now);
      if (now - gpsLastGood > 8000) {   // unplugged or switched off
        app::gpsStatus(A, false, "lost");
        gpsStartListen(now);
      }
      break;
    case GPS_WAIT:   // look again every so often, so a receiver can be plugged in later
      if (now - gpsT0 > 8000) gpsStartListen(now);
      break;
  }
}

// ---------------------------------------------------------------- SD card log
//
// Each hunt is written to /wsl/huntNNNN.csv on the microSD card (FAT32): what
// is being hunted, then four rows a second (see wsl_log.h). The card is driven
// by its own task, so a slow write never holds up the screen or the node bus,
// and everything carries on as before when there is no card.
//
// The slot is wired to the ESP32-P4's SDMMC slot 0 and its I/O pins are
// powered from the chip's own regulator, output 4 - the same set-up as in
// M5Stack's board support code for the Tab5.

static constexpr const char* SD_MOUNT = "/sd";
static constexpr int SD_LDO_CHANNEL = 4;

enum LogOp : uint8_t { LOG_OPEN, LOG_LINE, LOG_CLOSE };
struct LogMsg {
  uint8_t op;
  uint16_t gen;   // the mount it was written for; the SD task throws away anything older
  char text[251];
};
static QueueHandle_t logQ;

// Written by the SD task, read by the loop.
static volatile uint8_t sdState = app::SD_NONE;
static volatile uint16_t sdGen = 0;      // counts mounts: a file belongs to one of them
static volatile uint16_t sdFileNo = 0;
static volatile uint32_t sdRows = 0;
static volatile uint32_t sdDropped = 0;  // written by the loop: rows the queue had no room for

static sdmmc_card_t* sdMount(sd_pwr_ctrl_handle_t pwr, bool* unreadable) {
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.slot = SDMMC_HOST_SLOT_0;
  host.max_freq_khz = SDMMC_FREQ_DEFAULT;   // 20 MHz is plenty for a few hundred bytes a second
  host.pwr_ctrl_handle = pwr;

  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 4;
  slot.clk = (gpio_num_t)M5.getPin(m5::pin_name_t::sd_mmc_clk);
  slot.cmd = (gpio_num_t)M5.getPin(m5::pin_name_t::sd_mmc_cmd);
  slot.d0 = (gpio_num_t)M5.getPin(m5::pin_name_t::sd_mmc_d0);
  slot.d1 = (gpio_num_t)M5.getPin(m5::pin_name_t::sd_mmc_d1);
  slot.d2 = (gpio_num_t)M5.getPin(m5::pin_name_t::sd_mmc_d2);
  slot.d3 = (gpio_num_t)M5.getPin(m5::pin_name_t::sd_mmc_d3);
  slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

  esp_vfs_fat_sdmmc_mount_config_t mount = {};
  mount.format_if_mount_failed = false;   // never wipe somebody's card
  mount.max_files = 2;

  sdmmc_card_t* card = nullptr;
  const esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_MOUNT, &host, &slot, &mount, &card);
  *unreadable = err == ESP_FAIL;   // the card answered, but holds no file system we can use
  return err == ESP_OK ? card : nullptr;
}

// "huntNNNN.csv" -> NNNN, any other name -> 0.
static int sdFileNoOf(const char* name) {
  if (strlen(name) != 12 || strncasecmp(name, "hunt", 4) != 0 || strcasecmp(name + 8, ".csv") != 0) return 0;
  int n = 0;
  for (int i = 4; i < 8; i++) {
    if (name[i] < '0' || name[i] > '9') return 0;
    n = n * 10 + (name[i] - '0');
  }
  return n;
}

// The highest huntNNNN.csv already on the card.
static int sdLastFileNo(const char* dir) {
  int last = 0;
  DIR* d = opendir(dir);
  if (!d) return 0;
  while (const dirent* e = readdir(d)) {
    const int n = sdFileNoOf(e->d_name);
    if (n > last) last = n;
  }
  closedir(d);
  return last;
}

// ---------------------------------------------------------------- node firmware on the card
//
// Whenever a card goes in, the SD task looks through its top level and its wsl
// folder for .bin files, checks each one from end to end (wsl::fwScanImage) and
// keeps the newest node firmware for each kind of board in memory - the files
// are a megabyte or so, and the Tab5 has 32 MB to spare. The loop collects the
// result and tells the app. From then on the card itself is not needed.

struct FwSet {              // what one reading of the card found
  app::FwCard card;
  uint8_t* buf[4] = {};     // the memory behind card.chip[k].data
};
static QueueHandle_t fwSetQ;   // SD task -> loop, one deep: the latest reading
static constexpr long FW_FILE_MIN = 0x10000, FW_FILE_MAX = 0x410000;   // nothing smaller or larger is node firmware

static void fwSetFree(FwSet* s) {
  if (!s) return;
  for (uint8_t* b : s->buf) heap_caps_free(b);
  delete s;
}

static void fwPublish(FwSet* s) {
  FwSet* old;
  if (xQueueReceive(fwSetQ, &old, 0) == pdTRUE) fwSetFree(old);   // never collected: superseded
  if (xQueueSend(fwSetQ, &s, 0) != pdTRUE) fwSetFree(s);
}

static void fwScanDir(FwSet& set, const char* dir, int& budget) {
  static char path[300];
  DIR* d = opendir(dir);
  if (!d) return;
  while (budget > 0) {
    const dirent* e = readdir(d);
    if (!e) break;
    const size_t len = strlen(e->d_name);
    if (e->d_type == DT_DIR || e->d_name[0] == '.' || len < 5 || strcasecmp(e->d_name + len - 4, ".bin") != 0) continue;
    snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < FW_FILE_MIN || st.st_size > FW_FILE_MAX) continue;
    budget--;
    // Aligned, and a whole number of sectors long: the card can then be read straight into it.
    const size_t size = (size_t)st.st_size;
    uint8_t* buf = (uint8_t*)heap_caps_aligned_alloc(64, (size + 511) & ~(size_t)511, MALLOC_CAP_SPIRAM);
    if (!buf) continue;
    size_t got = 0;
    const int fd = open(path, O_RDONLY);
    if (fd >= 0) {
      while (got < size) {
        const ssize_t n = read(fd, buf + got, std::min(size - got, (size_t)32768));
        if (n <= 0) break;
        got += (size_t)n;
      }
      close(fd);
    }
    wsl::FwFileInfo info;
    if (got == size) wsl::fwScanImage(buf, size, info);
    else info.why = wsl::FW_FILE_DAMAGED;   // could not be read to the end
    if (app::fwCardAdd(set.card, e->d_name, info, buf + info.start)) {
      heap_caps_free(set.buf[info.chip & 3]);   // an older file for the same kind of board
      set.buf[info.chip & 3] = buf;
    } else {
      heap_caps_free(buf);
    }
    vTaskDelay(1);
  }
  closedir(d);
}

static void fwScanCard(const char* wslDir) {
  FwSet* set = new FwSet;
  int budget = 40;   // files looked into: a card full of other people's .bin files must not take all day
  fwScanDir(*set, SD_MOUNT, budget);
  fwScanDir(*set, wslDir, budget);
  fwPublish(set);
}

static void sdTask(void*) {
  static LogMsg m;
  static char path[40];
  char dir[16];
  snprintf(dir, sizeof(dir), "%s/wsl", SD_MOUNT);

  sd_pwr_ctrl_handle_t pwr = nullptr;
  sd_pwr_ctrl_ldo_config_t ldo = {};
  ldo.ldo_chan_id = SD_LDO_CHANNEL;
  if (sd_pwr_ctrl_new_on_chip_ldo(&ldo, &pwr) != ESP_OK) pwr = nullptr;

  sdmmc_card_t* card = nullptr;
  FILE* f = nullptr;
  int fileNo = 0;
  bool dirty = false;      // rows written since the last sync
  bool refusing = false;   // the card is in, but will not take data (full, locked or faulty)
  uint32_t lastSync = 0, lastCheck = 0;

  for (;;) {
    if (!card) {
      bool unreadable = false;
      card = sdMount(pwr, &unreadable);
      if (card && mkdir(dir, 0775) != 0) {   // "already there" is fine, anything else is not
        struct stat st;
        if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
          esp_vfs_fat_sdcard_unmount(SD_MOUNT, card);
          card = nullptr;
          unreadable = true;
        }
      }
      if (!card) {
        sdState = unreadable ? app::SD_UNREADABLE : app::SD_NONE;
        while (xQueueReceive(logQ, &m, 0) == pdTRUE) {}   // nowhere to put these
        vTaskDelay(pdMS_TO_TICKS(3000));
        continue;
      }
      fileNo = sdLastFileNo(dir);
      refusing = false;
      sdGen = sdGen + 1;   // before the state: whoever sees "ready" also sees the new number
      sdState = app::SD_READY;
      fwScanCard(dir);     // any new firmware for the nodes on it?
      lastCheck = millis();
    }

    bool ok = true;
    if (xQueueReceive(logQ, &m, pdMS_TO_TICKS(500)) == pdTRUE && m.gen == sdGen && !refusing) {
      switch (m.op) {
        case LOG_OPEN:
          if (f) fclose(f);
          fileNo = fileNo >= 9999 ? 1 : fileNo + 1;
          snprintf(path, sizeof(path), "%s/hunt%04d.csv", dir, fileNo);
          f = fopen(path, "w");
          if (f) setvbuf(f, nullptr, _IOFBF, 2048);
          // Straight through to the card, so one that is full or locked shows
          // itself now and not two seconds into the hunt.
          ok = f && fputs(wsl::logHeader(), f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
          if (ok) {
            sdFileNo = (uint16_t)fileNo;
            sdRows = 0;
            sdState = app::SD_LOGGING;
            dirty = false;
            lastSync = millis();
          } else if (f) {   // leave no empty file behind
            fclose(f);
            f = nullptr;
            remove(path);
          }
          break;
        case LOG_LINE:
          if (!f) break;
          ok = fputs(m.text, f) >= 0;
          if (ok && m.text[0] != '#') sdRows = sdRows + 1;
          dirty = true;
          break;
        case LOG_CLOSE:
          if (!f) break;
          ok = fclose(f) == 0;
          f = nullptr;
          dirty = false;
          sdState = app::SD_READY;
          break;
      }
    }

    const uint32_t now = millis();
    if (ok && f && dirty && now - lastSync >= 2000) {   // at most two seconds are lost if the power goes
      ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
      lastSync = now;
      dirty = false;
    }
    if (ok && !dirty && now - lastCheck >= 3000) {   // nothing being written: is the card still there?
      lastCheck = now;
      ok = sdmmc_get_status(card) == ESP_OK;
    }
    if (!ok) {
      if (f) fclose(f);
      f = nullptr;
      dirty = false;
      if (sdmmc_get_status(card) == ESP_OK) {
        // Still there, so it is the writing that failed. Trying again would only
        // litter the card with empty files: wait for it to be taken out.
        refusing = true;
        sdState = app::SD_FULL;
      } else {   // pulled out: let go of it and look for the next one
        esp_vfs_fat_sdcard_unmount(SD_MOUNT, card);
        card = nullptr;
        sdState = app::SD_NONE;
        fwPublish(new FwSet);   // and of the node firmware that was on it
        vTaskDelay(pdMS_TO_TICKS(1000));
      }
    }
  }
}

static bool logSend(LogOp op, uint16_t gen, const char* text) {
  static LogMsg m;
  m.op = op;
  m.gen = gen;
  snprintf(m.text, sizeof(m.text), "%s", text ? text : "");
  return xQueueSend(logQ, &m, 0) == pdTRUE;
}

// Called from the loop: starts a file for each target, feeds it while the
// nodes are tracking, and closes it when the hunt is over.
static void logLoop(uint32_t now) {
  static bool open = false;
  static uint16_t openGen = 0;
  static uint8_t openMac[6];
  static char lastCtx[sizeof(LogMsg::text)];
  static uint32_t lastRow = 0;
  static size_t loggedReadings = 0;
  static char line[sizeof(LogMsg::text)];

  const uint8_t state = sdState;   // state first, then the mount number (the SD task sets them the other way round)
  const uint16_t gen = sdGen;
  const bool mounted = state == app::SD_READY || state == app::SD_LOGGING;

  app::SdCard sd;
  sd.state = (app::SdState)state;
  sd.fileNo = sdFileNo;
  sd.rows = sdRows;
  sd.dropped = sdDropped;
  app::sdStatus(A, sd, now);

  if (open && (gen != openGen || !mounted)) open = false;   // that card is gone, and the file with it
  if (open && (!A.hasTarget || memcmp(openMac, A.target, 6) != 0)) {
    if (!logSend(LOG_CLOSE, openGen, nullptr)) return;   // no room: close it next time round, and add nothing meanwhile
    open = false;
  }
  if (!open) {
    if (!A.hasTarget || !mounted || !app::tracking(A)) return;
    if (!logSend(LOG_OPEN, gen, nullptr)) return;
    open = true;
    openGen = gen;
    memcpy(openMac, A.target, 6);
    lastCtx[0] = 0;
    loggedReadings = 0;
    lastRow = 0;
    sdDropped = 0;
  }
  if (!app::tracking(A) || (lastRow && now - lastRow < 250)) return;
  lastRow = now ? now : 1;

  // What is being hunted and how the antennas are set, again whenever it changes.
  app::logContext(A, line, sizeof(line));
  if (strcmp(line, lastCtx) != 0) {
    if (!logSend(LOG_LINE, openGen, line)) return;
    memcpy(lastCtx, line, sizeof(lastCtx));
  }
  // Tapped map readings are single events, so each gets a line of its own.
  if (!A.surveyGps) {
    if (A.survey.size() < loggedReadings) {
      snprintf(line, sizeof(line), "# readings cut back to %u\n", (unsigned)A.survey.size());
      if (logSend(LOG_LINE, openGen, line)) loggedReadings = A.survey.size();
    }
    while (loggedReadings < A.survey.size()) {
      const wsl::MapPoint& p = A.survey[loggedReadings];
      snprintf(line, sizeof(line), "# reading %u x=%.2f y=%.2f rssi=%.1f\n", (unsigned)loggedReadings + 1, p.x, p.y,
               p.rssi);
      if (!logSend(LOG_LINE, openGen, line)) break;
      loggedReadings++;
    }
  } else {
    loggedReadings = A.survey.size();
  }

  wsl::LogRow row;
  app::logRow(A, now, row);
  if (!wsl::logLine(line, sizeof(line), row) || !logSend(LOG_LINE, openGen, line)) sdDropped = sdDropped + 1;
}

// ---------------------------------------------------------------- settings

struct Saved {
  uint32_t magic;
  float cal[WSL_MAX_NODES], angle[WSL_MAX_NODES], mx[WSL_MAX_NODES], my[WSL_MAX_NODES];
  float nExp, mapSize;
  uint8_t mute, anglesCustom, useGps, originSet, ringN, remotes, flip, hideUnnamed;
  double lat0, lon0;
};
static constexpr uint32_t SAVED_MAGIC = 0x57534C33;   // "WSL3"

static void loadPrefs() {
  Saved s;
  if (prefs.getBytes("cfg", &s, sizeof(s)) != sizeof(s) || s.magic != SAVED_MAGIC) return;
  for (int i = 0; i < WSL_MAX_NODES; i++) {
    A.nodes[i].cal = s.cal[i];
    A.nodes[i].angle = s.angle[i];
    A.nodes[i].mx = s.mx[i];
    A.nodes[i].my = s.my[i];
  }
  A.nExp = s.nExp;
  A.mapSize = s.mapSize;
  A.mute = s.mute;
  A.anglesCustom = s.anglesCustom;
  A.useGps = s.useGps;
  A.originSet = s.originSet;
  A.ringN = s.ringN <= WSL_MAX_WIRED ? s.ringN : 0;
  A.remotes = s.remotes;
  A.flip = (s.flip != 0) != (SCREEN_FLIP != 0);   // stored as "not this build's default"
  A.hideUnnamed = s.hideUnnamed == 1;             // (this byte was a spare 0 before)
  A.lat0 = s.lat0;
  A.lon0 = s.lon0;
}

static void savePrefs() {
  Saved s = {};
  s.magic = SAVED_MAGIC;
  for (int i = 0; i < WSL_MAX_NODES; i++) {
    s.cal[i] = A.nodes[i].cal;
    s.angle[i] = A.nodes[i].angle;
    s.mx[i] = A.nodes[i].mx;
    s.my[i] = A.nodes[i].my;
  }
  s.nExp = A.nExp;
  s.mapSize = A.mapSize;
  s.mute = A.mute;
  s.anglesCustom = A.anglesCustom;
  s.useGps = A.useGps;
  s.originSet = A.originSet;
  s.ringN = A.ringN;
  s.remotes = A.remotes;
  s.flip = A.flip != (SCREEN_FLIP != 0);
  s.hideUnnamed = A.hideUnnamed;
  s.lat0 = A.lat0;
  s.lon0 = A.lon0;
  prefs.putBytes("cfg", &s, sizeof(s));
}

// ---------------------------------------------------------------- main

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  // Library error messages go out of a 115200 baud serial port that nobody
  // reads, and whoever prints them waits for it: the I2C driver alone would
  // stall the loop for a good part of every second reporting empty addresses.
  esp_log_level_set("*", ESP_LOG_NONE);
  M5.Display.setBrightness(180);
  M5.Speaker.setVolume(96);

  // Port A (Grove): 5 V out for the nodes, I2C master on SDA=G53 / SCL=G54.
  M5.Power.setExtOutput(true, m5::ext_PA);
  Wire.setBufferSize(std::max(sizeof(WslDevResp), (size_t)WSL_FW_FRAME_MAX) + 8);
  Wire.begin((int)M5.Ex_I2C.getSDA(), (int)M5.Ex_I2C.getSCL(), I2C_FREQ);
  Wire.setTimeOut(I2C_TIMEOUT_MS);

  prefs.begin("wsl", false);
  A.flip = SCREEN_FLIP;
  loadPrefs();

  logQ = xQueueCreate(24, sizeof(LogMsg));
  fwSetQ = xQueueCreate(1, sizeof(FwSet*));
  xTaskCreatePinnedToCore(sdTask, "sd", 12288, nullptr, 1, nullptr, 0);
  setupScreen();   // last: starts the touch task
}

// How often each screen is redrawn when nobody is touching it.
static uint32_t framePeriodMs() {
  if (app::fwBusy(A)) return 400;   // a progress bar: the bus has better things to do than wait for the screen
  switch (A.screen) {
    case app::SCR_HUNT: return 50;
    case app::SCR_MAP: return 100;
    case app::SCR_SCAN: return 150;
    default: return 200;
  }
}

void loop() {
  static uint32_t lastDiscover = 0, lastPoll = 0, lastDraw = 0, lastBeep = 0, dirtySince = 0;
  static uint32_t statSince = 0, busUs = 0, frames = 0;
  uint32_t now = millis();

  // What the SD task found on a card just put in (or that the card is gone).
  // Not taken up while an update is running: that one is still reading the old files.
  static FwSet* fwSet = nullptr;
  FwSet* fwNext;
  if (!app::fwBusy(A) && xQueueReceive(fwSetQ, &fwNext, 0) == pdTRUE) {
    app::fwCard(A, fwNext->card);
    fwSetFree(fwSet);
    fwSet = fwNext;
  }

  const uint32_t bus0 = micros();
  const bool trk = app::tracking(A);
  if (busStuck && now - busStuckAt >= 2000) busStuck = false;
  if (radioHoldUntil && (int32_t)(now - radioHoldUntil) >= 0) radioHoldUntil = 0;
  const bool busOk = !busStuck && !radioHoldUntil;
  static bool fwWas = false;
  const bool fwNow = app::fwBusy(A);
  if (fwNow != fwWas) {   // an update begins or is over: its long frames need a longer leash
    fwWas = fwNow;
    Wire.setTimeOut(fwNow ? I2C_TIMEOUT_FW_MS : I2C_TIMEOUT_MS);
    if (!fwNow) {
      Wire.setClock(I2C_FREQ);
      lastDiscover = now - 500;   // give a node that has just restarted half a second, then see who is there
    }
  }
  if (!busOk) {
    // wait it out
  } else if (fwNow) {
    // The bus belongs to the update: one node is sent its firmware, nobody else is talked to.
    do {
      app::fwStep(A, nodeBus, millis());
      delay(1);
    } while (app::fwBusy(A) && millis() - now < 50);
  } else if (now - lastDiscover >= 1000 || lastDiscover == 0) {
    lastDiscover = now;
    discover(now);
  } else {   // target, channel or mode changed: tell the nodes right away
    WslModeArgs want;
    app::desiredMode(A, false, want);
    if (memcmp(&want, &sentMode, sizeof(want)) != 0) sendModeAll(now);
  }

  if (busOk && !fwNow && !radioHoldUntil && now - lastPoll >= (trk ? 100u : 120u)) {   // (the hold may have just begun)
    lastPoll = now;
    if (trk) pollTrack(now);
    else pollScan(now);
  }
  busUs += micros() - bus0;

  now = millis();
  gpsLoop(now);

  bool touched = false;
  TouchEvt e;
  while (xQueueReceive(touchQ, &e, 0) == pdTRUE) {
    app::touch(A, e.down, e.x, e.y, now);
    if (!e.down || A.tMoved) touched = true;   // a finger merely landing changes nothing on screen
    if (!e.down) break;   // a tap can change the screen: draw it before taking the next one
  }
  app::tick(A, now);
  if (A.flip != flipApplied) setFlip(A.flip);

  const int pct = battPct;
  A.batt.known = pct >= 0;
  A.batt.percent = (uint8_t)(pct < 0 ? 0 : pct > 100 ? 100 : pct);
  A.batt.charging = battCharging;
  logLoop(now);

  if (touched || now - lastDraw >= framePeriodMs()) {
    lastDraw = now;
    const uint32_t t0 = micros();
    uint32_t t1;
    if (useCanvas) {
      app::draw(A, canvas, now);
      t1 = micros();
      pushCanvas();
    } else {
      M5.Display.startWrite();
      app::draw(A, M5.Display, now);
      M5.Display.endWrite();
      t1 = micros();
    }
    A.perf.drawMs = (uint16_t)((t1 - t0 + 500) / 1000);
    A.perf.pushMs = (uint16_t)((micros() - t1 + 500) / 1000);
    frames++;
  }

  if (now - statSince >= 1000) {   // figures for the Nodes screen
    const uint32_t span = now - statSince;
    A.perf.fps = (uint16_t)((frames * 1000 + span / 2) / span);
    A.perf.busPct = (uint16_t)(busUs / (span * 10));
    statSince = now;
    busUs = frames = 0;
  }

  int freq = 0;
  const int interval = app::beepIntervalMs(A, &freq);
  if (interval && now - lastBeep >= (uint32_t)interval) {
    lastBeep = now;
    M5.Speaker.tone(freq, 40);
  }

  if (A.prefsDirty) {   // debounce flash writes
    if (!dirtySince) dirtySince = now;
    if (now - dirtySince > 2000 && !A.tDown) {
      savePrefs();
      A.prefsDirty = false;
      dirtySince = 0;
    }
  }
  delay(1);
}
