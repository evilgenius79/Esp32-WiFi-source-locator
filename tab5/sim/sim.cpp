// PC preview of the Tab5 screens: feeds the app synthetic nodes/devices and
// writes each screen to a .ppm image. See sim/build.sh.
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "../src/app.h"
#include "fw_fake.h"

static lgfx::LGFX_Sprite canvas;
static std::mt19937 rng(3);

static void shot(app::App& a, uint32_t now, const char* name) {
  app::draw(a, canvas, now);
  char path[256];
  snprintf(path, sizeof(path), "%s.ppm", name);
  FILE* f = fopen(path, "wb");
  fprintf(f, "P6\n%d %d\n255\n", app::SCREEN_W, app::SCREEN_H);
  const uint16_t* px = (const uint16_t*)canvas.getBuffer();   // RGB565, byte-swapped
  for (int i = 0; i < app::SCREEN_W * app::SCREEN_H; i++) {
    const uint16_t v = (uint16_t)((px[i] >> 8) | (px[i] << 8));
    fputc(((v >> 11) & 31) * 255 / 31, f);
    fputc(((v >> 5) & 63) * 255 / 63, f);
    fputc((v & 31) * 255 / 31, f);
  }
  fclose(f);
  printf("wrote %s\n", path);
}

static void tap(app::App& a, int x, int y, uint32_t now) {
  app::draw(a, canvas, now);   // buttons exist once they have been drawn
  app::touch(a, true, x, y, now);
  app::touch(a, false, x, y, now);
}

static float antennaDb(float off) { return -15.0f * (1 - 0.5f * (1 + cosf(wsl::deg2rad(off)))); }

// A Tab5 with four nodes, a GPS receiver, one access point picked, on the Map tab.
static void gpsMapSetup(app::App& b, uint32_t& t) {
  for (int i = 0; i < 4; i++) app::nodePresence(b, i, true, WSL_CHIP_C3, t);
  app::gpsStatus(b, true, "G7 @ 460800");
  b.batt.known = true;
  b.batt.percent = 44;
  WslDevEntry e = {};
  const uint8_t mac[6] = {0x3C, 0x71, 0xBF, 0x10, 0x20, 0x30};
  memcpy(e.mac, mac, 6);
  e.channel = 11;
  e.kind = WSL_KIND_AP | WSL_KIND_HAS_SSID;
  e.rssi = -60;
  app::mergeDevice(b, 0, e, t);
  app::setSsid(b, mac, "Workshop", 8);
  t += 2000;
  app::tick(b, t);
  tap(b, 400, 136 + 20, t);                 // select it
  tap(b, 1280 - 248 + 50, 720 - 60, t);     // Map
}

// 0.2 s of that walk: a GPS fix at x east, y north (metres), and the level the four antennas hear.
static void gpsMapStep(app::App& b, wsl::NmeaParser& parser, uint32_t t, float x, float y, float courseDeg, float level) {
  double lat, lon;
  wsl::localToGeo(x, y, 47.6205, -122.3493, lat, lon);
  const double alat = fabs(lat), alon = fabs(lon);
  char body[2][160];
  snprintf(body[0], sizeof(body[0]), "GNGGA,120000.00,%02d%010.7f,%c,%03d%010.7f,%c,1,17,0.9,56.0,M,-18.0,M,,",
           (int)alat, (alat - (int)alat) * 60, lat >= 0 ? 'N' : 'S', (int)alon, (alon - (int)alon) * 60,
           lon >= 0 ? 'E' : 'W');
  snprintf(body[1], sizeof(body[1]), "GNRMC,120000.00,A,%02d%010.7f,%c,%03d%010.7f,%c,2.53,%05.1f,221126,,,A",
           (int)alat, (alat - (int)alat) * 60, lat >= 0 ? 'N' : 'S', (int)alon, (alon - (int)alon) * 60,
           lon >= 0 ? 'E' : 'W', (double)courseDeg);
  for (auto& s : body) {
    uint8_t sum = 0;
    for (const char* p = s; *p; p++) sum ^= (uint8_t)*p;
    char text[400];
    snprintf(text, sizeof(text), "$%s*%02X\r\n", s, sum);
    for (const char* p = text; *p; p++)
      if (parser.feed(*p) != wsl::NmeaParser::NONE) app::gpsUpdate(b, parser.fix, t);
  }
  for (int half = 0; half < 2; half++) {
    for (int n = 0; n < 4; n++) app::feedTrack(b, n, 3, 3 * (int)lroundf(level - 4.0f * n), t + half * 100);
    app::tick(b, t + half * 100);
  }
}

// --- new firmware for the nodes: the bus and the nodes are the stand-ins from test/fw_fake.h

// What the Tab5 does once a second: ask each node that can say so what it
// runs, and pass on what the app has to say to that.
static void askVersions(app::App& u, fake::Bus& bus) {
  for (int i = 0; i < WSL_MAX_WIRED; i++) {
    WslFwResp r;
    if (!u.nodes[i].present || !(u.nodes[i].caps & WSL_FLAG_CAN_UPDATE) || u.nodes[i].fwKnown || !bus.status((uint8_t)i, r))
      continue;
    uint8_t f[2] = {app::nodeFirmware(u, i, r), 0};
    f[1] = wsl_crc8(f, 1);
    if (f[0]) bus.send((uint8_t)i, f, 2);
  }
}

