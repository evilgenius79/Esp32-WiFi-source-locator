// Host-side tests for the locating math, the wire protocol and the firmware update.
//   g++ -std=c++17 -I common test/test_locate.cpp -o /tmp/test_locate && /tmp/test_locate
// Given firmware files as arguments, it says what the Tab5 would make of each instead.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

#include <vector>

#include "fw_fake.h"
#include "wsl_ble.h"
#include "wsl_frame.h"
#include "wsl_fw.h"
#include "wsl_locate.h"
#include "wsl_log.h"
#include "wsl_nmea.h"
#include "wsl_proto.h"

static int failures = 0;
#define CHECK(cond, ...)                                  \
  do {                                                    \
    if (!(cond)) {                                        \
      failures++;                                         \
      printf("FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond); \
      printf(__VA_ARGS__);                                \
      printf("\n");                                       \
    }                                                     \
  } while (0)

// Directional antenna model: cardioid-ish pattern with `fb` dB front-to-back ratio.
static float antennaGainDb(float offAxisDeg, float fb) {
  const float c = 0.5f * (1.0f + cosf(wsl::deg2rad(offAxisDeg)));   // 1 on axis, 0 behind
  return -fb * (1.0f - c);
}

static void testBearing() {
  std::mt19937 rng(42);
  std::normal_distribution<float> noise(0.0f, 1.0f);
  for (int n : {3, 4, 6}) {
    for (float fb : {8.0f, 15.0f, 25.0f}) {
      float ang[8];
      bool valid[8];
      for (int i = 0; i < n; i++) { ang[i] = i * 360.0f / n; valid[i] = true; }
      float worstClean = 0, sumNoisy = 0;
      int cnt = 0;
      for (int src = 0; src < 360; src += 3) {
        float r[8];
        for (int i = 0; i < n; i++) r[i] = -60 + antennaGainDb(wsl::angleDiff(src, ang[i]), fb);
        wsl::Bearing b = wsl::estimateBearing(ang, r, valid, n);
        CHECK(b.valid, "n=%d fb=%.0f src=%d", n, fb, src);
        worstClean = fmaxf(worstClean, fabsf(wsl::angleDiff(b.deg, src)));
        for (int k = 0; k < 20; k++) {
          float rn[8];
          for (int i = 0; i < n; i++) rn[i] = r[i] + 1.5f * noise(rng);
          wsl::Bearing bn = wsl::estimateBearing(ang, rn, valid, n);
          sumNoisy += fabsf(wsl::angleDiff(bn.deg, src));
          cnt++;
        }
      }
      printf("bearing  n=%d front/back=%2.0f dB  worst clean err %5.1f deg, mean err with 1.5 dB noise %5.1f deg\n",
             n, fb, worstClean, sumNoisy / cnt);
      CHECK(worstClean < 30.0f, "n=%d fb=%.0f worst=%.1f", n, fb, worstClean);
      CHECK(sumNoisy / cnt < 30.0f, "n=%d fb=%.0f", n, fb);
    }
  }

  // Omni antennas (no directionality) must not produce a confident bearing.
  float ang[4] = {0, 90, 180, 270}, r[4] = {-60, -60.5f, -59.8f, -60.2f};
  bool valid[4] = {true, true, true, true};
  wsl::Bearing b = wsl::estimateBearing(ang, r, valid, 4);
  CHECK(b.confidence < 0.15f, "omni confidence %.2f", b.confidence);

  // One live node is not enough for a direction.
  bool one[4] = {true, false, false, false};
  CHECK(!wsl::estimateBearing(ang, r, one, 4).valid, "single node");

  // A dead node is ignored, the rest still work.
  float r2[4] = {-50, -58, 0, -58};
  bool three[4] = {true, true, false, true};
  b = wsl::estimateBearing(ang, r2, three, 4);
  CHECK(b.valid && fabsf(wsl::angleDiff(b.deg, 0)) < 5, "deg %.1f", b.deg);
}

static void testSpinCal() {
  float mean[4] = {-60, -64, -58, -62};
  bool valid[4] = {true, true, true, true};
  float off[4];
  wsl::spinCalOffsets(mean, valid, 4, off);
  for (int i = 0; i < 4; i++) CHECK(fabsf(mean[i] + off[i] + 61.0f) < 1e-4f, "node %d", i);
}

static void testFilter() {
  wsl::RssiFilter f;
  CHECK(!f.live(0), "not primed");
  uint32_t t = 1000;
  f.update(5, -5 * 70, t);
  CHECK(f.live(t) && fabsf(f.value + 70) < 0.01f, "primed at first mean, %.1f", f.value);
  for (int i = 0; i < 50; i++) { t += 100; f.update(3, -3 * 50, t); }
  CHECK(fabsf(f.value + 50) < 0.5f, "converges, %.1f", f.value);
  CHECK(fabsf(f.rate - 30) < 3, "rate %.1f", f.rate);
  for (int i = 0; i < 40; i++) { t += 100; f.update(0, 0, t); }
  CHECK(!f.live(t), "times out when the target goes quiet");
  f.update(1, -80, t);
  CHECK(fabsf(f.value + 80) < 0.01f, "re-primes after silence instead of averaging stale data");

  // A target heard only once a second (polled every 100 ms in between) must
  // follow a change within a few frames, not a few dozen.
  wsl::RssiFilter g;
  t = 5000;
  g.update(1, -70, t);
  for (int k = 0; k < 3; k++) {
    for (int i = 0; i < 9; i++) { t += 100; g.update(0, 0, t); }
    t += 100;
    g.update(1, -50, t);
  }
  CHECK(fabsf(g.value + 50) < 1.0f, "slow transmitter settles in three frames, %.1f", g.value);
  CHECK(g.listening(t) && !wsl::RssiFilter().listening(t), "listening() needs reports");

  // With a step limit (as used for Bluetooth targets) a slow sender's level is
  // an average of its last few frames, and a gap shorter than staleMs does
  // not throw that average away.
  wsl::RssiFilter h;
  t = 9000;
  h.update(1, -70, t, 600.0f, 0.4f, 7000);
  t += 2000;
  h.update(1, -50, t, 600.0f, 0.4f, 7000);
  CHECK(fabsf(h.value + 62) < 0.01f, "one frame moves the level 40 %%, %.1f", h.value);
  t += 5000;
  h.update(1, -50, t, 600.0f, 0.4f, 7000);
  CHECK(fabsf(h.value + 57.2f) < 0.01f, "a 5 s gap is averaged across, %.1f", h.value);
  CHECK(h.live(t + 6000, 7000) && !h.live(t + 6000), "the longer window keeps it live");
  t += 8000;
  h.update(1, -80, t, 600.0f, 0.4f, 7000);
  CHECK(fabsf(h.value + 80) < 0.01f, "past staleMs it starts afresh, %.1f", h.value);
  wsl::RssiFilter h3;   // three frames in one poll count as three steps
  h3.update(1, -70, 1000, 600.0f, 0.4f, 7000);
  h3.update(3, -150, 3000, 600.0f, 0.4f, 7000);
  CHECK(fabsf(h3.value + 70 - 20 * (1 - 0.6f * 0.6f * 0.6f)) < 0.01f, "step limit scales with the frame count, %.2f",
        h3.value);
}

// Six antennas, a sender heard by each once per `period` polls (when it is
// not missed), 4 dB of scatter on every reading: RMS error of the arrow.
static float slowSenderError(int period, float maxStep) {
  std::mt19937 rng(7);
  std::normal_distribution<float> noise(0, 1);
  std::uniform_real_distribution<float> chance(0, 1);
  double se = 0;
  int cnt = 0;
  for (int trial = 0; trial < 40; trial++) {
    wsl::RssiFilter f[6];
    float ang[6], bvx = 0, bvy = 0;
    const float src = 20.0f + 9 * trial;
    for (int step = 0; step < 600; step++) {
      const uint32_t t = 1000 + step * 100;
      float r[6];
      bool v[6];
      for (int n = 0; n < 6; n++) {
        ang[n] = n * 60;
        const bool hit = step % period == n % period && chance(rng) < 0.8f;
        const int val = (int)lroundf(-60 + antennaGainDb(wsl::angleDiff(src, ang[n]), 15) + 4 * noise(rng));
        f[n].update(hit ? 1 : 0, hit ? val : 0, t, 600.0f, maxStep, 7000);
        v[n] = f[n].live(t, 7000);
        r[n] = f[n].value;
      }
      const wsl::Bearing b = wsl::estimateBearing(ang, r, v, 6);
      if (b.valid) {
        bvx += (b.confidence * sinf(wsl::deg2rad(b.deg)) - bvx) * 0.25f;
        bvy += (b.confidence * cosf(wsl::deg2rad(b.deg)) - bvy) * 0.25f;
      }
      if (step < 200) continue;
      const float d = wsl::angleDiff(wsl::rad2deg(atan2f(bvx, bvy)), src);
      se += d * d;
      cnt++;
    }
  }
  return (float)sqrt(se / cnt);
}

static void testSlowSender() {
  const float raw = slowSenderError(20, 1.0f), avg = slowSenderError(20, 0.4f);
  CHECK(avg < 0.7f * raw && avg < 13, "every 2 s: %.1f deg with the step limit, %.1f without", avg, raw);
  const float fastRaw = slowSenderError(1, 1.0f), fastAvg = slowSenderError(1, 0.4f);
  CHECK(fabsf(fastRaw - fastAvg) < 0.5f, "10 a second: unchanged, %.1f / %.1f", fastAvg, fastRaw);
}

// One event packet from the radio carrying the given advertising reports.
struct TestAdv {
  uint8_t evtType, addrType;
  uint8_t addr[6];   // as written: most significant byte first
  std::vector<uint8_t> data;
  int8_t rssi;
};
static std::vector<uint8_t> hciAdvEvent(const std::vector<TestAdv>& reports) {
  std::vector<uint8_t> p = {0x04, 0x3E, 0, 0x02, (uint8_t)reports.size()};
  for (auto& r : reports) {
    p.push_back(r.evtType);
    p.push_back(r.addrType);
    for (int i = 5; i >= 0; i--) p.push_back(r.addr[i]);
    p.push_back((uint8_t)r.data.size());
    p.insert(p.end(), r.data.begin(), r.data.end());
    p.push_back((uint8_t)r.rssi);
  }
  p[2] = (uint8_t)(p.size() - 3);
  return p;
}

// The same reports the way a Bluetooth 5 radio lays them out (LE Extended Advertising Report).
static std::vector<uint8_t> hciExtAdvEvent(const std::vector<TestAdv>& reports) {
  std::vector<uint8_t> p = {0x04, 0x3E, 0, 0x0D, (uint8_t)reports.size()};
  for (auto& r : reports) {
    p.push_back(r.evtType);
    p.push_back(0);
    p.push_back(r.addrType);
    for (int i = 5; i >= 0; i--) p.push_back(r.addr[i]);
    p.insert(p.end(), {0x01, 0x00, 0xFF, 0x7F});   // 1M PHY, no second PHY, no set id, power not given
    p.push_back((uint8_t)r.rssi);
    p.insert(p.end(), {0x00, 0x00, 0x00});         // not periodic; not directed...
    p.insert(p.end(), 6, 0x00);                    // ...at nobody
    p.push_back((uint8_t)r.data.size());
    p.insert(p.end(), r.data.begin(), r.data.end());
  }
  p[2] = (uint8_t)(p.size() - 3);
  return p;
}

static void testBle() {
  // Addresses.
  CHECK(wsl_ble_addr_class(0, 0x5B) == WSL_BLE_ADDR_PUBLIC, "public");
  CHECK(wsl_ble_addr_class(1, 0xD7) == WSL_BLE_ADDR_STATIC, "random static");
  CHECK(wsl_ble_addr_class(1, 0x5B) == WSL_BLE_ADDR_PRIVATE, "resolvable private");
  CHECK(wsl_ble_addr_class(1, 0x1B) == WSL_BLE_ADDR_PRIVATE, "non-resolvable private");
  CHECK(wsl_ble_addr_class(2, 0x5B) == WSL_BLE_ADDR_PUBLIC && wsl_ble_addr_class(3, 0x5B) == WSL_BLE_ADDR_STATIC,
        "resolved identities");
  const uint8_t info = wsl_ble_info(WSL_BLE_ADDR_PRIVATE, WSL_BLE_TAG_ESPRESSIF);
  CHECK(wsl_ble_info_class(info) == WSL_BLE_ADDR_PRIVATE && wsl_ble_info_tag(info) == WSL_BLE_TAG_ESPRESSIF, "info byte");
  CHECK(wsl_ble_info_tag(wsl_ble_info(0, WSL_BLE_TAG_MAX)) == WSL_BLE_TAG_MAX, "largest tag fits");
  CHECK(wsl_ble_better_tag(0, 5) == 5 && wsl_ble_better_tag(5, 0) == 5 && wsl_ble_better_tag(32, 1) == 1, "better tag");
  CHECK(wsl_ble_is_tracker(WSL_BLE_TAG_FINDMY) && wsl_ble_is_tracker(WSL_BLE_TAG_CHIPOLO) &&
            !wsl_ble_is_tracker(WSL_BLE_TAG_IBEACON) && !wsl_ble_is_tracker(0), "tracker class");
  for (int t = 1; t <= WSL_BLE_TAG_MAX; t++)
    if (wsl_ble_tag_name((uint8_t)t)) CHECK(strlen(wsl_ble_tag_name((uint8_t)t)) <= 28, "tag %d name fits a row", t);
  CHECK(!wsl_ble_tag_name(0) && !wsl_ble_tag_name(WSL_BLE_TAG_MAX), "no name for no tag");

  // What advertisements say.
  WslBleAdv a;
  std::vector<uint8_t> advData;   // kept: a parsed name points into it
  auto parse = [&](std::vector<uint8_t> d) {
    advData = std::move(d);
    wsl_ble_parse_adv(advData.data(), (int)advData.size(), a);
  };
  std::vector<uint8_t> airtag = {0x1E, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0x10};
  airtag.resize(31, 0xAB);
  parse(airtag);
  CHECK(a.tag == WSL_BLE_TAG_FINDMY && !a.nameLen, "Find My (away from owner): tag %u", a.tag);
  parse({0x02, 0x01, 0x1A, 0x07, 0xFF, 0x4C, 0x00, 0x12, 0x02, 0x00, 0x01});
  CHECK(a.tag == WSL_BLE_TAG_FINDMY, "Find My (near owner): tag %u", a.tag);
  std::vector<uint8_t> ibeacon = {0x02, 0x01, 0x06, 0x1A, 0xFF, 0x4C, 0x00, 0x02, 0x15};
  ibeacon.resize(30, 0x11);
  parse(ibeacon);
  CHECK(a.tag == WSL_BLE_TAG_IBEACON, "iBeacon: tag %u", a.tag);
  parse({0x02, 0x01, 0x1A, 0x0A, 0xFF, 0x4C, 0x00, 0x10, 0x05, 0x01, 0x18, 0xAA, 0xBB, 0xCC});
  CHECK(a.tag == WSL_BLE_TAG_APPLE, "Apple nearby info is just an Apple device: tag %u", a.tag);
  parse({0x0B, 0xFF, 0x4C, 0x00, 0x10, 0x02, 0x01, 0x18, 0x07, 0x02, 0x01, 0x02});
  CHECK(a.tag == WSL_BLE_TAG_AIRPODS, "second Apple message is read too: tag %u", a.tag);
  parse({0x06, 0xFF, 0x4C, 0x00, 0x10, 0x30, 0x01});
  CHECK(a.tag == WSL_BLE_TAG_APPLE, "Apple message that overruns its field: tag %u", a.tag);
  parse({0x02, 0x01, 0x06, 0x03, 0x03, 0xED, 0xFE});
  CHECK(a.tag == WSL_BLE_TAG_TILE, "Tile by service id: tag %u", a.tag);
  parse({0x02, 0x01, 0x06, 0x03, 0x02, 0x5A, 0xFD, 0x05, 0x16, 0x5A, 0xFD, 0x11, 0x22});
  CHECK(a.tag == WSL_BLE_TAG_SMARTTAG, "SmartTag: tag %u", a.tag);
  std::vector<uint8_t> fmd = {0x02, 0x01, 0x06, 0x18, 0x16, 0xAA, 0xFE, 0x41};
  fmd.resize(3 + 25, 0x77);
  parse(fmd);
  CHECK(a.tag == WSL_BLE_TAG_GOOGLE_FMD, "Google Find My Device frame: tag %u", a.tag);
  parse({0x03, 0x03, 0xAA, 0xFE, 0x08, 0x16, 0xAA, 0xFE, 0x10, 0xEE, 0x03, 'a', 'b'});
  CHECK(a.tag == WSL_BLE_TAG_EDDYSTONE, "Eddystone URL: tag %u", a.tag);
  parse({0x05, 0x03, 0x0A, 0x18, 0x0D, 0x18, 0x06, 0x09, 'H', 'R', 'M', '-', '1'});
  CHECK(a.tag == WSL_BLE_TAG_HEART_RATE && a.nameLen == 5 && a.nameComplete && !memcmp(a.name, "HRM-1", 5),
        "heart-rate strap with a name: tag %u len %u", a.tag, a.nameLen);
  parse({0x04, 0x08, 'M', 'i', ' ', 0x09, 0x09, 'M', 'i', ' ', 'B', 'a', 'n', 'd', '6', 0x03, 0xFF, 0x57, 0x01});
  CHECK(a.nameLen == 8 && a.nameComplete && a.tag == WSL_BLE_TAG_HUAMI, "complete name beats shortened: len %u", a.nameLen);
  parse({0x09, 0x09, 'M', 'i', ' ', 'B', 'a', 'n', 'd', '6', 0x04, 0x08, 'M', 'i', ' '});
  CHECK(a.nameLen == 8 && a.nameComplete, "...in either order: len %u", a.nameLen);
  parse({0x04, 0x08, 'J', 'B', 'L'});
  CHECK(a.nameLen == 3 && !a.nameComplete && a.tag == 0, "shortened name alone");
  parse({0x1E, 0xFF, 0x06, 0x00, 0x01, 0x09, 0x20, 0x02});
  CHECK(a.tag == 0, "a field longer than the data is not read");
  parse({0x02, 0x01, 0x06, 0x03, 0xFF, 0x06, 0x00, 0x00, 0x00, 0x09, 0x09, 'x'});
  CHECK(a.tag == WSL_BLE_TAG_MICROSOFT && !a.nameLen, "a zero length ends the data; what came before stands");
  parse({});
  CHECK(a.tag == 0 && !a.nameLen, "empty advertisement");
  parse({0x03, 0x03, 0x0F, 0x18, 0x03, 0xFF, 0x34, 0x12});
  CHECK(a.tag == 0, "unknown service and maker");
  std::vector<uint8_t> longName = {33, 0x09};
  longName.resize(34, 'n');
  parse(longName);
  CHECK(a.nameLen == 32, "a 32-byte name is the longest taken: len %u", a.nameLen);
  longName[0] = 34;
  longName.resize(35, 'n');
  parse(longName);
  CHECK(!a.nameLen, "a name longer than 32 bytes is not taken");

  // What the radio hands over.
  const TestAdv r1 = {0, 1, {0x5B, 0x09, 0x6E, 0x00, 0x03, 0x40}, {0x02, 0x01, 0x06, 0x03, 0x03, 0xED, 0xFE}, -47};
  const TestAdv r2 = {3, 0, {0x48, 0x12, 0x6E, 0x91, 0x66, 0x95}, {}, -90};
  std::vector<WslBleReport> got;
  auto collect = [&](const WslBleReport& r) { got.push_back(r); };
  std::vector<uint8_t> p = hciAdvEvent({r1});
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 1 && got.size() == 1, "one report");
  CHECK(got[0].rssi == -47 && got[0].addrType == 1 && got[0].dataLen == 7 && got[0].addr[5] == 0x5B &&
            got[0].addr[0] == 0x40 && got[0].data[5] == 0xED, "its fields");
  got.clear();
  p = hciAdvEvent({r1, r2});
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 2 && got[1].rssi == -90 && got[1].dataLen == 0 &&
            got[1].evtType == 3 && got[1].addr[5] == 0x48, "two reports in one event");
  got.clear();
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size() - 1, collect) == 1, "a cut-off second report is dropped");
  p = hciAdvEvent({r1});
  p[4] = 3;
  got.clear();
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 1, "a report count larger than the packet");
  p[4] = 1;
  p[13] = 40;
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 0, "impossible data length");
  p = hciAdvEvent({r1});
  p[2] = 12;   // the event says it is shorter than the buffer
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 0, "event length is respected");
  p = hciAdvEvent({r1});
  p[3] = 0x01;   // "connection complete"
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 0, "other LE events are ignored");

  // The extended layout, which a Bluetooth 5 radio may use instead.
  const TestAdv big = {0x13, 1, {0xD7, 0x3E, 0x6E, 0x1D, 0x4A, 0x51}, std::vector<uint8_t>(60, 0), -58};
  const TestAdv anon = {0x10, 0xFF, {0, 0, 0, 0, 0, 0}, {0x02, 0x01, 0x06}, -70};
  got.clear();
  p = hciExtAdvEvent({r1, big});
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 2 && got.size() == 2, "two extended reports");
  CHECK(got[0].rssi == -47 && got[0].addrType == 1 && got[0].dataLen == 7 && got[0].addr[5] == 0x5B &&
            got[0].addr[0] == 0x40 && got[0].data[5] == 0xED, "an extended report's fields");
  CHECK(got[1].rssi == -58 && got[1].dataLen == 60 && got[1].addr[5] == 0xD7 && got[1].evtType == 0x13,
        "more data than a plain report can hold");
  got.clear();
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size() - 1, collect) == 1, "a cut-off extended report is dropped");
  got.clear();
  p = hciExtAdvEvent({anon, r2});
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 1 && got[0].addr[5] == 0x48 && got[0].rssi == -90,
        "a report without an address is skipped, the next one is not");
  p = hciExtAdvEvent({r1});
  p[4] = 9;
  got.clear();
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 1, "an extended report count larger than the packet");
  p[5 + 23] = 200;
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 0, "extended data running past the end");
  p[1] = 0x0E;
  CHECK(wsl_hci_adv_reports(p.data(), (int)p.size(), collect) == 0, "other events are ignored");
  CHECK(wsl_hci_adv_reports(p.data(), 3, collect) == 0, "runt");

  // Commands and their answers.
  uint8_t cmd[12];
  const uint8_t scanOn[2] = {0x01, 0x00};
  CHECK(wsl_hci_cmd(cmd, WSL_HCI_LE_SCAN_ENABLE, scanOn, 2) == 6 && !memcmp(cmd, "\x01\x0C\x20\x02\x01\x00", 6),
        "scan enable command");
  CHECK(wsl_hci_cmd(cmd, WSL_HCI_RESET, nullptr, 0) == 4 && !memcmp(cmd, "\x01\x03\x0C\x00", 4), "reset command");
  uint16_t op = 0;
  uint8_t st = 0xFF;
  const uint8_t done[7] = {0x04, 0x0E, 0x04, 0x01, 0x0C, 0x20, 0x00};
  CHECK(wsl_hci_cmd_result(done, 7, op, st) && op == WSL_HCI_LE_SCAN_ENABLE && st == 0, "command complete");
  const uint8_t refused[7] = {0x04, 0x0E, 0x04, 0x01, 0x0B, 0x20, 0x0C};
  CHECK(wsl_hci_cmd_result(refused, 7, op, st) && op == WSL_HCI_LE_SCAN_PARAMS && st == 0x0C, "command refused");
  const uint8_t status[7] = {0x04, 0x0F, 0x04, 0x01, 0x01, 0x03, 0x0C};
  CHECK(wsl_hci_cmd_result(status, 7, op, st) && op == WSL_HCI_RESET && st == 0x01, "command status with an error");
  const uint8_t pending[7] = {0x04, 0x0F, 0x04, 0x00, 0x01, 0x03, 0x0C};
  CHECK(!wsl_hci_cmd_result(pending, 7, op, st), "command status 'started' is not an answer");
  p = hciAdvEvent({r1});
  CHECK(!wsl_hci_cmd_result(p.data(), (int)p.size(), op, st), "an advertisement is not an answer");
  CHECK(!wsl_hci_cmd_result(done, 6, op, st), "short answer");
}