// Runs an update that has been started until it is over, with time passing as
// it roughly would on the real bus. `at`: take a picture when this node is that far.
static void runUpdate(app::App& u, fake::Bus& bus, uint32_t& t, int atNode = -1, float atPart = 0, const char* name = nullptr,
                      int stopAtNode = -1) {
  bool taken = false;
  while (app::fwBusy(u)) {
    const double wire = bus.wireMs;
    const uint32_t asks = bus.asks;
    bus.tick(t);
    app::fwStep(u, bus, t);
    t += 1 + (uint32_t)(bus.wireMs - wire) + 2 * (bus.asks - asks);   // the wire time, and the pause before each answer
    if (atNode >= 0 && u.fw.cur == atNode && !taken && u.fw.tx.size && u.fw.tx.sent >= atPart * u.fw.tx.size) {
      taken = true;
      if (name) shot(u, t, name);
      if (stopAtNode == atNode) {
        tap(u, 1122, 670, t);   // Stop
        if (!u.fw.stopping) printf("FAIL: the Stop button did not stop the update\n");
      }
    }
  }
  for (int k = 0; k < 3000; k++) bus.tick(t += 1);   // let whoever is restarting come back
}

static app::FwCard cardWith(const std::vector<uint8_t>& file, const char* name) {
  app::FwCard c;
  wsl::FwFileInfo info;
  wsl::fwScanImage(file.data(), file.size(), info);
  app::fwCardAdd(c, name, info, file.data() + info.start);
  return c;
}

static int testUpdates(const char* out) {
  int rc = 0;
  char name[256];
  const auto fail = [&](const char* what) {
    printf("FAIL: %s\n", what);
    rc = 1;
  };
  const std::vector<uint8_t> c3v4 = fake::makeImage(WSL_CHIP_C3, 4, 1100000, 1);
  const std::vector<uint8_t> c3v5 = fake::makeImage(WSL_CHIP_C3, 5, 1104000, 2);
  const std::vector<uint8_t> c3v3 = fake::makeImage(WSL_CHIP_C3, 3, 1000000, 3, wsl::FW_ROLE_WIRED, false);   // no tag: from before updates
  const std::vector<uint8_t> s3v4 = fake::makeImage(WSL_CHIP_S3, 4, 1000000, 4);

  // --- six XIAO C3 on version 4, and a card with version 5
  {
    app::App u;
    uint32_t t = 1000;
    u.batt.known = true;
    u.batt.percent = 81;
    app::SdCard sd;
    sd.state = app::SD_READY;
    app::sdStatus(u, sd, t);
    fake::Bus bus;
    std::vector<std::unique_ptr<fake::Node>> nodes;
    for (int i = 0; i < 6; i++) {
      nodes.emplace_back(new fake::Node(WSL_CHIP_C3, c3v4));
      bus.nodes[i] = nodes[i].get();
      app::nodePresence(u, i, true, WSL_CHIP_C3, t);
      u.nodes[i].caps = WSL_FLAG_CAN_BLE | WSL_FLAG_CAN_UPDATE;
    }
    askVersions(u, bus);
    app::tick(u, t += 200);
    if (u.fw.dialog != app::FWD_NONE) fail("an update was offered with no card read");
    tap(u, 8 + 3 * 168 + 80, 30, t);   // Nodes tab: versions shown, nothing to update
    snprintf(name, sizeof(name), "%s/14_nodes_versions", out);
    shot(u, t, name);
    tap(u, 1140, 664, t += 2000);      // "Update nodes" with nothing on the card: says what to do
    if (u.fw.dialog != app::FWD_OFFER) fail("the Update nodes button did not open the dialog");
    snprintf(name, sizeof(name), "%s/15_update_no_file", out);
    shot(u, t, name);
    tap(u, 1122, 670, t += 1000);      // Close
    if (u.fw.dialog != app::FWD_NONE) fail("the dialog did not close");

    // The same version on the card: not offered by itself, but can be sent on request.
    app::fwCard(u, cardWith(c3v4, "node-update-xiao-c3-v4.bin"));
    app::tick(u, t += 3000);
    if (u.fw.dialog != app::FWD_NONE) fail("an update to the version the nodes already run was offered");
    tap(u, 1140, 664, t += 200);
    snprintf(name, sizeof(name), "%s/16_update_same_version", out);
    shot(u, t, name);
    tap(u, 1122, 670, t += 1000);      // Close

    // A newer one: offered as soon as the card has been read, but not in the middle of a tap.
    app::fwCard(u, cardWith(c3v5, "node-update-xiao-c3-v5.bin"));
    app::tick(u, t += 200);
    if (u.fw.dialog != app::FWD_NONE) fail("the offer came up right after a tap");
    app::tick(u, t += 2000);
    if (u.fw.dialog != app::FWD_OFFER) fail("a newer version on the card was not offered");
    snprintf(name, sizeof(name), "%s/17_update_offer", out);
    shot(u, t, name);
    tap(u, 198, 670, t);               // too soon after it appeared: must not count
    if (u.fw.dialog != app::FWD_OFFER) fail("a tap that was on its way before the offer appeared was taken for an answer");
    tap(u, 1122, 670, t += 1000);      // Not now
    app::tick(u, t += 5000);
    if (u.fw.dialog != app::FWD_NONE) fail("the offer came back after 'Not now'");
    tap(u, 1140, 664, t += 200);       // ...but the button brings it back
    tap(u, 198, 670, t += 1000);       // Update 6 nodes
    if (!app::fwBusy(u)) fail("the update did not start");
    snprintf(name, sizeof(name), "%s/18_update_running", out);
    const uint32_t t0 = t;
    runUpdate(u, bus, t, 2, 0.43f, name);
    printf("update: 6 nodes, %u bytes each, %u s of simulated time at %u kHz, %u pieces repeated\n", (unsigned)c3v5.size(),
           (unsigned)((u.fw.endMs - t0) / 1000), (unsigned)(wsl::FwSender::speedOf(0) / 1000), (unsigned)u.fw.tx.errors);
    snprintf(name, sizeof(name), "%s/19_update_done", out);
    shot(u, t, name);
    int updated = 0;
    for (auto& n : nodes) updated += n->version == 5 && !n->trial;
    if (u.fw.dialog != app::FWD_RESULT || updated != 6 || bus.hz != 100000) fail("six nodes were not all updated");
    tap(u, 1122, 670, t += 1000);      // Close
    askVersions(u, bus);
    app::tick(u, t += 3000);
    if (u.fw.dialog != app::FWD_NONE) fail("an update was offered again right after it was done");
    snprintf(name, sizeof(name), "%s/20_nodes_after_update", out);
    shot(u, t, name);
    for (int i = 0; i < 6; i++)
      if (!u.nodes[i].fwKnown || u.nodes[i].fwVersion != 5) fail("a node does not show its new version");
  }

  // --- a mixed bag: an old node, a board with no file, firmware that does not start, poor wiring
  {
    app::App u;
    uint32_t t = 1000;
    app::SdCard sd;
    sd.state = app::SD_READY;
    app::sdStatus(u, sd, t);
    fake::Bus bus;
    bus.maxHz = 200000;
    bus.loss = 0.02;
    std::vector<std::unique_ptr<fake::Node>> nodes;
    for (int i = 0; i < 6; i++) {
      const bool s3 = i == 3;
      nodes.emplace_back(new fake::Node(s3 ? WSL_CHIP_S3 : WSL_CHIP_C3, s3 ? s3v4 : c3v4));
      bus.nodes[i] = nodes[i].get();
      app::nodePresence(u, i, true, s3 ? WSL_CHIP_S3 : WSL_CHIP_C3, t);
      u.nodes[i].caps = WSL_FLAG_CAN_BLE | WSL_FLAG_CAN_UPDATE;
    }
    nodes[1]->canUpdate = false;        // still on version 3
    u.nodes[1].caps = WSL_FLAG_CAN_BLE;
    nodes[4]->nextFirmwareDead = true;  // what it is sent will not start properly
    askVersions(u, bus);
    app::FwCard card = cardWith(c3v5, "node-update-xiao-c3-v5.bin");
    wsl::FwFileInfo info;
    wsl::fwScanImage(c3v3.data(), c3v3.size(), info);
    app::fwCardAdd(card, "node0-xiao-c3-one-edge-v3.bin", info, c3v3.data());
    app::fwCard(u, card);
    app::tick(u, t += 2000);
    snprintf(name, sizeof(name), "%s/21_update_offer_mixed", out);
    shot(u, t, name);
    if (u.fw.dialog != app::FWD_OFFER) fail("the update was not offered to a mixed set of nodes");
    tap(u, 198, 670, t += 1000);        // Update 4 nodes
    snprintf(name, sizeof(name), "%s/22_update_running_slow", out);
    runUpdate(u, bus, t, 2, 0.6f, name);
    snprintf(name, sizeof(name), "%s/23_update_result_mixed", out);
    shot(u, t, name);
    if (u.fw.state[0] != app::FWN_OK || u.fw.state[1] != app::FWN_OLD || u.fw.state[3] != app::FWN_NO_FILE ||
        u.fw.state[4] != app::FWN_FAILED || u.fw.why[4] != wsl::FW_WHY_OLD || u.fw.state[5] != app::FWN_OK)
      fail("the mixed update did not end as expected");
    if (nodes[4]->version != 4 || nodes[1]->begins || nodes[3]->begins) fail("a node that should have been left alone was not");
    tap(u, 198, 670, t += 1000);        // Try those again: this time it starts
    if (!app::fwBusy(u)) fail("'Try those again' did not start anything");
    runUpdate(u, bus, t);
    if (u.fw.state[4] != app::FWN_OK || nodes[4]->version != 5 || nodes[0]->begins != 1) fail("trying a failed node again did not work");
    snprintf(name, sizeof(name), "%s/24_update_retried", out);
    shot(u, t, name);
  }

  // --- stopping half way, and a card that goes while the update runs
  {
    app::App u;
    uint32_t t = 1000;
    fake::Bus bus;
    std::vector<std::unique_ptr<fake::Node>> nodes;
    for (int i = 0; i < 3; i++) {
      nodes.emplace_back(new fake::Node(WSL_CHIP_C3, c3v4));
      bus.nodes[i] = nodes[i].get();
      app::nodePresence(u, i, true, WSL_CHIP_C3, t);
      u.nodes[i].caps = WSL_FLAG_CAN_UPDATE;
    }
    askVersions(u, bus);
    app::fwCard(u, cardWith(c3v5, "node-update-xiao-c3-v5.bin"));
    app::tick(u, t += 2000);
    tap(u, 198, 670, t += 1000);
    runUpdate(u, bus, t, 1, 0.3f, nullptr, 1);
    snprintf(name, sizeof(name), "%s/25_update_stopped", out);
    shot(u, t, name);
    if (u.fw.state[0] != app::FWN_OK || u.fw.state[1] != app::FWN_FAILED || u.fw.why[1] != wsl::FW_WHY_STOPPED ||
        u.fw.state[2] != app::FWN_NOT_SENT)
      fail("stopping did not leave the nodes as it should");
    if (nodes[1]->version != 4 || nodes[2]->begins || nodes[1]->rx->busy() || bus.hz != 100000)
      fail("a stopped update left a node or the bus in the middle of things");
    tap(u, 1122, 670, t += 1000);       // Close
    if (u.fw.dialog != app::FWD_NONE) fail("the result of a stopped update did not close");
  }

  // --- loose ends, tidied up by the once-a-second round of questions
  {
    // Stopped while the node was off the bus making room: it never heard the stop.
    app::App u;
    uint32_t t = 1000;
    fake::Bus bus;
    fake::Node n0(WSL_CHIP_C3, c3v4);
    bus.nodes[0] = &n0;
    app::nodePresence(u, 0, true, WSL_CHIP_C3, t);
    u.nodes[0].caps = WSL_FLAG_CAN_UPDATE;
    askVersions(u, bus);
    app::fwCard(u, cardWith(c3v5, "node-update-xiao-c3-v5.bin"));
    app::tick(u, t += 2000);
    tap(u, 198, 670, t += 1000);        // Update 1 node
    while (app::fwBusy(u) && !(n0.begins && !n0.up)) {
      bus.tick(t);
      app::fwStep(u, bus, t);
      t += 1;
    }
    tap(u, 1122, 670, t);               // Stop
    runUpdate(u, bus, t);
    if (u.fw.state[0] != app::FWN_FAILED || u.fw.why[0] != wsl::FW_WHY_STOPPED) fail("stopping during the first seconds did not stop");
    if (!n0.rx->busy() || n0.restarts) fail("the node heard a stop it could not have heard");
    askVersions(u, bus);                // finds it waiting for firmware nobody is sending, and says so
    if (u.nodes[0].fwKnown) fail("a node in the middle of an update was taken at its word");
    for (int k = 0; k < 3000; k++) bus.tick(t += 1);
    if (n0.rx->busy() || n0.restarts != 1 || n0.version != 4) fail("a node left waiting was not sent back to work");
    askVersions(u, bus);
    if (!u.nodes[0].fwKnown || u.nodes[0].fwVersion != 4) fail("a node sent back to work does not show its version");

    // New firmware on trial, and no update around to tell it to stay (the Tab5 was restarted, say).
    fake::Node n1(WSL_CHIP_C3, c3v5);
    n1.trial = true;
    n1.bootAt = t;
    bus.nodes[1] = &n1;
    app::nodePresence(u, 1, true, WSL_CHIP_C3, t);
    u.nodes[1].caps = WSL_FLAG_CAN_UPDATE;
    askVersions(u, bus);
    if (u.nodes[1].fwKnown) fail("a node on trial was listed before it was told to stay");
    for (int k = 0; k < 500; k++) bus.tick(t += 1);
    if (n1.trial) fail("a node on trial was not told to stay");
    askVersions(u, bus);
    for (int k = 0; k < 45000; k++) bus.tick(t += 1);
    if (!u.nodes[1].fwKnown || u.nodes[1].fwVersion != 5 || n1.version != 5 || n1.restarts) fail("a node told to stay did not stay");
  }

  // --- not while hunting, and only nodes that are old: nothing to send, but an explanation
  {
    app::App u;
    uint32_t t = 1000;
    fake::Bus bus;
    fake::Node n0(WSL_CHIP_C3, c3v4);
    bus.nodes[0] = &n0;
    app::nodePresence(u, 0, true, WSL_CHIP_C3, t);
    u.nodes[0].caps = WSL_FLAG_CAN_UPDATE;
    askVersions(u, bus);
    WslDevEntry e = {};
    e.mac[0] = 0x3C;
    e.channel = 6;
    e.kind = WSL_KIND_AP;
    e.rssi = -50;
    app::mergeDevice(u, 0, e, t);
    app::tick(u, t += 2000);
    tap(u, 400, 136 + 20, t);                  // pick it
    tap(u, 1280 - 496 + 50, 720 - 60, t);      // Hunt
    app::fwCard(u, cardWith(c3v5, "node-update-xiao-c3-v5.bin"));
    app::tick(u, t += 5000);
    if (!app::tracking(u) || u.fw.dialog != app::FWD_NONE) fail("an update was offered in the middle of a hunt");
    tap(u, 8 + 80, 30, t += 100);              // back to Scan
    app::tick(u, t += 2000);
    if (u.fw.dialog != app::FWD_OFFER) fail("the update was not offered once the hunt was over");

    app::App w;
    for (int i = 0; i < 6; i++) {
      app::nodePresence(w, i, true, WSL_CHIP_C3, t);
      w.nodes[i].caps = WSL_FLAG_CAN_BLE;
    }
    app::fwCard(w, cardWith(c3v5, "node-update-xiao-c3-v5.bin"));
    app::tick(w, t += 2000);
    if (w.fw.dialog != app::FWD_NONE) fail("an update was offered to nodes that cannot take one");
    tap(w, 8 + 3 * 168 + 80, 30, t);
    tap(w, 1140, 664, t += 2000);
    snprintf(name, sizeof(name), "%s/26_update_old_nodes", out);
    shot(w, t, name);
  }
  return rc;
}