static void testMap() {
  std::mt19937 rng(7);
  std::normal_distribution<float> noise(0.0f, 1.0f);
  std::uniform_real_distribution<float> uni(0.0f, 20.0f);
  const float nExp = 3.0f;
  static float grid[48 * 48];

  // Exact data: must land on the source.
  {
    const float sx = 13.0f, sy = 6.0f;
    wsl::MapPoint p[5] = {{1, 1, 0}, {19, 2, 0}, {18, 18, 0}, {2, 17, 0}, {10, 10, 0}};
    for (auto& q : p) q.rssi = -40 - 10 * nExp * log10f(hypotf(q.x - sx, q.y - sy));
    wsl::MapResult r = wsl::solveMap(p, 5, 0, 0, 20, nExp, 48, grid);
    CHECK(r.valid && hypotf(r.x - sx, r.y - sy) < 0.3f, "got %.2f,%.2f", r.x, r.y);
    CHECK(fabsf(r.txDbm + 40) < 1.0f, "tx %.1f", r.txDbm);
    CHECK(r.rmsDb < 0.5f, "rms %.2f", r.rmsDb);
    CHECK(wsl::mapLocated(r), "exact readings from all round the source place it (gain %.0f)", r.gain);
  }

  // Noisy data (4 dB sigma is typical indoors): report the error honestly.
  for (int npts : {4, 8, 16}) {
    float sum = 0;
    const int trials = 300;
    for (int t = 0; t < trials; t++) {
      const float sx = uni(rng), sy = uni(rng);
      wsl::MapPoint p[16];
      for (int i = 0; i < npts; i++) {
        p[i].x = uni(rng);
        p[i].y = uni(rng);
        const float d = fmaxf(0.5f, hypotf(p[i].x - sx, p[i].y - sy));
        p[i].rssi = -40 - 10 * nExp * log10f(d) + 4.0f * noise(rng);
      }
      wsl::MapResult r = wsl::solveMap(p, npts, 0, 0, 20, nExp, 48);
      sum += hypotf(r.x - sx, r.y - sy);
    }
    printf("map      %2d readings, 4 dB noise, 20 m area: mean position error %.1f m\n", npts, sum / trials);
    if (npts >= 8) CHECK(sum / trials < 5.0f, "npts=%d err=%.1f", npts, sum / trials);
  }

  wsl::MapPoint two[2] = {{0, 0, -50}, {5, 5, -60}};
  CHECK(!wsl::solveMap(two, 2, 0, 0, 20, nExp, 48).valid, "needs 3 points");

  // A fit always names a best spot. mapLocated() says whether it means anything.
  {
    // The same level everywhere: no information at all.
    wsl::MapPoint same[6] = {{0, 0, -55}, {4, 1, -55}, {8, 0, -55}, {12, 2, -55}, {3, 5, -55}, {9, 6, -55}};
    wsl::MapResult r = wsl::solveMap(same, 6, -10, -10, 40, nExp, 48);
    CHECK(r.valid && !wsl::mapLocated(r), "identical readings place nothing (gain %.1f)", r.gain);

    // Standing more or less still while the position wanders: 23 spots in a
    // 15 m x 6 m patch, levels within a dB or so of each other.
    std::uniform_real_distribution<float> ux(0.0f, 15.0f), uy(0.0f, 6.0f);
    int still = 0, farAway = 0, walked = 0;
    const int trials = 200;
    for (int t = 0; t < trials; t++) {
      wsl::MapPoint p[40];
      for (int i = 0; i < 23; i++) p[i] = {ux(rng), uy(rng), -55 + 1.0f * noise(rng)};
      still += wsl::mapLocated(wsl::solveMap(p, 23, -17.5f, -22, 50, nExp, 40));
      // The same patch with a real source 104 m to the south: under 2 dB from end to end.
      for (int i = 0; i < 23; i++)
        p[i].rssi = -36 - 10 * nExp * log10f(hypotf(p[i].x - 7, p[i].y + 104)) + 1.0f * noise(rng);
      farAway += wsl::mapLocated(wsl::solveMap(p, 23, -17.5f, -22, 50, nExp, 40));
      // A proper walk: 40 m east, then 30 m north, past a source 20 m off the corner.
      for (int i = 0; i < 36; i++) {
        p[i].x = i < 20 ? i * 2.0f : 40.0f;
        p[i].y = i < 20 ? 0.0f : (i - 20) * 2.0f;
        p[i].rssi = -36 - 10 * nExp * log10f(fmaxf(0.5f, hypotf(p[i].x - 25, p[i].y - 18))) + 4.0f * noise(rng);
      }
      walked += wsl::mapLocated(wsl::solveMap(p, 36, -20, -25, 80, nExp, 40));
    }
    printf("map      readings enough to place the source: standing still %d%%, source far beyond a short walk %d%%, "
           "a real walk past it %d%%\n", still * 100 / trials, farAway * 100 / trials, walked * 100 / trials);
    CHECK(still * 20 <= trials, "standing still must not produce a position (%d of %d did)", still, trials);
    CHECK(farAway * 5 <= trials, "a source far beyond a short walk is rarely 'placed' (%d of %d)", farAway, trials);
    // (Not every time: with 4 dB of noise on each reading, now and then they do come out looking flat.)
    CHECK(walked * 10 >= trials * 9, "a real walk past the source places it (%d of %d)", walked, trials);
  }
}

static void testProto() {
  CHECK(sizeof(WslStatusResp) == 13, "%zu", sizeof(WslStatusResp));
  CHECK(sizeof(WslDevEntry) == 12, "%zu", sizeof(WslDevEntry));
  CHECK(sizeof(WslDevResp) == 198, "%zu", sizeof(WslDevResp));
  CHECK(sizeof(WslRemoteEntry) == 10, "%zu", sizeof(WslRemoteEntry));
  CHECK(sizeof(WslNowReport) <= 250 && sizeof(WslNowBeacon) <= 250, "ESP-NOW payload limit");
  WslTrackResp r = {};
  r.magic = WSL_MAGIC;
  r.cmd = WSL_CMD_GET_TRACK;
  r.count = 7;
  r.sum = -420;
  wsl_seal(r);
  CHECK(wsl_check(r, WSL_CMD_GET_TRACK), "sealed response verifies");
  CHECK(!wsl_check(r, WSL_CMD_GET_STATUS), "wrong cmd rejected");
  r.sum = -421;
  CHECK(!wsl_check(r, WSL_CMD_GET_TRACK), "corruption rejected");
  uint8_t idle[sizeof(WslTrackResp)];
  memset(idle, 0xFF, sizeof(idle));   // what a floating I2C bus reads as
  CHECK(!wsl_check(*(WslTrackResp*)idle, WSL_CMD_GET_TRACK), "all-ones rejected");
  memset(idle, 0, sizeof(idle));
  CHECK(!wsl_check(*(WslTrackResp*)idle, WSL_CMD_GET_TRACK), "all-zeros rejected");
}

// Build an 802.11 frame: fc0/fc1, 3 addresses, body, then 4 FCS bytes.
static std::vector<uint8_t> frame(uint8_t fc0, uint8_t fc1, const uint8_t* a1, const uint8_t* a2, const uint8_t* a3,
                                  std::vector<uint8_t> body = {}) {
  std::vector<uint8_t> f = {fc0, fc1, 0, 0};
  f.insert(f.end(), a1, a1 + 6);
  if (a2) f.insert(f.end(), a2, a2 + 6);
  if (a3) {
    f.insert(f.end(), a3, a3 + 6);
    f.push_back(0);
    f.push_back(0);   // sequence control
  }
  f.insert(f.end(), body.begin(), body.end());
  f.insert(f.end(), 4, 0xEE);   // FCS
  return f;
}