int main(int argc, char** argv) {
  const char* out = argc > 1 ? argv[1] : ".";
  char name[256];
  canvas.setColorDepth(16);
  canvas.createSprite(app::SCREEN_W, app::SCREEN_H);
  std::normal_distribution<float> noise(0, 1);

  app::App a;
  uint32_t now = 1000;
  a.batt.known = true;
  a.batt.percent = 78;
  app::SdCard sd;
  sd.state = app::SD_READY;
  app::sdStatus(a, sd, now);
  snprintf(name, sizeof(name), "%s/0_no_nodes", out);
  shot(a, now, name);

  for (int i = 0; i < 4; i++) app::nodePresence(a, i, true, i < 2 ? WSL_CHIP_C3 : i == 2 ? WSL_CHIP_S3 : WSL_CHIP_C6, now);

  struct Fake { const char* ssid; uint8_t kind; uint8_t ch; int rssi; };
  const Fake fakes[] = {
      {"HomeNet-5F2A", WSL_KIND_AP, 6, -41},   {"", WSL_KIND_STA, 6, -48},  {"Workshop", WSL_KIND_AP, 11, -55},
      {"", WSL_KIND_STA, 11, -57},             {"", WSL_KIND_AP, 1, -60},   {"NETGEAR-Guest", WSL_KIND_AP, 1, -63},
      {"", WSL_KIND_STA, 6, -66},              {"", WSL_KIND_UNKNOWN, 3, -70}, {"A very long network name here 32", WSL_KIND_AP, 9, -72},
      {"", WSL_KIND_STA, 1, -75},              {"Printer-Setup", WSL_KIND_AP, 6, -78}, {"", WSL_KIND_STA, 13, -81},
      {"CoffeeShop", WSL_KIND_AP, 4, -84},     {"", WSL_KIND_STA, 4, -88},
  };
  int k = 0;
  for (auto& f : fakes) {
    WslDevEntry e = {};
    const uint8_t mac[6] = {(uint8_t)(f.kind == WSL_KIND_STA && (k & 1) ? 0xDA : 0x3C), 0x71, 0xBF, (uint8_t)(k * 37), (uint8_t)(k * 91 + 5), (uint8_t)(k * 13 + 0xA0)};
    memcpy(e.mac, mac, 6);
    e.channel = f.ch;
    e.kind = f.kind | (f.ssid[0] ? WSL_KIND_HAS_SSID : 0);
    for (int n = 0; n < 4; n++) {
      e.rssi = f.rssi - 3 * n;
      app::mergeDevice(a, n, e, now);
    }
    if (f.ssid[0]) app::setSsid(a, mac, f.ssid, strlen(f.ssid));
    k++;
  }
  now += 2000;
  app::tick(a, now);
  snprintf(name, sizeof(name), "%s/1_scan", out);
  shot(a, now, name);

  int rc = 0;
  {   // "Hide unnamed" drops the network that hides its name, and nothing else
    const size_t all = a.order.size();
    a.hideUnnamed = true;
    now += 2000;
    app::tick(a, now);
    snprintf(name, sizeof(name), "%s/1b_scan_hide_unnamed", out);
    shot(a, now, name);
    if (a.order.size() != all - 1) {
      printf("FAIL: hide unnamed left %zu of %zu rows\n", a.order.size(), all);
      rc = 1;
    }
    {   // ...and not a network whose name a node knows but has not passed on yet
      app::App t = a;
      WslDevEntry e = {};
      const uint8_t mac[6] = {0x3C, 0x71, 0xBF, 0xEE, 0xEE, 0xEE};
      memcpy(e.mac, mac, 6);
      e.channel = 6;
      e.kind = WSL_KIND_AP | WSL_KIND_HAS_SSID;
      e.rssi = -50;
      app::mergeDevice(t, 0, e, now);
      app::tick(t, now + 2000);
      const size_t pending = t.order.size();
      app::setSsid(t, mac, "Late", 4);
      app::tick(t, now + 4000);
      if (pending != all || t.order.size() != all) {
        printf("FAIL: hide unnamed with a name on its way: %zu, then %zu of %zu rows\n", pending, t.order.size(), all);
        rc = 1;
      }
    }
    a.hideUnnamed = false;
    now += 2000;
    app::tick(a, now);
  }

  tap(a, 400, 136 + 60 + 20, now);   // second row
  snprintf(name, sizeof(name), "%s/2_scan_selected", out);
  shot(a, now, name);

  tap(a, 1280 - 496 + 50, 720 - 60, now);   // Hunt
  sd.state = app::SD_LOGGING;
  sd.fileNo = 7;
  app::sdStatus(a, sd, now);
  // Source at 60 degrees, with slow fading.
  for (int step = 0; step < 300; step++) {
    now += 100;
    const float base = -62 + 8 * sinf(step / 40.0f);
    for (int n = 0; n < 4; n++) {
      const int cnt = 3;
      int sum = 0;
      for (int c = 0; c < cnt; c++) sum += (int)lroundf(base + antennaDb(wsl::angleDiff(60, a.nodes[n].angle)) + 2 * noise(rng));
      app::feedTrack(a, n, cnt, sum, now);
    }
    app::tick(a, now);
  }
  snprintf(name, sizeof(name), "%s/3_hunt", out);
  shot(a, now, name);
  sd.rows = 119;
  app::sdStatus(a, sd, now);
  {   // what the SD card log holds at this point
    char line[251];
    wsl::LogRow row;
    app::logContext(a, line, sizeof(line));
    printf("log: %s", line);
    app::logRow(a, now, row);
    if (!wsl::logLine(line, sizeof(line), row)) snprintf(line, sizeof(line), "(row did not fit)\n");
    printf("log: %s", line);
  }

  tap(a, 8 + 3 * 168 + 80, 30, now);   // Nodes tab
  snprintf(name, sizeof(name), "%s/5_nodes", out);
  shot(a, now, name);

  // Map: two remote nodes plus a walked survey around a source at (13, 6) m.
  tap(a, 8 + 2 * 168 + 80, 30, now);
  const float sx = 13, sy = 6;
  auto rssiAt = [&](float x, float y) { return -38 - 30 * log10f(fmaxf(0.5f, hypotf(x - sx, y - sy))) + 2.5f * noise(rng); };
  app::nodePresence(a, 8, true, 0, now);
  app::nodePresence(a, 9, true, 0, now);
  a.nodes[8].mx = 3;  a.nodes[8].my = 16;
  a.nodes[9].mx = 18; a.nodes[9].my = 15;
  const float walk[][2] = {{2, 2}, {6, 3}, {10, 2}, {17, 3}, {18, 9}, {9, 9}, {4, 10}};
  for (auto& w : walk) {
    for (int step = 0; step < 30; step++) {
      now += 100;
      const float r = rssiAt(w[0], w[1]);
      for (int n = 0; n < 4; n++) app::feedTrack(a, n, 2, 2 * (int)lroundf(r - 2 * n), now);
      app::feedTrack(a, 8, 2, 2 * (int)lroundf(rssiAt(3, 16)), now);
      app::feedTrack(a, 9, 2, 2 * (int)lroundf(rssiAt(18, 15)), now);
      app::nodePresence(a, 8, true, 0, now);
      app::nodePresence(a, 9, true, 0, now);
      app::tick(a, now);
    }
    tap(a, 16 + (int)(w[0] / 20 * 624), 80 + (int)(w[1] / 20 * 624), now);
  }
  now += 600;
  app::tick(a, now);
  printf("map estimate %.1f, %.1f (true %.0f, %.0f) rms %.1f dB\n", a.mapRes.x, a.mapRes.y, sx, sy, a.mapRes.rmsDb);
  if (!a.mapRes.valid || a.mapFlat || a.mapFar) {
    printf("FAIL: the tapped map did not place the source\n");
    rc = 1;
  }
  snprintf(name, sizeof(name), "%s/4_map", out);
  shot(a, now, name);

  // GPS: walk an L-shaped path past a source, fed as real NMEA text at 5 Hz.
  {
    app::App b;
    uint32_t t = 1000;
    for (int i = 0; i < 4; i++) app::nodePresence(b, i, true, WSL_CHIP_C3, t);
    app::gpsStatus(b, true, "G38 @ 115200");
    WslDevEntry e = {};
    const uint8_t mac[6] = {0x3C, 0x71, 0xBF, 0x10, 0x20, 0x30};
    memcpy(e.mac, mac, 6);
    e.channel = 11;
    e.kind = WSL_KIND_AP | WSL_KIND_HAS_SSID;
    e.rssi = -60;
    app::mergeDevice(b, 0, e, t);
    app::setSsid(b, mac, "Workshop", 8);
    t += 2000;
    app::tick(b, t);
    tap(b, 400, 136 + 20, t);                 // select it
    tap(b, 1280 - 248 + 50, 720 - 60, t);     // Map

    const double lat0 = 47.6205, lon0 = -122.3493;
    const float srcX = 28, srcY = 24;         // metres east / north of the start
    wsl::NmeaParser parser;
    auto sentence = [](const char* body) {
      uint8_t sum = 0;
      for (const char* p = body; *p; p++) sum ^= (uint8_t)*p;
      char out[200];
      snprintf(out, sizeof(out), "$%s*%02X\r\n", body, sum);
      return std::string(out);
    };
    float x = 0, y = 0;
    for (int step = 0; step < 5 * 62; step++) {   // 62 s at 1.3 m/s: 45 m east, then 35 m north
      t += 200;
      const bool east = x < 45;
      (east ? x : y) += 1.3f * 0.2f;
      double lat, lon;
      wsl::localToGeo(x + 0.02f * noise(rng), y + 0.02f * noise(rng), lat0, lon0, lat, lon);
      char body[160];
      const double alat = fabs(lat), alon = fabs(lon);
      snprintf(body, sizeof(body), "GNGGA,120000.00,%02d%010.7f,%c,%03d%010.7f,%c,4,26,0.6,56.0,M,-18.0,M,1.0,0000",
               (int)alat, (alat - (int)alat) * 60, lat >= 0 ? 'N' : 'S', (int)alon, (alon - (int)alon) * 60,
               lon >= 0 ? 'E' : 'W');
      std::string text = sentence(body);
      snprintf(body, sizeof(body), "GNRMC,120000.00,A,%02d%010.7f,%c,%03d%010.7f,%c,2.53,%05.1f,221126,,,R",
               (int)alat, (alat - (int)alat) * 60, lat >= 0 ? 'N' : 'S', (int)alon, (alon - (int)alon) * 60,
               lon >= 0 ? 'E' : 'W', east ? 90.0 : 0.0);
      text += sentence(body);
      for (char c : text)
        if (parser.feed(c) != wsl::NmeaParser::NONE) app::gpsUpdate(b, parser.fix, t);

      for (int half = 0; half < 2; half++) {
        const uint32_t tt = t + half * 100;
        const float d = fmaxf(0.5f, hypotf(x - srcX, y - srcY));
        const float base = -36 - 30 * log10f(d) + 2.5f * noise(rng);
        // Antennas face travel direction (0), right, back, left; source bearing relative to travel.
        const float rel = wsl::rad2deg(atan2f(srcX - x, srcY - y)) - (east ? 90.0f : 0.0f);
        for (int n = 0; n < 4; n++)
          app::feedTrack(b, n, 3, 3 * (int)lroundf(base + antennaDb(wsl::angleDiff(rel, b.nodes[n].angle))), tt);
        app::tick(b, tt);
      }
    }
    const float err = hypotf(b.mapRes.x - srcX, b.mapRes.y - srcY);
    printf("gps map: %d spots, estimate %.1f, %.1f (true %.0f, %.0f), error %.1f m, view %g m\n", (int)b.survey.size(),
           b.mapRes.x, b.mapRes.y, srcX, srcY, err, b.vspan);
    if (!b.mapRes.valid || err > 8 || !b.surveyGps || !b.gps.fix || b.mapFlat || b.mapFar) {
      printf("FAIL: GPS mapping did not locate the source\n");
      rc = 1;
    }
    {
      char line[251];
      wsl::LogRow row;
      app::logRow(b, t + 100, row);
      if (!wsl::logLine(line, sizeof(line), row)) snprintf(line, sizeof(line), "(row did not fit)\n");
      printf("log: %s", line);
      if (!row.fix || !row.dateValid || !row.estGeo || !row.posValid) {
        printf("FAIL: the GPS log row is missing its position, time or estimate\n");
        rc = 1;
      }
    }
    b.batt.known = true;
    b.batt.percent = 23;
    b.batt.charging = true;
    snprintf(name, sizeof(name), "%s/6_map_gps", out);
    shot(b, t, name);
    tap(b, 8 + 3 * 168 + 80, 30, t);   // Nodes tab shows the receiver status
    snprintf(name, sizeof(name), "%s/7_nodes_gps", out);
    shot(b, t, name);
  }

  // Bluetooth LE: six nodes switched over, a room full of advertisers, and a
  // hunt for a tracker that advertises once every two seconds.
  {
    app::App c;
    uint32_t t = 1000;
    c.batt.known = true;
    c.batt.percent = 62;
    for (int i = 0; i < 6; i++) {
      app::nodePresence(c, i, true, WSL_CHIP_C3, t);
      c.nodes[i].caps = i == 5 ? 0 : WSL_FLAG_CAN_BLE;   // node 5: old firmware
    }
    app::setRadio(c, app::RADIO_BLE, t);
    printf("toast: %s\n", c.toast);
    WslModeArgs m;
    app::desiredMode(c, true, m);
    if (c.radio != app::RADIO_BLE || !(m.flags & WSL_FLAG_BLE) || (m.flags & WSL_FLAG_RELAY)) {
      printf("FAIL: Bluetooth was not asked of the nodes\n");
      rc = 1;
    }
    for (int i = 0; i < 5; i++) c.nodes[i].caps = WSL_FLAG_CAN_BLE | WSL_FLAG_BLE;
    c.nodes[5].caps = WSL_FLAG_BLE;   // an old node just echoes the flag: must still count as WiFi only

    struct Fake { const char* name; uint8_t tag, cls; int rssi; };
    const Fake fakes[] = {
        {"", WSL_BLE_TAG_FINDMY, WSL_BLE_ADDR_PRIVATE, -47},      {"Mi Smart Band 6", WSL_BLE_TAG_HUAMI, WSL_BLE_ADDR_STATIC, -52},
        {"", WSL_BLE_TAG_APPLE, WSL_BLE_ADDR_PRIVATE, -55},       {"", WSL_BLE_TAG_TILE, WSL_BLE_ADDR_STATIC, -58},
        {"", WSL_BLE_TAG_NONE, WSL_BLE_ADDR_PRIVATE, -61},        {"Garage sensor", WSL_BLE_TAG_BTHOME, WSL_BLE_ADDR_PUBLIC, -63},
        {"", WSL_BLE_TAG_MICROSOFT, WSL_BLE_ADDR_PRIVATE, -66},   {"", WSL_BLE_TAG_SMARTTAG, WSL_BLE_ADDR_PRIVATE, -69},
        {"", WSL_BLE_TAG_NONE, WSL_BLE_ADDR_PRIVATE, -72},        {"Flip 5 speaker", WSL_BLE_TAG_NONE, WSL_BLE_ADDR_PUBLIC, -74},
        {"", WSL_BLE_TAG_FASTPAIR, WSL_BLE_ADDR_PRIVATE, -77},    {"", WSL_BLE_TAG_AIRPODS, WSL_BLE_ADDR_PRIVATE, -80},
        {"", WSL_BLE_TAG_NONE, WSL_BLE_ADDR_STATIC, -84},         {"", WSL_BLE_TAG_SAMSUNG, WSL_BLE_ADDR_PRIVATE, -87},
    };
    int q = 0;
    for (auto& f : fakes) {
      WslDevEntry e = {};
      const uint8_t top = f.cls == WSL_BLE_ADDR_PRIVATE ? 0x5B : f.cls == WSL_BLE_ADDR_STATIC ? 0xD7 : 0x48;
      const uint8_t mac[6] = {top, (uint8_t)(q * 53 + 9), 0x6E, (uint8_t)(q * 29), (uint8_t)(q * 71 + 3), (uint8_t)(q * 17 + 0x40)};
      memcpy(e.mac, mac, 6);
      e.kind = WSL_KIND_BLE | (f.name[0] ? WSL_KIND_HAS_SSID : 0);
      for (int n = 0; n < 5; n++) {
        e.rssi = f.rssi - 3 * n;
        e.channel = wsl_ble_info(f.cls, n == 2 ? 0 : f.tag);   // not every node has caught the telling advertisement
        app::mergeDevice(c, n, e, t);
      }
      if (f.name[0]) app::setSsid(c, mac, f.name, strlen(f.name));
      q++;
    }
    {   // what a node still on WiFi reports must not get into the Bluetooth list
      WslDevEntry e = {};
      e.mac[0] = 0x3C;
      e.channel = 6;
      e.kind = WSL_KIND_AP;
      e.rssi = -30;
      app::mergeDevice(c, 5, e, t);
    }
    t += 2000;
    app::tick(c, t);
    if (c.devs.size() != 14) {
      printf("FAIL: Bluetooth list holds %zu devices, expected 14\n", c.devs.size());
      rc = 1;
    }
    snprintf(name, sizeof(name), "%s/8_ble_scan", out);
    shot(c, t, name);

    c.hideUnnamed = true;
    t += 2000;
    app::tick(c, t);
    const size_t named = c.order.size();
    snprintf(name, sizeof(name), "%s/9_ble_hide_unnamed", out);
    shot(c, t, name);
    c.filter = 1;   // trackers
    t += 2000;
    app::tick(c, t);
    if (named != 11 || c.order.size() != 3) {
      printf("FAIL: Bluetooth filters show %zu named, %zu trackers (expected 11, 3)\n", named, c.order.size());
      rc = 1;
    }
    c.hideUnnamed = false;
    c.filter = 0;
    t += 2000;
    app::tick(c, t);

    c.nodes[5].caps = WSL_FLAG_CAN_BLE | WSL_FLAG_BLE;   // the last node gets its new firmware
    tap(c, 400, 136 + 20, t);                   // first row: the Find My device
    snprintf(name, sizeof(name), "%s/10_ble_selected", out);
    shot(c, t, name);
    tap(c, 1280 - 496 + 50, 720 - 60, t);       // Hunt
    app::desiredMode(c, false, m);
    if (m.mode != WSL_MODE_TRACK || m.channel != 0 || !(m.flags & WSL_FLAG_BLE)) {
      printf("FAIL: Bluetooth hunt orders are wrong (mode %u channel %u flags %u)\n", m.mode, m.channel, m.flags);
      rc = 1;
    }
    // Source at 300 degrees. One advertisement every two seconds, of which each antenna misses some.
    std::uniform_real_distribution<float> chance(0, 1);
    for (int step = 0; step < 400; step++) {
      t += 100;
      for (int n = 0; n < 6; n++) {
        const bool hit = step % 20 == n && chance(rng) < 0.8f;
        const int v = (int)lroundf(-58 + antennaDb(wsl::angleDiff(300, c.nodes[n].angle)) + 2 * noise(rng));
        app::feedTrack(c, n, hit ? 1 : 0, hit ? v : 0, t);
      }
      app::tick(c, t);
    }
    const float conf = sqrtf(c.bvx * c.bvx + c.bvy * c.bvy);
    const float deg = wsl::wrap360(wsl::rad2deg(atan2f(c.bvx, c.bvy)));
    printf("ble hunt: bearing %.0f (true 300), confidence %.2f, live %d\n", deg, conf, (int)c.headLive);
    if (!c.headLive || fabsf(wsl::angleDiff(deg, 300)) > 15) {
      printf("FAIL: a slow Bluetooth advertiser was not followed\n");
      rc = 1;
    }
    snprintf(name, sizeof(name), "%s/11_ble_hunt", out);
    shot(c, t, name);
    {
      char line[251];
      app::logContext(c, line, sizeof(line));
      printf("log: %s", line);
    }
    tap(c, 8 + 3 * 168 + 80, 30, t);            // Nodes tab
    snprintf(name, sizeof(name), "%s/12_ble_nodes", out);
    shot(c, t, name);
    c.nodes[4].caps = 0;                                       // how trouble shows: old firmware...
    c.nodes[5].caps = WSL_FLAG_CAN_BLE | WSL_FLAG_BLE_FAIL;    // ...and a Bluetooth radio that would not start
    snprintf(name, sizeof(name), "%s/13_ble_nodes_trouble", out);
    shot(c, t, name);

    tap(c, 8 + 80, 30, t);                      // back to Scan, and back to WiFi
    app::setRadio(c, app::RADIO_WIFI, t);
    app::desiredMode(c, false, m);
    if (c.hasTarget || !c.devs.empty() || (m.flags & WSL_FLAG_BLE)) {
      printf("FAIL: going back to WiFi left Bluetooth state behind\n");
      rc = 1;
    }
    // Nodes that all run old firmware: the switch must refuse.
    for (int i = 0; i < 6; i++) c.nodes[i].caps = 0;
    app::setRadio(c, app::RADIO_BLE, t);
    if (c.radio != app::RADIO_WIFI) {
      printf("FAIL: Bluetooth was switched on with no node that knows it\n");
      rc = 1;
    }
    printf("toast: %s\n", c.toast);
  }

  // GPS maps that cannot place the source have to say so instead of naming a spot.
  {
    // Standing still: the position wanders over a small patch and the level hardly changes.
    app::App b;
    uint32_t t = 1000;
    gpsMapSetup(b, t);
    wsl::NmeaParser parser;
    std::mt19937 r2(11);
    float x = 0, y = 0;
    for (int step = 0; step < 5 * 120; step++) {
      t += 200;
      x = fminf(7.5f, fmaxf(-7.5f, x + 0.5f * noise(r2)));
      y = fminf(3.0f, fmaxf(-3.0f, y + 0.5f * noise(r2)));
      gpsMapStep(b, parser, t, x, y, 0, -55 + 0.8f * noise(r2));
    }
    wsl::LogRow row;
    app::logRow(b, t + 100, row);
    printf("gps map, standing still: %d spots, gain %.1f, flat %d, far %d, view %g m\n", (int)b.survey.size(),
           b.mapRes.gain, b.mapFlat, b.mapFar, b.vspan);
    if (!b.mapRes.valid || !b.mapFlat || b.vspan > 50 || row.estValid) {
      printf("FAIL: readings from one spot were turned into a position\n");
      rc = 1;
    }
    snprintf(name, sizeof(name), "%s/6b_map_gps_cant_tell", out);
    shot(b, t, name);
  }
  {
    // A walk of 100 m east and 60 m north with the source another 330 m east:
    // enough to say which way, not how far.
    app::App b;
    uint32_t t = 1000;
    gpsMapSetup(b, t);
    wsl::NmeaParser parser;
    float x = 0, y = 0;
    for (int step = 0; step < 5 * 140; step++) {
      t += 200;
      const bool east = x < 100;
      if (y < 60) (east ? x : y) += 1.3f * 0.2f;
      gpsMapStep(b, parser, t, x, y, east ? 90 : 0, -5 - 30 * log10f(hypotf(x - 430, y - 30)));
    }
    wsl::LogRow row;
    app::logRow(b, t + 100, row);
    printf("gps map, source far off: %d spots, gain %.1f, flat %d, far %d, estimate %.0f, %.0f, view %g m\n",
           (int)b.survey.size(), b.mapRes.gain, b.mapFlat, b.mapFar, b.mapRes.x, b.mapRes.y, b.vspan);
    if (!b.mapRes.valid || b.mapFlat || !b.mapFar || b.mapRes.x < 300 || row.estValid) {
      printf("FAIL: a source far beyond the walk was not shown as such\n");
      rc = 1;
    }
    snprintf(name, sizeof(name), "%s/6c_map_gps_far", out);
    shot(b, t, name);
  }
  rc |= testUpdates(out);
  return rc;
}