static void testFrames() {
  const uint8_t ap[6] = {0x3C, 0x71, 0xBF, 1, 2, 3}, sta[6] = {0xDA, 0x10, 0x20, 4, 5, 6};
  const uint8_t bc[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  WslFrameInfo fi;

  // Beacon: 12 fixed bytes, SSID "Home", rates, DS channel 6.
  std::vector<uint8_t> body(12, 0);
  const uint8_t ies[] = {0, 4, 'H', 'o', 'm', 'e', 1, 2, 0x82, 0x84, 3, 1, 6};
  body.insert(body.end(), ies, ies + sizeof(ies));
  auto f = frame(0x80, 0x00, bc, ap, ap, body);
  CHECK(wsl_parse_frame(f.data(), f.size(), fi), "beacon parses");
  CHECK(fi.kind == WSL_KIND_AP && !memcmp(fi.ta, ap, 6), "beacon is an AP, TA = BSSID");
  CHECK(fi.ssidLen == 4 && !memcmp(fi.ssid, "Home", 4), "ssid len %u", fi.ssidLen);
  CHECK(fi.apChannel == 6, "ds channel %u", fi.apChannel);

  // Truncated / lying information element must not read past the frame.
  body.assign(12, 0);
  body.push_back(0);
  body.push_back(200);   // claims 200 bytes of SSID, none present
  f = frame(0x80, 0x00, bc, ap, ap, body);
  CHECK(wsl_parse_frame(f.data(), f.size(), fi) && fi.ssidLen == 0, "bad IE ignored");

  // Hidden network: SSID IE present but zero-filled.
  body.assign(12, 0);
  const uint8_t hidden[] = {0, 4, 0, 0, 0, 0};
  body.insert(body.end(), hidden, hidden + sizeof(hidden));
  f = frame(0x80, 0x00, bc, ap, ap, body);
  CHECK(wsl_parse_frame(f.data(), f.size(), fi) && fi.ssidLen == 0, "hidden ssid");

  // Data, client -> AP (ToDS): transmitter is the client.
  f = frame(0x88, 0x01, ap, sta, ap, {1, 2, 3, 4});
  CHECK(wsl_parse_frame(f.data(), f.size(), fi) && fi.kind == WSL_KIND_STA && !memcmp(fi.ta, sta, 6), "toDS data");
  // Data, AP -> client (FromDS): transmitter is the AP.
  f = frame(0x08, 0x02, sta, ap, ap, {1, 2, 3, 4});
  CHECK(wsl_parse_frame(f.data(), f.size(), fi) && fi.kind == WSL_KIND_AP && !memcmp(fi.ta, ap, 6), "fromDS data");
  // Probe request from a client.
  f = frame(0x40, 0x00, bc, sta, bc, {0, 0});
  CHECK(wsl_parse_frame(f.data(), f.size(), fi) && fi.kind == WSL_KIND_STA, "probe request");

  // RTS carries a transmitter; ACK and CTS do not.
  f = frame(0xB4, 0x00, ap, sta, nullptr);
  CHECK(wsl_parse_frame(f.data(), f.size(), fi) && !memcmp(fi.ta, sta, 6) && fi.kind == WSL_KIND_UNKNOWN, "RTS");
  f = frame(0xD4, 0x00, sta, nullptr, nullptr);
  CHECK(!wsl_parse_frame(f.data(), f.size(), fi), "ACK has no transmitter");
  f = frame(0xC4, 0x00, sta, nullptr, nullptr);
  CHECK(!wsl_parse_frame(f.data(), f.size(), fi), "CTS has no transmitter");

  // Our own ESP-NOW frames must not show up as devices; other people's
  // ESP-NOW gadgets are transmitters like any other.
  f = frame(0xD0, 0x00, bc, sta, bc,
            {127, 0x18, 0xFE, 0x34, 1, 2, 3, 4, 0xDD, 12, 0x18, 0xFE, 0x34, 4, 1, 'W', 'S', 'L', '1', 1, 2, 6});
  CHECK(!wsl_parse_frame(f.data(), f.size(), fi), "our own ESP-NOW ignored");
  f = frame(0xD0, 0x00, bc, sta, bc,
            {127, 0x18, 0xFE, 0x34, 1, 2, 3, 4, 0xDD, 12, 0x18, 0xFE, 0x34, 4, 1, 'h', 'e', 'l', 'l', 'o', 0, 0});
  CHECK(wsl_parse_frame(f.data(), f.size(), fi) && !memcmp(fi.ta, sta, 6), "foreign ESP-NOW is a transmitter");
  f = frame(0xD0, 0x00, bc, sta, bc, {127, 0x18, 0xFE, 0x34, 1, 2, 3, 4});
  CHECK(wsl_parse_frame(f.data(), f.size(), fi), "short vendor action frame is not ours");
  // Group "transmitter" address is bogus.
  f = frame(0x08, 0x01, ap, bc, ap, {1});
  CHECK(!wsl_parse_frame(f.data(), f.size(), fi), "multicast TA rejected");
  // Runt.
  CHECK(!wsl_parse_frame(f.data(), 10, fi), "runt rejected");
}

// Wrap an NMEA body in $...*HH\r\n with the right checksum.
static std::string nmea(const std::string& body) {
  uint8_t sum = 0;
  for (char c : body) sum ^= (uint8_t)c;
  char tail[8];
  snprintf(tail, sizeof(tail), "*%02X\r\n", sum);
  return "$" + body + tail;
}

static int feedAll(wsl::NmeaParser& p, const std::string& text) {
  int best = 0;
  for (char c : text) best = std::max(best, (int)p.feed(c));
  return best;
}

static void testNmea() {
  wsl::NmeaParser p;

  // RTK-fixed GGA from a multi-constellation receiver, with centimetre-level digits.
  CHECK(feedAll(p, nmea("GNGGA,123519.00,4807.0380123,N,01131.0004567,E,4,24,0.6,545.4,M,46.9,M,1.0,0000")) ==
            wsl::NmeaParser::POSITION, "GGA gives a position");
  CHECK(p.fix.valid && p.fix.quality == 4 && p.fix.sats == 24, "q=%u sats=%u", p.fix.quality, p.fix.sats);
  CHECK(fabs(p.fix.lat - (48.0 + 7.0380123 / 60.0)) < 1e-9, "lat %.9f", p.fix.lat);
  CHECK(fabs(p.fix.lon - (11.0 + 31.0004567 / 60.0)) < 1e-9, "lon %.9f", p.fix.lon);
  CHECK(fabsf(p.fix.hdop - 0.6f) < 1e-4f && fabsf(p.fix.alt - 545.4f) < 1e-3f, "hdop/alt");
  CHECK(!strcmp(wsl::gpsQualityName(p.fix.quality), "RTK fixed"), "quality name");

  // RMC adds speed and course but must not replace the better GGA position.
  CHECK(feedAll(p, nmea("GNRMC,123520.00,A,4807.0000,N,01131.0000,E,2.72,084.4,230394,,,A")) ==
            wsl::NmeaParser::SENTENCE, "RMC parsed");
  CHECK(fabsf(p.fix.speed - 2.72f * 0.514444f) < 1e-3f && p.fix.courseValid && fabsf(p.fix.course - 84.4f) < 1e-3f,
        "speed %.2f course %.1f", p.fix.speed, p.fix.course);
  CHECK(fabs(p.fix.lat - (48.0 + 7.0380123 / 60.0)) < 1e-9, "RMC left the GGA position alone");

  // Southern / western hemisphere.
  feedAll(p, nmea("GPGGA,010203,3351.2340,S,15112.5670,W,1,08,1.1,12.0,M,0.0,M,,"));
  CHECK(p.fix.lat < 0 && p.fix.lon < 0 && fabs(p.fix.lat + (33.0 + 51.234 / 60.0)) < 1e-9, "S/W negative");

  // No fix: empty fields, quality 0.
  CHECK(feedAll(p, nmea("GNGGA,010204.00,,,,,0,00,99.99,,,,,,")) == wsl::NmeaParser::SENTENCE, "no-fix GGA parses");
  CHECK(!p.fix.valid && p.fix.quality == 0, "no fix reported");

  // Corruption and noise are ignored.
  const uint32_t good = p.good;
  std::string bad = nmea("GNGGA,123519.00,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,");
  bad[20] = '9';
  CHECK(feedAll(p, bad) == wsl::NmeaParser::NONE && p.good == good && p.bad == 1, "bad checksum rejected");
  CHECK(feedAll(p, "\xB5\x62\x01\x07garbage\r\n$GNGGA,no,checksum\r\n" + std::string(300, 'x')) ==
            wsl::NmeaParser::NONE, "binary and junk ignored");
  CHECK(!p.fix.valid, "junk did not create a fix");
  CHECK(feedAll(p, nmea("GPGSV,3,1,11,03,03,111,00,04,15,270,00,06,01,010,00,13,06,292,00")) ==
            wsl::NmeaParser::SENTENCE, "other sentences count as traffic");

  // A receiver that only sends RMC still yields positions.
  wsl::NmeaParser r;
  CHECK(feedAll(r, nmea("GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W")) ==
            wsl::NmeaParser::POSITION, "RMC-only position");
  CHECK(r.fix.valid && fabs(r.fix.lat - 48.1173) < 1e-6, "lat %.6f", r.fix.lat);
  feedAll(r, nmea("GPRMC,123520,V,,,,,,,230394,,"));
  CHECK(!r.fix.valid, "RMC void clears the fix");
}

// What a quad-band receiver sends for each of its ten fixes a second: long
// high-precision fields, NMEA 4.11 extras, its own sentences, and a great many
// satellite lists in between.
static void testNmeaDense() {
  wsl::NmeaParser p;
  std::string burst;
  uint32_t sentences = 0;
  for (int fix = 0; fix < 10; fix++) {
    char t[16];
    snprintf(t, sizeof(t), "0703%02d.%d00", 27 + fix / 10, fix % 10);
    burst += nmea(std::string("GNRMC,") + t + ",A,3149.30078833,N,11706.92292333,E,1.944,271.25,171226,,,R,V");
    burst += nmea(std::string("GNGGA,") + t + ",3149.30078833,N,11706.92292333,E,4,36,0.51,89.532,M,-0.335,M,1.0,0000");
    burst += nmea(std::string("PQTMEPE,2,1.000,1.000,1.000,1.414,1.732"));
    sentences += 3;
    for (const char* talker : {"GP", "GL", "GA", "GB", "GQ", "GI"}) {
      burst += nmea(std::string("GNGSA,A,3,02,05,07,13,15,18,21,24,29,30,,,0.90,0.51,0.74,1"));
      for (int part = 1; part <= 4; part++) {
        burst += nmea(std::string(talker) + "GSV,4," + std::to_string(part) +
                      ",14,02,45,311,44,05,62,041,47,07,17,177,39,13,71,150,48,1");
        sentences++;
      }
      sentences++;
    }
  }
  CHECK(burst.size() > 20000, "the burst is the size a real receiver sends in a second");
  CHECK(feedAll(p, burst) == wsl::NmeaParser::POSITION, "a dense multi-band burst gives a position");
  CHECK(p.good == sentences && p.bad == 0, "every sentence in it is read");
  CHECK(p.fix.valid && p.fix.quality == 4 && p.fix.sats == 36, "fix quality and satellites");
  CHECK(fabs(p.fix.lat - (31.0 + 49.30078833 / 60.0)) < 1e-9 && fabs(p.fix.lon - (117.0 + 6.92292333 / 60.0)) < 1e-9,
        "eight-decimal minutes keep their precision");
  CHECK(p.fix.courseValid && fabsf(p.fix.course - 271.25f) < 0.01f && fabsf(p.fix.speed - 1.0f) < 0.01f, "course and speed");
  CHECK(p.fix.timeValid && p.fix.hour == 7 && p.fix.second == 27 && p.fix.dateValid && p.fix.year == 2026, "time and date");
}

static void testNmeaTime() {
  wsl::NmeaParser p;
  CHECK(!p.fix.timeValid && !p.fix.dateValid, "no time before the first sentence");
  feedAll(p, nmea("GNGGA,123519.00,4807.0380123,N,01131.0004567,E,4,24,0.6,545.4,M,46.9,M,1.0,0000"));
  CHECK(p.fix.timeValid && p.fix.hour == 12 && p.fix.minute == 35 && p.fix.second == 19, "GGA gives the time");
  CHECK(!p.fix.dateValid, "GGA carries no date");
  feedAll(p, nmea("GNRMC,235959.50,A,4807.0000,N,01131.0000,E,2.72,084.4,171226,,,A"));
  CHECK(p.fix.hour == 23 && p.fix.minute == 59 && p.fix.second == 59, "RMC gives the time");
  CHECK(p.fix.dateValid && p.fix.year == 2026 && p.fix.month == 12 && p.fix.day == 17, "RMC gives the date");

  wsl::NmeaParser q;   // a receiver with no fix yet: empty fields, or the clock it woke up with
  feedAll(q, nmea("GNGGA,,,,,,0,00,99.99,,,,,,"));
  feedAll(q, nmea("GNRMC,,V,,,,,,,,,,N"));
  feedAll(q, nmea("GNGGA,000012.00,,,,,0,00,99.99,,,,,,"));
  feedAll(q, nmea("GNRMC,000012.00,V,,,,,,,060180,,,N"));
  CHECK(!q.fix.timeValid && !q.fix.dateValid, "time and date are not taken from a receiver without a fix");

  feedAll(q, nmea("GNRMC,12,A,4807.0000,N,01131.0000,E,2.72,084.4,3,,,A"));
  feedAll(q, nmea("GNRMC,996199.00,A,4807.0000,N,01131.0000,E,2.72,084.4,321326,,,A"));
  CHECK(!q.fix.timeValid && !q.fix.dateValid, "short and impossible time fields are ignored");

  feedAll(p, nmea("GNGGA,,,,,,0,00,99.99,,,,,,"));
  CHECK(!p.fix.timeValid, "the time goes stale when the fix is lost");
  CHECK(p.fix.dateValid, "the date is kept");
}

static int fieldCount(const char* s) {
  int n = 1;
  for (; *s; s++) n += *s == ',';
  return n;
}

static void testLog() {
  char line[251];
  const int cols = fieldCount(wsl::logHeader());
  CHECK(cols == 28, "log header has 28 columns");

  wsl::LogRow empty;
  empty.ms = 1234;
  CHECK(wsl::logLine(line, sizeof(line), empty) > 0, "an empty row is written");
  CHECK(!strcmp(line, "1234,,,,,,,,,,,,,,,,,,,,,,,,,,,0\n"), "unknown values are left blank");
  CHECK(fieldCount(line) == cols, "an empty row has as many fields as the header");

  wsl::LogRow r;
  r.ms = 4000000000u;
  r.timeValid = r.dateValid = true;
  r.year = 2026; r.month = 12; r.day = 17; r.hour = 9; r.minute = 5; r.second = 7;
  r.fix = true; r.lat = -33.8567891; r.lon = -151.2094567; r.quality = 4; r.sats = 31; r.hdop = 0.6f;
  r.courseValid = true; r.course = 359.9f;
  r.live = true; r.rssi = -66.25f;
  r.bearingValid = true; r.bearing = 140.04f; r.conf = 0.654f;
  r.rawValid = true; r.rawBearing = 133.3f; r.rawConf = 1.0f;
  for (int i = 0; i < wsl::LOG_ANTENNAS; i++) {
    r.antValid[i] = true;
    r.ant[i] = -100.5f - i;
  }
  r.posValid = true; r.posX = -1234.56f; r.posY = 987.65f;
  r.estValid = r.estGeo = true; r.estX = -1999.99f; r.estY = 1999.99f; r.estLat = -33.8612345; r.estLon = -151.2154321;
  r.readings = 56;
  const int len = wsl::logLine(line, sizeof(line), r);
  CHECK(len > 0 && len == (int)strlen(line) && line[len - 1] == '\n', "the longest row fits its buffer");
  CHECK(fieldCount(line) == cols, "a full row has as many fields as the header");
  CHECK(!strncmp(line, "4000000000,2026-12-17T09:05:07Z,-33.8567891,-151.2094567,4,31,0.6,359.9,-66.2,140.0,0.65,133.3,1.00,-100.5,",
                 strlen("4000000000,2026-12-17T09:05:07Z,-33.8567891,-151.2094567,4,31,0.6,359.9,-66.2,140.0,0.65,133.3,1.00,-100.5,")),
        "values are written in their columns");
  CHECK(strstr(line, ",-1234.56,987.65,-1999.99,1999.99,-33.8612345,-151.2154321,56\n") != nullptr, "map columns close the row");

  r.dateValid = false;
  wsl::logLine(line, sizeof(line), r);
  CHECK(!strncmp(line, "4000000000,09:05:07,", 20), "time without a date is written as a time");

  char tiny[40];
  CHECK(wsl::logLine(tiny, sizeof(tiny), r) == 0, "a row that does not fit is refused, not cut short");
}

static void testGeo() {
  const double lat0 = 47.6205, lon0 = -122.3493;
  float x, y;
  wsl::geoToLocal(lat0 + 0.001, lon0, lat0, lon0, x, y);
  CHECK(fabsf(y - 111.195f) < 0.05f && fabsf(x) < 1e-3f, "0.001 deg of latitude = %.3f m", y);
  wsl::geoToLocal(lat0, lon0 + 0.001, lat0, lon0, x, y);
  CHECK(fabsf(x - 111.195f * cosf(47.6205f * 3.14159265f / 180)) < 0.05f, "longitude shrinks with latitude: %.3f", x);
  // There and back again stays within a centimetre.
  for (float px : {-350.0f, 12.34f, 480.0f}) {
    for (float py : {-420.0f, 0.01f, 275.5f}) {
      double la, lo;
      wsl::localToGeo(px, py, lat0, lon0, la, lo);
      wsl::geoToLocal(la, lo, lat0, lon0, x, y);
      CHECK(fabsf(x - px) < 0.01f && fabsf(y - py) < 0.01f, "round trip %.3f,%.3f -> %.3f,%.3f", px, py, x, y);
    }
  }
  CHECK(!strcmp(wsl::compassName(0), "N") && !strcmp(wsl::compassName(44), "NE") && !strcmp(wsl::compassName(-90), "W") &&
            !strcmp(wsl::compassName(359), "N") && !strcmp(wsl::compassName(180), "S"), "compass names");
}


// ---------------------------------------------------------------- firmware over the wire

// Runs one update to its end, a millisecond of everybody's time per turn.
static void runUpdate(wsl::FwSender& s, fake::Bus& bus, uint32_t& now, uint32_t limitMs = 600000) {
  for (const uint32_t until = now + limitMs; s.running() && now != until;) {
    now++;
    bus.tick(now);
    s.step(bus, now);
  }
}

static void testFirmwareFiles() {
  // The checksums, against the published test values.
  CHECK(wsl::fwCrc32((const uint8_t*)"123456789", 9) == 0xCBF43926u, "crc32");
  CHECK(wsl::fwCrc32((const uint8_t*)"6789", 4, wsl::fwCrc32((const uint8_t*)"12345", 5)) == 0xCBF43926u, "crc32 in two parts");
  CHECK(wsl::fwCrc16((const uint8_t*)"123456789", 9) == 0x29B1, "crc16");
  auto shaHex = [](const std::string& in, size_t step) {
    wsl::Sha256 sha;
    for (size_t i = 0; i < in.size(); i += step) sha.add((const uint8_t*)in.data() + i, std::min(step, in.size() - i));
    uint8_t h[32];
    sha.finish(h);
    std::string out;
    char b[3];
    for (uint8_t v : h) {
      snprintf(b, sizeof(b), "%02x", v);
      out += b;
    }
    return out;
  };
  CHECK(shaHex("", 1) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 of nothing");
  CHECK(shaHex("abc", 1) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 abc");
  const std::string million(1000000, 'a');
  for (size_t step : {1000000u, 64u, 61u, 7u})
    CHECK(shaHex(million, step) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "sha256, %u at a time",
          (unsigned)step);

  // The tag is worked out by the compiler, and found again in a file.
  static constexpr wsl::FwTag tag = wsl::fwMakeTag(4, WSL_CHIP_C3, wsl::FW_ROLE_WIRED);
  static_assert(tag.version == 4 && tag.magic[0] == 'W', "the tag is a compile-time constant");
  CHECK(tag.crc == wsl_crc8((const uint8_t*)&tag, sizeof(tag) - 1), "tag check byte");

  const std::vector<uint8_t> app = fake::makeImage(WSL_CHIP_C3, 5, 300000, 1);
  wsl::FwFileInfo info;
  CHECK(wsl::fwScanImage(app.data(), app.size(), info), "a good file was turned down: %u", info.why);
  CHECK(info.chip == WSL_CHIP_C3 && info.version == 5 && info.start == 0 && info.size == app.size(), "what the file says");
  CHECK(info.crc32 == wsl::fwCrc32(app.data(), app.size()), "its crc");
  CHECK(memcmp(info.hash, &app[app.size() - 32], 32) == 0, "its hash is the one at its end");

  // A complete flash image holds the same program at 0x10000.
  const std::vector<uint8_t> whole = fake::makeFlashImage(app);
  wsl::FwFileInfo w;
  CHECK(wsl::fwScanImage(whole.data(), whole.size(), w), "a complete flash image was turned down: %u", w.why);
  CHECK(w.start == 0x10000 && w.size == info.size && w.crc32 == info.crc32 && w.version == 5, "the program inside it");

  // Something after the program does no harm.
  std::vector<uint8_t> padded = app;
  padded.resize(app.size() + 5000, 0xFF);
  CHECK(wsl::fwScanImage(padded.data(), padded.size(), w) && w.size == app.size(), "padding after the program");

  // Files that must be turned down, each for its own reason.
  auto why = [](const std::vector<uint8_t>& f) {
    wsl::FwFileInfo i;
    const bool ok = wsl::fwScanImage(f.data(), f.size(), i);
    CHECK(ok == (i.why == wsl::FW_FILE_OK), "result and reason disagree");
    return i.why;
  };
  std::mt19937 rng(5);
  std::vector<uint8_t> junk(200000);
  for (auto& b : junk) b = (uint8_t)rng();
  CHECK(why(junk) == wsl::FW_FILE_NOT_FIRMWARE, "random bytes");
  CHECK(why(std::vector<uint8_t>()) == wsl::FW_FILE_NOT_FIRMWARE, "an empty file");
  CHECK(why(std::vector<uint8_t>(10, 0xE9)) == wsl::FW_FILE_NOT_FIRMWARE, "ten bytes");
  CHECK(why(fake::makeImage(WSL_CHIP_OTHER, 5, 300000, 1)) == wsl::FW_FILE_OTHER_CHIP, "firmware for the Tab5's chip");
  CHECK(why(fake::makeImage(WSL_CHIP_C3, 5, 300000, 1, wsl::FW_ROLE_WIRED, false)) == wsl::FW_FILE_NO_TAG, "no tag");
  CHECK(why(fake::makeImage(WSL_CHIP_C3, 5, 300000, 1, wsl::FW_ROLE_REMOTE)) == wsl::FW_FILE_REMOTE, "remote node firmware");
  for (size_t cut : {(size_t)1, (size_t)32, (size_t)33, app.size() / 2, app.size() - 100}) {
    std::vector<uint8_t> shortFile(app.begin(), app.end() - cut);
    CHECK(why(shortFile) == wsl::FW_FILE_DAMAGED || why(shortFile) == wsl::FW_FILE_NOT_FIRMWARE, "cut short by %u",
          (unsigned)cut);
  }
  int caught = 0, tried = 0;
  for (size_t at = 0; at < app.size(); at += 997) {   // one wrong bit anywhere
    std::vector<uint8_t> bad = app;
    bad[at] ^= 0x04;
    tried++;
    caught += why(bad) != wsl::FW_FILE_OK;
  }
  CHECK(caught == tried, "a damaged file passed: %d of %d caught", caught, tried);
  // Files that are sound, but carry a tag that rules them out.
  // (Puts the tag in, and the checksum and the hash right again, so that only the tag is wrong.)
  auto withTag = [](std::vector<uint8_t> f, const wsl::FwTag& t) {
    memcpy(&f[32 + 600], &t, sizeof(t));
    const size_t body = f.size() - 32;
    uint8_t sum = 0xEF;
    size_t pos = 24;
    for (int sgm = 0; sgm < 3; sgm++) {
      const uint32_t l = wsl::fwLe32(&f[pos + 4]);
      pos += 8;
      for (uint32_t i = 0; i < l; i++) sum ^= f[pos + i];
      pos += l;
    }
    f[body - 1] = sum;
    wsl::Sha256 sha;
    sha.add(f.data(), body);
    sha.finish(&f[body]);
    return f;
  };
  // A tag for one chip in firmware for another.
  {
    const std::vector<uint8_t> bare = fake::makeImage(WSL_CHIP_C6, 5, 300000, 1, wsl::FW_ROLE_WIRED, false);
    const std::vector<uint8_t> mixed = withTag(bare, wsl::fwMakeTag(5, WSL_CHIP_C3, wsl::FW_ROLE_WIRED));
    CHECK(why(mixed) == wsl::FW_FILE_MIXED_UP, "tag and header name different chips: %u", why(mixed));
  }
  // Node firmware that talks to the Tab5 in another way than this one does.
  for (int d : {+1, -1}) {
    wsl::FwTag t = wsl::fwMakeTag(9, WSL_CHIP_C3, wsl::FW_ROLE_WIRED);
    t.proto = (uint8_t)(WSL_PROTO_VERSION + d);
    t.crc = wsl_crc8((const uint8_t*)&t, sizeof(t) - 1);
    const uint8_t got = why(withTag(app, t));
    CHECK(got == (d > 0 ? wsl::FW_FILE_TOO_NEW : wsl::FW_FILE_TOO_OLD), "protocol %+d: turned down as %u", d, got);
  }
  CHECK(why(withTag(app, wsl::fwMakeTag(9, WSL_CHIP_C3, wsl::FW_ROLE_WIRED))) == wsl::FW_FILE_OK, "a tag put in afterwards");
}

static void testFirmwareIdentity() {
  const uint8_t P1 = 6, P2 = 7, Q1 = 10, Q2 = 8;   // two pairs of pins
  const uint32_t A = 0x1111aaaa, B = 0x2222bbbb, C = 0x3333cccc, D = 0x4444dddd;   // fingerprints: one for each build
  enum How { USB, UPDATE, TRIAL };   // how the running firmware got there; TRIAL: as an update, not yet told to stay
  // What the node does at every start.
  const auto boot = [](wsl::NodeStore& s, uint8_t id, uint8_t sda, uint8_t scl, uint32_t fp, How how) {
    const wsl::NodeIdent me = wsl::identBoot(s, id, sda, scl, fp, how == USB);
    if (how != TRIAL) wsl::identSettle(s, fp);
    return me;
  };
  // ...and a whole update that goes well: the old firmware's last act, then the new one.
  const auto update = [&](wsl::NodeStore& s, const wsl::NodeIdent& before, uint8_t id, uint8_t sda, uint8_t scl, uint32_t fp) {
    wsl::identCarry(s, before);
    const wsl::NodeIdent me = boot(s, id, sda, scl, fp, TRIAL);
    wsl::identSettle(s, fp);   // told to stay
    return me;
  };

  // Fresh from a USB flash: what the firmware was built for.
  {
    wsl::NodeStore s;
    wsl::NodeIdent me = boot(s, 3, P1, P2, A, USB);
    CHECK(me.id == 3 && me.sda == P1 && me.scl == P2, "a fresh node is what it was built as");
    CHECK(s.hasUsb && s.usbId == 3 && s.hasFp && s.fp == A && !s.hasId && !s.keep, "and remembers that");
    const wsl::NodeStore was = s;
    me = boot(s, 3, P1, P2, A, USB);
    const bool same = was.hasId == s.hasId && was.id == s.id && was.hasUsb == s.hasUsb && was.usbId == s.usbId &&
                      was.hasPins == s.hasPins && was.sda == s.sda && was.scl == s.scl && was.hasFp == s.hasFp &&
                      was.fp == s.fp && was.keep == s.keep;
    CHECK(me.id == 3 && same, "the next start changes nothing in its settings");
  }
  // Coming from version 3, whose settings held the number it was built for and perhaps one from the console.
  {
    wsl::NodeStore s;
    s.hasUsb = true;
    s.usbId = 3;
    s.hasId = true;
    s.id = 5;
    CHECK(boot(s, 3, Q1, Q2, A, USB).id == 5, "version 3's console id, same build number");
    wsl::NodeStore s2;
    s2.hasUsb = true;
    s2.usbId = 3;
    s2.hasId = true;
    s2.id = 5;
    const wsl::NodeIdent me = boot(s2, 2, Q1, Q2, A, USB);
    CHECK(me.id == 2 && me.sda == Q1 && !s2.hasId, "version 3's console id, firmware for another number");
  }
  // An id set from the console sticks, until firmware built for another id is flashed over USB.
  {
    wsl::NodeStore s;
    boot(s, 3, P1, P2, A, USB);
    s.hasId = true;
    s.id = 5;   // "id 5" on the console
    CHECK(boot(s, 3, P1, P2, A, USB).id == 5, "console id");
    CHECK(boot(s, 3, P1, P2, A, USB).id == 5, "console id, next start");
    CHECK(boot(s, 3, P1, P2, B, USB).id == 5, "console id, after another build for the same number over USB");
    CHECK(boot(s, 2, P1, P2, C, USB).id == 2 && !s.hasId, "firmware built for another id, flashed over USB");
  }
  // An update from the Tab5: the file was built as node 0 with other pins, the node stays 5 on its own.
  {
    wsl::NodeStore s;
    boot(s, 3, P1, P2, A, USB);
    s.hasId = true;
    s.id = 5;
    const wsl::NodeIdent before = boot(s, 3, P1, P2, A, USB);
    wsl::identCarry(s, before);                                // old firmware, about to restart
    wsl::NodeIdent me = boot(s, 0, Q1, Q2, B, TRIAL);          // new firmware, on trial
    CHECK(me.id == 5 && me.sda == P1 && me.scl == P2, "an update changed who the node is: %u %u %u", me.id, me.sda, me.scl);
    CHECK(s.keep, "still on trial");
    me = boot(s, 0, Q1, Q2, B, TRIAL);                         // (looked at again during the trial)
    CHECK(me.id == 5 && s.keep, "a second look during the trial");
    wsl::identSettle(s, B);                                    // told to stay
    CHECK(!s.keep, "settled");
    me = boot(s, 0, Q1, Q2, B, UPDATE);                        // every start after that
    CHECK(me.id == 5 && me.sda == P1 && me.scl == P2, "and at the next start: %u %u %u", me.id, me.sda, me.scl);
    me = update(s, me, 7, P1, P2, C);                          // a second update, built differently again
    CHECK(me.id == 5 && me.sda == P1 && me.scl == P2, "a second update");
    // Then somebody flashes a build for node 2 over USB: that is meant.
    me = boot(s, 2, P1, P2, D, USB);
    CHECK(me.id == 2 && me.sda == P1 && me.scl == P2, "USB flash after updates: %u", me.id);
    // ...and one for the other wiring.
    me = boot(s, 2, Q1, Q2, A, USB);
    CHECK(me.id == 2 && me.sda == Q1 && me.scl == Q2, "USB flash for other pins");
  }
  // Node 3 takes an update built as node 0 for the other pins, and stays node 3. After that a USB
  // flash means what it says again - whichever build it is, the very one that came as the update included.
  for (uint32_t usbBuild : {B, C}) {
    wsl::NodeStore s;
    wsl::NodeIdent me = boot(s, 3, Q1, Q2, A, USB);
    me = update(s, me, 0, P1, P2, B);
    CHECK(me.id == 3 && me.sda == Q1 && me.scl == Q2, "node 3 after an update built as node 0: %u", me.id);
    me = boot(s, 0, P1, P2, B, UPDATE);
    CHECK(me.id == 3 && me.sda == Q1, "and at its next start: %u", me.id);
    me = boot(s, 0, P1, P2, usbBuild, USB);
    CHECK(me.id == 0 && me.sda == P1 && me.scl == P2, "USB flash of %s after an update: node %u, pins %u %u",
          usbBuild == B ? "the same build" : "another build", me.id, me.sda, me.scl);
    me = boot(s, 0, P1, P2, usbBuild, USB);
    CHECK(me.id == 0 && me.sda == P1, "and stays that way");
  }
  // A flashing tool that writes the program only, and leaves the chip's record saying "came as an update":
  // the fingerprint gives it away.
  {
    wsl::NodeStore s;
    wsl::NodeIdent me = boot(s, 3, Q1, Q2, A, USB);
    me = update(s, me, 0, P1, P2, B);
    me = update(s, me, 0, P1, P2, C);
    me = boot(s, 1, P1, P2, D, UPDATE);
    CHECK(me.id == 1 && me.sda == P1, "program-only flash: node %u, sda %u", me.id, me.sda);
    CHECK(boot(s, 1, P1, P2, D, UPDATE).id == 1, "program-only flash, next start");
  }
  // New firmware that fails its trial: the old one comes back as the node it was.
  {
    wsl::NodeStore s;
    boot(s, 3, P1, P2, A, USB);
    s.hasId = true;
    s.id = 5;
    const wsl::NodeIdent before = boot(s, 3, P1, P2, A, USB);
    wsl::identCarry(s, before);
    boot(s, 0, Q1, Q2, B, TRIAL);                            // new firmware starts, is never told to stay
    wsl::NodeIdent me = boot(s, 3, P1, P2, A, USB);          // old firmware again
    CHECK(me.id == 5 && me.sda == P1 && me.scl == P2 && !s.keep && s.fp == A, "after falling back: %u", me.id);
    me = boot(s, 3, P1, P2, A, USB);
    CHECK(me.id == 5, "and at the next start");
  }
  // The same, where the old firmware had itself come as an update.
  {
    wsl::NodeStore s;
    wsl::NodeIdent me = boot(s, 3, Q1, Q2, A, USB);
    me = update(s, me, 0, P1, P2, B);
    wsl::identCarry(s, me);
    boot(s, 7, P1, P2, C, TRIAL);
    me = boot(s, 0, P1, P2, B, UPDATE);
    CHECK(me.id == 3 && me.sda == Q1 && !s.keep && s.fp == B, "falling back to firmware that was an update: %u", me.id);
    CHECK(boot(s, 0, P1, P2, B, UPDATE).id == 3, "and at the next start");
  }
  // Power lost after the note was written but before the new firmware was made the one to start.
  {
    wsl::NodeStore s;
    const wsl::NodeIdent before = boot(s, 3, P1, P2, A, USB);
    wsl::identCarry(s, before);
    const wsl::NodeIdent me = boot(s, 3, P1, P2, A, USB);
    CHECK(me.id == 3 && !s.keep, "power lost at the last moment");
  }
  // Power lost after new firmware was told to stay, before it had noted that in its settings.
  {
    wsl::NodeStore s;
    const wsl::NodeIdent before = boot(s, 3, P1, P2, A, USB);
    wsl::identCarry(s, before);
    boot(s, 0, Q1, Q2, B, TRIAL);
    const wsl::NodeIdent me = boot(s, 0, Q1, Q2, B, UPDATE);   // starts again, no longer on trial
    CHECK(me.id == 3 && me.sda == P1 && !s.keep && s.fp == B, "power lost just after being kept: %u", me.id);
    CHECK(boot(s, 0, Q1, Q2, B, UPDATE).id == 3, "and at the start after that");
  }
  // Flashed over USB while an update was still on trial: the USB flash is what counts.
  {
    wsl::NodeStore s;
    const wsl::NodeIdent before = boot(s, 3, P1, P2, A, USB);
    wsl::identCarry(s, before);
    boot(s, 0, Q1, Q2, B, TRIAL);
    const wsl::NodeIdent me = boot(s, 2, Q1, Q2, C, USB);
    CHECK(me.id == 2 && me.sda == Q1 && !s.keep, "USB flash during a trial: node %u, sda %u", me.id, me.sda);
  }
}

static void testFirmwareUpdate() {
  const std::vector<uint8_t> v4 = fake::makeImage(WSL_CHIP_C3, 4, 420000, 11);
  const std::vector<uint8_t> v5 = fake::makeImage(WSL_CHIP_C3, 5, 431000, 12);
  wsl::FwFileInfo f5;
  wsl::fwScanImage(v5.data(), v5.size(), f5);

  struct Case {
    const char* name;
    uint32_t maxHz;
    double loss;
    uint32_t wantHz;
  };
  const Case cases[] = {
      {"clean wiring", 400000, 0, 400000},
      {"wiring good for 200 kHz", 200000, 0, 200000},
      {"wiring good for 100 kHz only", 100000, 0, 100000},
      {"one exchange in 50 lost", 400000, 0.02, 400000},
      {"one exchange in 12 lost", 400000, 0.08, 0},
  };
  for (const Case& c : cases) {
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[3] = &node;
    bus.maxHz = c.maxHz;
    bus.loss = c.loss;
    uint32_t now = 5000;
    wsl::FwSender s;
    s.start(3, v5.data(), f5.size, f5.crc32, f5.chip, now);
    const uint32_t t0 = now;
    runUpdate(s, bus, now);
    CHECK(s.ok(), "%s: failed, why %u (node error %u) at %u of %u", c.name, s.why, s.nodeError, s.sent, s.size);
    CHECK(node.running == 1 && node.version == 5 && node.slotImage[1] == v5, "%s: the node does not run what was sent", c.name);
    CHECK(node.slotImage[0] == v4, "%s: the old firmware was touched", c.name);
    CHECK(!node.trial && node.restarts == 1, "%s: trial %d, restarts %d", c.name, node.trial, node.restarts);
    CHECK(bus.hz == wsl::FwSender::NORMAL_HZ, "%s: the bus was left at %u Hz", c.name, bus.hz);
    if (c.wantHz) CHECK(s.hz == wsl::FwSender::NORMAL_HZ, "%s: sender still reports %u Hz", c.name, s.hz);
    printf("firmware  %-30s ok: %u pieces, %u repeats, %.0f s of bus time\n", c.name, (f5.size + 239) / 240, s.errors,
           bus.wireMs / 1000);
    (void)t0;
  }

  // The speed it settles on. (Looked at half-way, since the bus goes back to normal at the end.)
  for (const Case& c : cases) {
    if (!c.wantHz) continue;
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    bus.maxHz = c.maxHz;
    bus.loss = c.loss;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    while (s.running() && s.sent < f5.size / 2) {
      now++;
      bus.tick(now);
      s.step(bus, now);
    }
    CHECK(s.hz == c.wantHz && bus.hz == c.wantHz, "%s: sending at %u Hz, expected %u", c.name, s.hz, c.wantHz);
  }

  // The same firmware again ("send it anyway"): the slot changes, so it counts.
  {
    fake::Node node(WSL_CHIP_C3, v5);
    fake::Bus bus;
    bus.nodes[1] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(1, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.ok() && node.running == 1, "sending the firmware it already runs: why %u", s.why);
    // And a second update lands in the first slot again.
    wsl::FwFileInfo f4;
    wsl::fwScanImage(v4.data(), v4.size(), f4);
    s.start(1, v4.data(), f4.size, f4.crc32, f4.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.ok() && node.running == 0 && node.version == 4, "a second update: why %u", s.why);
  }

  // Firmware for another board: refused before anything is erased.
  {
    const std::vector<uint8_t> c6 = fake::makeImage(WSL_CHIP_C6, 5, 300000, 13);
    wsl::FwFileInfo f;
    wsl::fwScanImage(c6.data(), c6.size(), f);
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, c6.data(), f.size, f.crc32, f.chip, now);
    runUpdate(s, bus, now);
    CHECK(!s.ok() && s.why == wsl::FW_WHY_REFUSED && s.nodeError == WSL_FW_ERR_CHIP, "wrong board: why %u, error %u", s.why,
          s.nodeError);
    CHECK(node.begins == 0 && node.restarts == 0 && !node.rx->busy() && node.version == 4, "wrong board: the node was disturbed");
  }
  // Too big for the node's spare slot.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    node.room = node.rx->room = 400000;
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.why == wsl::FW_WHY_REFUSED && s.nodeError == WSL_FW_ERR_SIZE && node.begins == 0, "too big: why %u, error %u", s.why,
          s.nodeError);
  }
  // A node whose firmware predates all this, and an empty address.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    node.canUpdate = false;
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.why == wsl::FW_WHY_SILENT && now < 12000, "old node: why %u after %u ms", s.why, now);
    s.start(6, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.why == wsl::FW_WHY_SILENT, "nobody there: why %u", s.why);
  }
  // What arrives is not what was sent (here: the Tab5 names the wrong checksum).
  {
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32 ^ 1, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.why == wsl::FW_WHY_REFUSED && s.nodeError == WSL_FW_ERR_CRC, "bad checksum: why %u, error %u", s.why, s.nodeError);
    for (int i = 0; i < 3000; i++) bus.tick(++now);   // told to give up, it restarts
    CHECK(node.running == 0 && node.version == 4 && node.restarts == 1 && !node.rx->busy(), "bad checksum: the node is not back at work");
  }
  // Something that is not firmware at all, sent anyway: the node's own check stops it.
  {
    std::vector<uint8_t> junk(300000, 0x55);
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, junk.data(), (uint32_t)junk.size(), wsl::fwCrc32(junk.data(), junk.size()), WSL_CHIP_C3, now);
    runUpdate(s, bus, now);
    CHECK(s.why == wsl::FW_WHY_REFUSED && s.nodeError == WSL_FW_ERR_IMAGE && node.running == 0, "junk: why %u, error %u", s.why,
          s.nodeError);
  }
  // Flash that will not take it.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    node.flashBroken = true;
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.why == wsl::FW_WHY_REFUSED && s.nodeError == WSL_FW_ERR_WRITE, "broken flash: why %u, error %u", s.why, s.nodeError);
  }
  // New firmware that cannot use the bus: the node falls back by itself, and the Tab5 says so.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    node.nextFirmwareDead = true;
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.why == wsl::FW_WHY_OLD, "dead firmware: why %u", s.why);
    CHECK(node.running == 0 && node.version == 4 && !node.dead && node.restarts == 2, "dead firmware: the node did not fall back");
    // It is as good as before: the next update goes through.
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.ok() && node.version == 5, "an update after a fall-back: why %u", s.why);
  }
  // Stopped half-way by the user: the node restarts into what it had.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    while (s.running() && s.sent < f5.size / 2) {
      now++;
      bus.tick(now);
      s.step(bus, now);
    }
    s.stop(bus);
    CHECK(!s.running() && s.why == wsl::FW_WHY_STOPPED && bus.hz == wsl::FwSender::NORMAL_HZ, "stop: why %u", s.why);
    for (int i = 0; i < 3000; i++) bus.tick(++now);
    CHECK(node.restarts == 1 && node.running == 0 && node.version == 4 && !node.rx->busy(), "stop: restarts %d", node.restarts);
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.ok() && node.version == 5, "an update after a stop: why %u", s.why);
  }
  // The Tab5 disappears half-way: after ten seconds the node goes back to work.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    while (s.running() && s.sent < f5.size / 3) {
      now++;
      bus.tick(now);
      s.step(bus, now);
    }
    CHECK(node.rx->busy(), "half-way: the node should be taking firmware");
    for (int i = 0; i < 9000; i++) bus.tick(++now);
    CHECK(node.restarts == 0, "left alone: gave up too soon");
    for (int i = 0; i < 4000; i++) bus.tick(++now);
    CHECK(node.restarts == 1 && node.version == 4 && !node.rx->busy(), "left alone: restarts %d", node.restarts);
  }
  // Stopped while the node is off the bus making room: it cannot hear that. It
  // gives up by itself after a while...
  {
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    while (s.running() && !(node.begins && !node.up)) {
      now++;
      bus.tick(now);
      s.step(bus, now);
    }
    s.stop(bus);
    CHECK(s.why == wsl::FW_WHY_STOPPED, "stop while making room: why %u", s.why);
    for (int i = 0; i < 9000; i++) bus.tick(++now);
    CHECK(node.rx->busy() && node.restarts == 0, "stop while making room: the node heard a stop it could not have heard");
    for (int i = 0; i < 6000; i++) bus.tick(++now);
    CHECK(!node.rx->busy() && node.restarts == 1 && node.version == 4, "stop while making room: restarts %d", node.restarts);
  }
  // ...and "try again" straight away finds it, wherever it has got to.
  for (int wait : {0, 1500, 4000}) {
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    while (s.running() && !(node.begins && !node.up)) {
      now++;
      bus.tick(now);
      s.step(bus, now);
    }
    s.stop(bus);
    for (int i = 0; i < wait; i++) bus.tick(++now);
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.ok() && node.version == 5, "trying again %d ms after a stop: why %u, error %u", wait, s.why, s.nodeError);
  }
  // Stopped half-way, and tried again at once: the node is restarting, and gets the time for it.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    node.bootMs = 4000;
    fake::Bus bus;
    bus.nodes[5] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(5, v5.data(), f5.size, f5.crc32, f5.chip, now);
    while (s.running() && s.sent < f5.size / 2) {
      now++;
      bus.tick(now);
      s.step(bus, now);
    }
    s.stop(bus);
    s.start(5, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.ok() && node.version == 5 && node.restarts == 2, "trying again while it restarts: why %u", s.why);
  }
  // Being asked is not being told to stay. New firmware whose "stay" never arrives goes back
  // to the old one, however often it was asked how it is doing...
  {
    struct NoKeepBus : fake::Bus {
      int dropped = 0;
      bool send(uint8_t node, const uint8_t* f, size_t n) override {
        if (n == 2 && f[0] == WSL_CMD_FW_KEEP) {
          dropped++;
          return true;
        }
        return fake::Bus::send(node, f, n);
      }
    };
    fake::Node node(WSL_CHIP_C3, v4);
    NoKeepBus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.why == wsl::FW_WHY_OLD && bus.dropped > 20, "never told to stay: why %u after %d tries", s.why, bus.dropped);
    CHECK(node.running == 0 && node.version == 4 && node.restarts == 2 && !node.trial, "never told to stay: runs version %u",
          node.version);
  }
  // ...and so does firmware that hears the bus but cannot make itself heard on it.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    node.nextFirmwareMute = true;
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.why == wsl::FW_WHY_OLD, "mute firmware: why %u", s.why);
    CHECK(node.running == 0 && node.version == 4 && node.restarts == 2, "mute firmware: the node did not fall back");
  }
  // The Tab5 is gone before it could say "stay", and comes back with the next update
  // while the trial is still on: the firmware is told to stay first, then takes the new one.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    while (s.running() && !(node.trial && node.up)) {
      now++;
      bus.tick(now);
      s.step(bus, now);
    }
    CHECK(node.trial && node.version == 5, "the new firmware should be up, on trial");
    wsl::FwFileInfo f4;
    wsl::fwScanImage(v4.data(), v4.size(), f4);
    s.start(0, v4.data(), f4.size, f4.crc32, f4.chip, now);
    runUpdate(s, bus, now);
    CHECK(s.ok() && node.version == 4 && node.running == 0 && node.restarts == 2 && !node.trial,
          "an update for a node on trial: why %u, restarts %d", s.why, node.restarts);
  }
  // The node loses power half-way: the Tab5 notices rather than waiting for ever.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    fake::Bus bus;
    bus.nodes[0] = &node;
    uint32_t now = 0;
    wsl::FwSender s;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    while (s.running() && s.sent < f5.size / 3) {
      now++;
      bus.tick(now);
      s.step(bus, now);
    }
    bus.nodes[0] = nullptr;
    const uint32_t t0 = now;
    runUpdate(s, bus, now);
    CHECK(!s.ok() && s.why == wsl::FW_WHY_LINK && now - t0 < 12000, "node gone: why %u after %u ms", s.why, now - t0);
    // ...or it restarts (a brown-out) and is there again, with nothing of the update left.
    fake::Node again(WSL_CHIP_C3, v4);
    bus.nodes[0] = &again;
    s.start(0, v5.data(), f5.size, f5.crc32, f5.chip, now);
    while (s.running() && s.sent < f5.size / 3) {
      now++;
      bus.tick(now);
      s.step(bus, now);
    }
    again.wantRestart = true;
    runUpdate(s, bus, now);
    CHECK(!s.ok() && s.why == wsl::FW_WHY_RESTARTED, "node restarted: why %u", s.why);
  }

  // The receiver on its own: only the piece it is waiting for gets in.
  {
    fake::Node node(WSL_CHIP_C3, v4);
    uint32_t now = 0;
    WslFwBegin b = {f5.size, f5.crc32, WSL_CHIP_C3, 0};
    node.rx->begin(b, now);
    for (int i = 0; i < 3000; i++) node.tick(++now);
    WslFwResp r = {};
    node.rx->status(r, now);
    CHECK(r.state == WSL_FW_RECEIVING && r.offset == 0, "receiver: state %u", r.state);
    auto piece = [&](uint32_t off, uint32_t n, bool spoil) {
      uint8_t f[WSL_FW_FRAME_MAX];
      f[0] = WSL_CMD_FW_DATA;
      f[1] = (uint8_t)off;
      f[2] = (uint8_t)(off >> 8);
      f[3] = (uint8_t)(off >> 16);
      memcpy(f + 4, &v5[off], n);
      const uint16_t c = wsl::fwCrc16(f, 4 + n);
      f[4 + n] = (uint8_t)c;
      f[5 + n] = (uint8_t)(c >> 8);
      if (spoil) f[20] ^= 1;
      node.rx->data(f, (int)(6 + n), now);
      node.tick(++now);
      WslFwResp s = {};
      node.rx->status(s, now);
      return s.offset;
    };
    CHECK(piece(240, 240, false) == 0, "receiver: took a piece from further on");
    CHECK(piece(0, 240, true) == 0, "receiver: took a damaged piece");
    CHECK(piece(0, 240, false) == 240, "receiver: refused the right piece");
    CHECK(piece(0, 240, false) == 240, "receiver: took the same piece twice");
    CHECK(piece(240, 100, false) == 340, "receiver: refused a short piece");
    CHECK(piece(340, 240, false) == 580, "receiver: refused the piece after a short one");
    node.rx->end(now);   // too early: not everything is there
    node.tick(++now);
    node.rx->status(r, now);
    CHECK(r.state == WSL_FW_RECEIVING, "receiver: accepted the end before it had everything");
    CHECK(piece(f5.size - 100, 240, false) == 580, "receiver: took a piece that runs past the end");
  }
}

// What the Tab5 would make of a firmware file.
static int describeFiles(int argc, char** argv) {
  static const char* const WHY[] = {"usable",          "not ESP32 firmware",        "for a chip no node uses",
                                    "damaged",         "no node tag",               "for a remote node",
                                    "tag and header disagree", "needs newer Tab5 firmware", "too old for this Tab5 firmware"};
  static const char* const CHIP[] = {"?", "ESP32-C3", "ESP32-S3", "ESP32-C6"};
  int bad = 0;
  for (int i = 1; i < argc; i++) {
    FILE* f = fopen(argv[i], "rb");
    if (!f) {
      printf("%s: cannot be opened\n", argv[i]);
      bad++;
      continue;
    }
    std::vector<uint8_t> d;
    uint8_t buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) d.insert(d.end(), buf, buf + n);
    fclose(f);
    wsl::FwFileInfo info;
    wsl::fwScanImage(d.data(), d.size(), info);
    printf("%s: %s", argv[i], WHY[info.why]);
    if (info.chip) printf(", %s", CHIP[info.chip & 3]);
    if (info.version) printf(", version %u", info.version);
    if (info.size)
      printf(", program at 0x%X, %u bytes, hash %02x%02x%02x%02x", (unsigned)info.start, (unsigned)info.size, info.hash[0],
             info.hash[1], info.hash[2], info.hash[3]);
    printf("\n");
    bad += !info.ok();
  }
  return bad ? 1 : 0;
}

int main(int argc, char** argv) {
  if (argc > 1) return describeFiles(argc, argv);
  testFrames();
  testNmea();
  testNmeaDense();
  testNmeaTime();
  testLog();
  testGeo();
  testBearing();
  testSpinCal();
  testFilter();
  testSlowSender();
  testBle();
  testMap();
  testProto();
  testFirmwareFiles();
  testFirmwareIdentity();
  testFirmwareUpdate();
  printf(failures ? "\n%d FAILURE(S)\n" : "\nall tests passed\n", failures);
  return failures ? 1 : 0;
}
