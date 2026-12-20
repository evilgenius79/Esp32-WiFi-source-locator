// WiFi Source Locator - sensor node (Seeed XIAO ESP32-C3 / S3 / C6)
//
// Passively sniffs 802.11 frames and reports who is transmitting and how
// strongly. It never joins or talks to the networks it listens to; the only
// thing it ever transmits is small ESP-NOW broadcasts between a relay node and
// remote nodes, and only when remote nodes are in use.
//
// A wired node can listen for Bluetooth LE advertisements instead, when the
// Tab5 asks for that (see "Bluetooth LE" below). Then it transmits nothing.
//
// Wired build:  I2C slave on the XIAO's SDA/SCL pins (D4/D5), polled by the Tab5.
//               Build with -DSAME_SIDE_WIRING to use D10/D8 instead (see below).
//               It also takes new firmware from the Tab5 over those wires
//               (see "New firmware" below, and wsl_fw.h).
// Remote build (-DNODE_REMOTE=1): no wires; takes its orders from, and reports
// to, a wired relay node over ESP-NOW.
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_log.h>
#include <esp_now.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_random.h>
#include <esp_wifi.h>

#include "wsl_frame.h"
#include "wsl_fw.h"
#include "wsl_proto.h"

// Goes up with every release. The Tab5 shows it, and offers a firmware file
// from its SD card to the nodes that run something older.
#define NODE_FW_VERSION 4

#ifndef NODE_ID
#define NODE_ID 0
#endif
#ifndef NODE_REMOTE
#define NODE_REMOTE 0
#endif
// The Bluetooth LE mode. Wired nodes only: a remote node needs its WiFi radio
// to hear its orders. -DNODE_BLE=0 leaves it out.
#ifndef NODE_BLE
#define NODE_BLE (!NODE_REMOTE)
#endif
#if NODE_BLE
#include <esp_bt.h>

#include "wsl_ble.h"
#endif

// I2C pins. By default the XIAO's labelled SDA and SCL pins, D4 and D5, which
// are on the opposite edge from 5V and GND. -DSAME_SIDE_WIRING moves them to
// D10 (SDA) and D8 (SCL), on the same edge as 5V and GND, so all four wires
// leave one side of the board. D9 is skipped on purpose: on the XIAO C3 it is
// the BOOT pin, and a busy bus line there can stop the board from starting.
// -DNODE_SDA_PIN=.. and -DNODE_SCL_PIN=.. pick any other pair.
#if defined(SAME_SIDE_WIRING) && !defined(NODE_SDA_PIN) && !defined(NODE_SCL_PIN)
#define NODE_SDA_PIN D10
#define NODE_SCL_PIN D8
#endif
#ifndef NODE_SDA_PIN
#define NODE_SDA_PIN SDA
#endif
#ifndef NODE_SCL_PIN
#define NODE_SCL_PIN SCL
#endif

#if CONFIG_IDF_TARGET_ESP32C3
#define NODE_CHIP WSL_CHIP_C3
#elif CONFIG_IDF_TARGET_ESP32S3
#define NODE_CHIP WSL_CHIP_S3
#elif CONFIG_IDF_TARGET_ESP32C6
#define NODE_CHIP WSL_CHIP_C6
#else
#define NODE_CHIP WSL_CHIP_OTHER
#endif

// What the Tab5 looks for in a firmware file before it sends it to anybody:
// the version, the board, and whether it is for a wired node at all.
extern const wsl::FwTag wslFwTag;
const wsl::FwTag wslFwTag __attribute__((used)) =
    wsl::fwMakeTag(NODE_FW_VERSION, NODE_CHIP, NODE_REMOTE ? wsl::FW_ROLE_REMOTE : wsl::FW_ROLE_WIRED);

// The version this firmware reports is read out of that tag as it sits in
// flash - which is also what keeps the linker from dropping it as unused.
static uint16_t fwVersionRunning() {
  const volatile wsl::FwTag* t = &wslFwTag;
  return t->version;
}

#define MAX_DEVICES   96
#define DEV_STALE_MS  120000u
#define MAX_CHANNEL   13

struct Device {
  bool used;
  uint8_t mac[6];
  bool rssiOnCh;      // level was measured on the device's own channel
  int16_t rssiQ;      // smoothed level in 1/16 dB
  int8_t bestRssi;
  uint8_t channel;    // Bluetooth devices: address class and type instead (wsl_ble_info)
  uint8_t kind;
  uint8_t ssidLen;
  char ssid[32];      // network name, or a Bluetooth device's own name
  uint16_t count;
  uint32_t lastMs;
};

static Device devices[MAX_DEVICES];
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static Preferences prefs;

static uint8_t nodeId = NODE_ID;          // 0..7 (remote nodes report as 8 + nodeId)
static uint8_t sdaPin = NODE_SDA_PIN, sclPin = NODE_SCL_PIN;   // as built, unless carried across an update
static volatile uint8_t curChannel = 1;   // 0 while listening for Bluetooth
static bool bleMode = false;              // this start-up listens for Bluetooth LE, not WiFi
static bool bleFailed = false;            // ...or would, had the Bluetooth radio started

// Requested configuration (written from I2C / ESP-NOW context, applied in loop()).
static WslModeArgs wantCfg = {WSL_MODE_SCAN, 1, {0}, 0, 25};
static volatile bool cfgDirty = true;

// Active configuration.
static uint8_t mode = WSL_MODE_IDLE;
static uint8_t flags = 0;
static uint8_t target[6];
static uint32_t hopMs = 250;
static uint32_t lastHopMs = 0;

// Target accumulators (guarded by mux).
static uint16_t trkCount = 0;
static int32_t trkSum = 0;
static int8_t trkMax = -128;
static uint32_t trkLastMs = 0;
static bool trkEver = false;
static uint8_t trkSeq = 0;
static uint8_t trkGen = 0;          // bumped whenever the accumulators are restarted

// Reports relayed from remote nodes (guarded by mux).
#define RQ_SIZE 16
static WslRemoteEntry rq[RQ_SIZE];
static uint8_t rqHead = 0, rqCount = 0;

// Prepared I2C response. What a reply hands over is only taken off the books
// when the Tab5 actually fetches it, so a poll that has to be repeated loses
// nothing. (Touched only by the I2C callbacks.)
static uint8_t resp[sizeof(WslDevResp)];
static size_t respLen = 0;
static bool sentTrack = false;
static uint16_t sentCount = 0;
static int32_t sentSum = 0;
static uint8_t sentGen = 0, sentRemote = 0;
static volatile uint32_t lastCmdMs = 0;   // last valid command from the Tab5

// Milliseconds from t to now, or 0 if t is the newer of the two (another task
// stamped it after `now` was read).
static inline uint32_t since(uint32_t now, uint32_t t) {
  const int32_t d = (int32_t)(now - t);
  return d < 0 ? 0 : (uint32_t)d;
}

static uint32_t lastBeaconMs = 0;   // relay: last beacon sent; remote: last beacon heard
static bool beaconHeard = false;

// ---------------------------------------------------------------- who this node is
//
// Its number and pins, as kept in its settings (the rules are in wsl_fw.h).

static wsl::NodeStore loadStore() {
  wsl::NodeStore s;
  s.hasId = prefs.isKey("id");
  s.id = prefs.getUChar("id", 0);
  s.hasUsb = prefs.isKey("bid");
  s.usbId = prefs.getUChar("bid", 0);
  s.hasPins = prefs.isKey("sda") && prefs.isKey("scl");
  s.sda = prefs.getUChar("sda", 0);
  s.scl = prefs.getUChar("scl", 0);
  s.hasFp = prefs.isKey("fp");
  s.fp = prefs.getUInt("fp", 0);
  s.keep = prefs.getUChar("keep", 0) != 0;
  return s;
}

// Writes what changed. The order matters if the power goes half-way: the
// fingerprint is written after the values it vouches for, and the "keep" note
// is set last and removed last.
static void saveStore(const wsl::NodeStore& was, const wsl::NodeStore& s) {
  if (was.hasId && !s.hasId) prefs.remove("id");
  if (s.hasId && (!was.hasId || was.id != s.id)) prefs.putUChar("id", s.id);
  if (s.hasUsb && (!was.hasUsb || was.usbId != s.usbId)) prefs.putUChar("bid", s.usbId);
  if (s.hasPins && (!was.hasPins || was.sda != s.sda || was.scl != s.scl)) {
    prefs.putUChar("sda", s.sda);
    prefs.putUChar("scl", s.scl);
  }
  if (s.hasFp && (!was.hasFp || was.fp != s.fp)) prefs.putUInt("fp", s.fp);
  if (s.keep && !was.keep) prefs.putUChar("keep", 1);
  if (!s.keep && was.keep) prefs.remove("keep");
}

// Did the running firmware come over USB? The flashing tool resets the chip's
// record of which firmware slot to start, which leaves the running slot's
// state "undefined"; firmware that came as an update from the Tab5 is "new",
// then "on trial", then "valid".
static bool flashedOverUsb() {
#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  return running && esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_UNDEFINED;
#else
  return false;   // the record does not tell: the fingerprint has to do
#endif
}

// A fingerprint of the firmware that is running: it differs from build to build.
static uint32_t firmwarePrint() {
  uint32_t fp = 0;
  memcpy(&fp, esp_app_get_description()->app_elf_sha256, sizeof(fp));
  return fp;
}
static uint32_t fwPrint = 0;

// ---------------------------------------------------------------- sniffer

static Device* findOrAdd(const uint8_t* mac, uint32_t now) {
  Device* freeSlot = nullptr;
  Device* oldest = &devices[0];
  for (auto& d : devices) {
    if (d.used) {
      if (memcmp(d.mac, mac, 6) == 0) return &d;
      if (now - d.lastMs > now - oldest->lastMs) oldest = &d;
    } else if (!freeSlot) {
      freeSlot = &d;
    }
  }
  Device* d = freeSlot ? freeSlot : oldest;
  memset(d, 0, sizeof(*d));
  d->used = true;
  memcpy(d->mac, mac, 6);
  d->bestRssi = -128;
  return d;
}

// One more frame from the tracked device. Call with mux held.
static inline void trackHit(int8_t rssi, uint32_t now) {
  if (trkCount < 0xFFFF) {
    trkCount++;
    trkSum += rssi;
  }
  if (rssi > trkMax) trkMax = rssi;
  trkLastMs = now;
  trkEver = true;
}

static void onSniff(void* buf, wifi_promiscuous_pkt_type_t) {
  const wifi_promiscuous_pkt_t* pkt = (const wifi_promiscuous_pkt_t*)buf;
  const int8_t rssi = pkt->rx_ctrl.rssi;
  uint8_t rxCh = pkt->rx_ctrl.channel;      // where the radio was tuned for this very frame
  if (rxCh < 1 || rxCh > 14) rxCh = curChannel;
  WslFrameInfo f;
  if (!wsl_parse_frame(pkt->payload, pkt->rx_ctrl.sig_len, f)) return;
  const uint8_t* ta = f.ta;
  const uint8_t kind = f.kind, apChannel = f.apChannel, ssidLen = f.ssidLen;
  const uint8_t* ssid = f.ssid;

  const uint32_t now = millis();
  portENTER_CRITICAL(&mux);
  if (mode == WSL_MODE_TRACK && memcmp(ta, target, 6) == 0) trackHit(rssi, now);
  Device* d = findOrAdd(ta, now);
  const bool first = d->count == 0;
  if (d->count < 0xFFFF) d->count++;
  d->lastMs = now;
  if (kind != WSL_KIND_UNKNOWN) d->kind = kind;
  if (apChannel >= 1 && apChannel <= 14) {
    d->channel = apChannel;                 // the AP says where it lives
    d->bestRssi = 127;
  } else if (rssi >= d->bestRssi) {         // otherwise: the channel we hear it loudest on
    d->bestRssi = rssi;
    d->channel = rxCh;
  } else if (d->channel != rxCh && d->bestRssi > -127) {
    d->bestRssi--;                          // let a device that changed channel win eventually
  }
  // Level: a frame overheard from a neighbouring channel reads several dB low,
  // so once the device has been heard on its own channel only those count.
  const bool onCh = rxCh == d->channel;
  if (first || (onCh && !d->rssiOnCh)) {
    d->rssiQ = (int16_t)(rssi * 16);
    d->rssiOnCh = onCh;
  } else if (onCh) {
    d->rssiQ = (int16_t)(d->rssiQ + (rssi * 16 - d->rssiQ) / 4);
  }
  if (ssidLen) {
    d->ssidLen = ssidLen;
    memcpy(d->ssid, ssid, ssidLen);
  }
  portEXIT_CRITICAL(&mux);
}

static void setChannel(uint8_t ch) {
  if (ch < 1 || ch > MAX_CHANNEL) ch = 1;
  curChannel = ch;
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
}

static void resetTrack() {
  portENTER_CRITICAL(&mux);
  trkCount = 0; trkSum = 0; trkMax = -128; trkEver = false;
  trkGen++;
  portEXIT_CRITICAL(&mux);
}

// ---------------------------------------------------------------- Bluetooth LE
//
// The chip has one radio for WiFi and Bluetooth, and a WiFi sniffer and a
// Bluetooth scan share it badly. So a node does one or the other, and changes
// over by restarting: asked for Bluetooth, it leaves itself a note in its
// settings and restarts; asked for WiFi again, it just restarts. That takes a
// second or two, and it keeps the two apart completely: in WiFi mode the
// Bluetooth radio is never switched on, and the other way round.
//
// In Bluetooth mode the node only listens (a "passive scan"), on the three
// advertising channels in turn, and files everything it hears in the same
// device table and target accumulators that WiFi frames go into. It talks to
// the radio directly (see wsl_ble.h), without a Bluetooth stack on top.

#if NODE_BLE
static volatile uint16_t hciOpcode = 0;   // the command the radio answered last, and how
static volatile uint8_t hciStatus = 0xFF;
static volatile bool hciAnswered = false;
static volatile uint32_t bleAdverts = 0;  // advertisements heard since start-up
static uint8_t bleStep = 0;               // how far bleStart() got

static void switchRadio(bool toBle) {
  if (toBle) prefs.putUChar("ble", 1);   // read, and removed, by the next start-up
  Serial.printf("restarting to listen for %s\n", toBle ? "Bluetooth LE" : "WiFi");
  delay(20);
  ESP.restart();
}

// Called by the Bluetooth radio's own task for every advertisement.
static void onAdvert(const WslBleReport& r) {
  if (r.rssi > 20) return;                              // 127: no level was measured
  uint8_t mac[6];
  for (int i = 0; i < 6; i++) mac[i] = r.addr[5 - i];   // the way addresses are written
  WslBleAdv adv;
  wsl_ble_parse_adv(r.data, r.dataLen, adv);
  const uint8_t cls = wsl_ble_addr_class(r.addrType, mac[0]);

  const uint32_t now = millis();
  portENTER_CRITICAL(&mux);
  bleAdverts = bleAdverts + 1;
  if (mode == WSL_MODE_TRACK && memcmp(mac, target, 6) == 0) trackHit(r.rssi, now);
  Device* d = findOrAdd(mac, now);
  const bool first = d->count == 0;
  if (d->count < 0xFFFF) d->count++;
  d->lastMs = now;
  d->kind = WSL_KIND_BLE;
  d->channel = wsl_ble_info(cls, wsl_ble_better_tag(wsl_ble_info_tag(d->channel), adv.tag));
  d->rssiQ = first ? (int16_t)(r.rssi * 16) : (int16_t)(d->rssiQ + (r.rssi * 16 - d->rssiQ) / 4);
  if (adv.nameLen && (adv.nameComplete || !d->ssidLen)) {
    d->ssidLen = adv.nameLen;
    memcpy(d->ssid, adv.name, adv.nameLen);
  }
  portEXIT_CRITICAL(&mux);
}

static int onHciPacket(uint8_t* data, uint16_t len) {
  uint16_t opcode;
  uint8_t status;
  if (wsl_hci_cmd_result(data, len, opcode, status)) {
    hciOpcode = opcode;
    hciStatus = status;
    hciAnswered = true;
  } else {
    wsl_hci_adv_reports(data, len, onAdvert);
  }
  return 0;
}

static void onHciCanSend() {}

// Sends one command to the radio and waits for it to say "done".
static bool hciCommand(uint16_t opcode, const uint8_t* params, uint8_t n) {
  static uint8_t pkt[4 + 8];
  if (n > 8) return false;
  const int len = wsl_hci_cmd(pkt, opcode, params, n);
  uint32_t t0 = millis();
  while (!esp_vhci_host_check_send_available()) {
    if (millis() - t0 > 500) return false;
    delay(2);
  }
  hciAnswered = false;
  esp_vhci_host_send_packet(pkt, (uint16_t)len);
  for (t0 = millis(); millis() - t0 < 1000; delay(2))
    if (hciAnswered && hciOpcode == opcode) return hciStatus == 0;
  return false;
}

static bool bleStart() {
  static const esp_vhci_host_callback_t callbacks = {onHciCanSend, onHciPacket};
  // Which events the radio may send: the usual ones, plus "LE meta" (bit 61),
  // the one advertisements arrive in.
  static const uint8_t events[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x1F, 0x00, 0x20};
  // Passive scan; 30 ms on a channel (0x30 x 0.625 ms), listening for all of
  // it; our own address public (never sent anyway); take every advertiser.
  static const uint8_t scan[7] = {0x00, 0x30, 0x00, 0x30, 0x00, 0x00, 0x00};
  // Scan on, and report every advertisement rather than each device once:
  // the repeats are what the signal level is averaged from.
  static const uint8_t on[2] = {0x01, 0x00};

  bleStep = 0;
  if (!btStart()) return false;                                               // the radio itself
  bleStep = 1;
  if (esp_vhci_host_register_callback(&callbacks) != ESP_OK) return false;
  bleStep = 2;
  if (!hciCommand(WSL_HCI_RESET, nullptr, 0)) return false;
  bleStep = 3;
  if (!hciCommand(WSL_HCI_SET_EVENT_MASK, events, sizeof(events))) return false;
  bleStep = 4;
  if (!hciCommand(WSL_HCI_LE_SCAN_PARAMS, scan, sizeof(scan))) return false;
  bleStep = 5;
  if (!hciCommand(WSL_HCI_LE_SCAN_ENABLE, on, sizeof(on))) return false;
  bleStep = 6;
  return true;
}
#endif

// ---------------------------------------------------------------- orders

static void applyCfg() {
  WslModeArgs c;
  portENTER_CRITICAL(&mux);
  c = wantCfg;
  cfgDirty = false;
  portEXIT_CRITICAL(&mux);

#if NODE_BLE
  if (((c.flags & WSL_FLAG_BLE) != 0) != bleMode) switchRadio(!bleMode);   // does not come back
#endif

  const bool newTarget = memcmp(target, c.mac, 6) != 0;
  const bool newChannel = !bleMode && c.channel != curChannel;
  const bool changed = c.mode != mode || (c.mode == WSL_MODE_TRACK && (newTarget || newChannel));
  flags = c.flags;
  hopMs = c.hop_10ms ? c.hop_10ms * 10u : 250u;
  if (!changed) return;

  portENTER_CRITICAL(&mux);
  memcpy(target, c.mac, 6);
  mode = c.mode;
  portEXIT_CRITICAL(&mux);
  if (mode == WSL_MODE_TRACK) {
    if (!bleMode) setChannel(c.channel);
    resetTrack();
  } else if (mode == WSL_MODE_SCAN && !bleMode) {
    setChannel(1 + (nodeId * 3) % MAX_CHANNEL);   // stagger nodes across the band
    lastHopMs = millis();
  }
}

// ---------------------------------------------------------------- ESP-NOW

static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static void onNow(const esp_now_recv_info_t*, const uint8_t* data, int len) {
  if (len < 5 || memcmp(data, WSL_NOW_MAGIC, 4) != 0) return;
#if NODE_REMOTE
  if (data[4] == WSL_NOW_BEACON && len == (int)sizeof(WslNowBeacon)) {
    const WslNowBeacon* b = (const WslNowBeacon*)data;
    portENTER_CRITICAL(&mux);
    wantCfg.mode = b->mode;
    wantCfg.channel = b->channel;
    memcpy(wantCfg.mac, b->mac, 6);
    cfgDirty = true;
    portEXIT_CRITICAL(&mux);
    lastBeaconMs = millis();
    beaconHeard = true;
  }
#else
  if (data[4] == WSL_NOW_REPORT && len == (int)sizeof(WslNowReport)) {
    const WslNowReport* r = (const WslNowReport*)data;
    portENTER_CRITICAL(&mux);
    rq[(rqHead + rqCount) % RQ_SIZE] = r->e;
    if (rqCount < RQ_SIZE) rqCount++;
    else rqHead = (rqHead + 1) % RQ_SIZE;   // full: drop the oldest
    portEXIT_CRITICAL(&mux);
  }
#endif
}

static void nowInit() {
  if (esp_now_init() != ESP_OK) {
    Serial.println("esp_now_init failed");
    return;
  }
  esp_now_register_recv_cb(onNow);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST, 6);
  peer.channel = 0;               // "whatever channel we are on"
  peer.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&peer);
}

// ---------------------------------------------------------------- new firmware
//
// The Tab5 can send a wired node new firmware over the I2C wires, from a file
// on its SD card. wsl_fw.h has the whole story and the part that decides what
// to do; here is the part that touches the chip.
//
// The node has two firmware slots. New firmware goes into the one that is not
// running, so nothing is lost until it has arrived whole and been checked.
// Then the node restarts into it on trial. The Tab5 asks it what it runs, and
// on getting the answer tells it to stay (WSL_CMD_FW_KEEP). If that has not
// happened after 40 seconds the node goes back to the old slot by itself.
//
// Whatever keeps the chip busy with its flash for more than a moment (making
// room, checking what arrived, noting that the firmware stays) is done off the
// bus: a node that stalls in the middle of an exchange holds the bus up for
// everybody.

#if !NODE_REMOTE
static void i2cJoin();
static bool i2cUp = false;
static bool i2cFast = false;              // joined with timing for a fast bus (during an update)

static void i2cRejoin() {
  for (int tries = 0; tries < 400 && !i2cUp; tries++) {
    i2cJoin();
    if (!i2cUp) delay(5 + (esp_random() & 31));
  }
}

static wsl::FwReceiver fw;
static esp_ota_handle_t otaHandle = 0;
static const esp_partition_t* otaPart = nullptr;
static bool otaOpen = false;
enum : uint8_t { TRIAL_OFF, TRIAL_ON, TRIAL_DECIDING };
static std::atomic<uint8_t> fwTrial{TRIAL_OFF};   // not off: running firmware that has not been told to stay yet
static volatile bool keepAsked = false;   // WSL_CMD_FW_KEEP has come in
static uint8_t fwSlot = 0;                // which of the two slots is running
static uint8_t fwHash[4];                 // start of the running firmware's SHA-256...
static volatile bool fwHashKnown = false; // ...once it has been worked out
static constexpr uint32_t TRIAL_MS = 40000;

// Tells the framework not to accept new firmware the moment it starts: that
// is for the Tab5 to say.
extern "C" bool verifyRollbackLater() { return true; }

struct NodeFw : wsl::FwTarget {
  uint32_t ms() override { return millis(); }

  bool begin(uint32_t size) override {
    // For the next minute or two nothing else matters: stop listening to the air.
    portENTER_CRITICAL(&mux);
    mode = WSL_MODE_IDLE;
    portEXIT_CRITICAL(&mux);
    if (!bleMode) esp_wifi_set_promiscuous(false);
    if (otaOpen) esp_ota_abort(otaHandle);
    otaOpen = false;
    otaPart = esp_ota_get_next_update_partition(nullptr);
    if (!otaPart) return false;
    // Erasing stops the chip from answering for a good part of a second at a
    // time. So: off the bus, erase, back on.
    Wire.end();
    i2cUp = false;
    otaOpen = esp_ota_begin(otaPart, size, &otaHandle) == ESP_OK;
    // Back with timing for a fast bus, so that the Tab5 can try one. A slower
    // bus is fine with it too. The restart at the end undoes it.
    i2cFast = true;
    i2cRejoin();
    return otaOpen;
  }

  bool write(const uint8_t* d, size_t n) override { return otaOpen && esp_ota_write(otaHandle, d, n) == ESP_OK; }

  uint8_t finish() override {
    if (!otaOpen) return WSL_FW_ERR_WRITE;
    otaOpen = false;
    // Reading a megabyte back and writing settings is flash work again: off
    // the bus. If all is well the node restarts from there.
    Wire.end();
    i2cUp = false;
    uint8_t err = WSL_FW_OK;
    if (esp_ota_end(otaHandle) != ESP_OK) {   // checks the SHA-256 at its end, and that it is firmware for this chip
      err = WSL_FW_ERR_IMAGE;
    } else {
      // The file may have been built for another node number or other pins:
      // stay who we are.
      const wsl::NodeStore was = loadStore();
      wsl::NodeStore s = was;
      wsl::identCarry(s, {nodeId, sdaPin, sclPin});
      saveStore(was, s);
      if (esp_ota_set_boot_partition(otaPart) != ESP_OK) {
        prefs.remove("keep");
        err = WSL_FW_ERR_BOOT;
      }
    }
    if (err) i2cRejoin();   // back, to say what went wrong
    return err;
  }

  void restart() override {
    delay(20);
    ESP.restart();
  }
};
static NodeFw nodeFw;

// The trial ends by the clock, whatever the main loop is doing: firmware that
// hangs in there is thrown out like firmware that cannot use the bus.
static void trialGuard(void*) {
  vTaskDelay(pdMS_TO_TICKS(TRIAL_MS));
  for (;;) {
    uint8_t s = TRIAL_ON;
    if (fwTrial.compare_exchange_strong(s, TRIAL_DECIDING)) {
      Serial.println("new firmware was not told to stay: going back to the old one");
      vTaskDelay(pdMS_TO_TICKS(20));
      esp_ota_mark_app_invalid_rollback_and_reboot();   // comes back only if there is nothing to go back to
      fwTrial = TRIAL_ON;
      break;
    }
    if (s == TRIAL_OFF) break;        // it was kept
    vTaskDelay(pdMS_TO_TICKS(20));    // it is being kept at this very moment: see how that ends
  }
  vTaskDelete(nullptr);
}

static void fwSetup() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  if (running && esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
    fwTrial = TRIAL_ON;
    xTaskCreate(trialGuard, "fwtrial", 4096, nullptr, 5, nullptr);
  }
  if (running && running->subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MIN &&
      running->subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MAX)
    fwSlot = (uint8_t)(running->subtype - ESP_PARTITION_SUBTYPE_APP_OTA_MIN);
  const esp_partition_t* spare = esp_ota_get_next_update_partition(nullptr);
  fw.chip = NODE_CHIP;
  fw.room = spare ? spare->size : 0;
}

static void fwLoop() {
  if (keepAsked) {   // the Tab5 has heard this firmware answer, and says it may stay
    keepAsked = false;
    uint8_t s = TRIAL_ON;
    if (fwTrial.compare_exchange_strong(s, TRIAL_DECIDING)) {
      Wire.end();   // (flash work)
      i2cUp = false;
      const bool kept = esp_ota_mark_app_valid_cancel_rollback() == ESP_OK;
      if (kept) {
        const wsl::NodeStore was = loadStore();
        wsl::NodeStore st = was;
        wsl::identSettle(st, fwPrint);
        saveStore(was, st);
      }
      fwTrial = kept ? TRIAL_OFF : TRIAL_ON;   // still on trial: it says so, and the Tab5 tells it again
      i2cRejoin();
      Serial.println(kept ? "new firmware: the Tab5 says it stays" : "new firmware: could not be marked as the one to keep");
    }
  }
  static bool hashTried = false;
  if (!hashTried) {   // once, after start-up: takes a moment, and the bus is served meanwhile
    hashTried = true;
    uint8_t sha[32];
    const esp_partition_t* running = esp_ota_get_running_partition();
    if (running && esp_partition_get_sha256(running, sha) == ESP_OK) {
      memcpy(fwHash, sha, sizeof(fwHash));
      fwHashKnown = true;
    }
  }
  fw.work(nodeFw);
}
#endif

// ---------------------------------------------------------------- I2C slave

#if !NODE_REMOTE
template <typename T> static T* newResp(uint8_t cmd) {
  memset(resp, 0, sizeof(resp));
  resp[0] = WSL_MAGIC;
  resp[1] = cmd;
  respLen = sizeof(T);
  return (T*)resp;
}

static void onI2cReceive(int n) {
  static uint8_t in[WSL_FW_FRAME_MAX];
  int len = 0;
  bool tooLong = false;
  while (Wire.available()) {
    const uint8_t b = Wire.read();
    if (len < (int)sizeof(in)) in[len++] = b;
    else tooLong = true;
  }
  (void)n;
  respLen = 0;          // whatever was waiting belongs to an older command
  sentTrack = false;
  sentRemote = 0;
  if (tooLong || len < 2) return;
  const uint32_t now = millis();
  if (in[0] == WSL_CMD_FW_DATA) {   // a piece of new firmware: a long frame with a check of its own
    fw.data(in, len, now);
    return;
  }
  if (len > 16 || wsl_crc8(in, len - 1) != in[len - 1]) return;
  lastCmdMs = now;

  switch (in[0]) {
    case WSL_CMD_SET_MODE:
      if (len == 1 + (int)sizeof(WslModeArgs) + 1) {
        portENTER_CRITICAL(&mux);
        memcpy(&wantCfg, in + 1, sizeof(WslModeArgs));
        cfgDirty = true;
        portEXIT_CRITICAL(&mux);
      }
      break;

    case WSL_CMD_GET_STATUS: {
      auto* r = newResp<WslStatusResp>(in[0]);
      r->proto = WSL_PROTO_VERSION;
      r->node_id = nodeId;
      r->chip = NODE_CHIP;
      r->mode = mode;
      r->channel = curChannel;
      r->flags = flags & WSL_FLAG_RELAY;
      if (fw.room) r->flags |= WSL_FLAG_CAN_UPDATE;
#if NODE_BLE
      r->flags |= WSL_FLAG_CAN_BLE | (bleMode ? WSL_FLAG_BLE : 0) | (bleFailed ? WSL_FLAG_BLE_FAIL : 0);
#endif
      uint8_t cnt = 0;
      for (auto& d : devices) cnt += d.used && since(now, d.lastMs) < DEV_STALE_MS;
      r->dev_count = cnt;
      r->remote_pending = rqCount;
      r->uptime_s = (uint16_t)(now / 1000);
      wsl_seal(*r);
      break;
    }

    case WSL_CMD_GET_TRACK: {
      auto* r = newResp<WslTrackResp>(in[0]);
      portENTER_CRITICAL(&mux);
      r->seq = ++trkSeq;
      r->channel = curChannel;
      r->count = trkCount;
      r->sum = trkSum;
      r->max = trkMax;
      const uint32_t age = since(now, trkLastMs);
      r->age_ms = !trkEver ? WSL_AGE_NEVER : age > 0xFFFE ? 0xFFFE : (uint16_t)age;
      sentCount = trkCount;   // cleared when this reply is fetched
      sentSum = trkSum;
      sentGen = trkGen;
      portEXIT_CRITICAL(&mux);
      sentTrack = true;
      wsl_seal(*r);
      break;
    }

    case WSL_CMD_GET_DEVICES: {
      auto* r = newResp<WslDevResp>(in[0]);
      r->page = in[1];
      // Pages cover the devices heard recently, packed, so a quiet table is
      // read in one or two pages rather than all six.
      const int skip = in[1] * WSL_DEV_PER_PAGE;
      int fresh = 0;
      portENTER_CRITICAL(&mux);
      for (const Device& d : devices) {
        const uint32_t age = since(now, d.lastMs);
        if (!d.used || age >= DEV_STALE_MS) continue;
        if (fresh++ < skip || r->n >= WSL_DEV_PER_PAGE) continue;
        WslDevEntry& e = r->e[r->n++];
        memcpy(e.mac, d.mac, 6);
        e.rssi = (int8_t)((d.rssiQ + 8) >> 4);
        e.channel = d.channel;
        e.kind = d.kind | (d.ssidLen ? WSL_KIND_HAS_SSID : 0);
        e.age_s = (uint8_t)(age / 1000);
        e.count = d.count;
      }
      portEXIT_CRITICAL(&mux);
      r->pages = fresh ? (uint8_t)((fresh + WSL_DEV_PER_PAGE - 1) / WSL_DEV_PER_PAGE) : 1;
      wsl_seal(*r);
      break;
    }

    case WSL_CMD_GET_SSID: {
      if (len != 8) break;
      auto* r = newResp<WslSsidResp>(in[0]);
      memcpy(r->mac, in + 1, 6);
      portENTER_CRITICAL(&mux);
      for (auto& d : devices) {
        if (d.used && memcmp(d.mac, in + 1, 6) == 0) {
          r->len = d.ssidLen;
          memcpy(r->ssid, d.ssid, d.ssidLen);
          break;
        }
      }
      portEXIT_CRITICAL(&mux);
      wsl_seal(*r);
      break;
    }

    case WSL_CMD_GET_REMOTE: {
      auto* r = newResp<WslRemoteResp>(in[0]);
      portENTER_CRITICAL(&mux);
      while (r->n < rqCount && r->n < WSL_REMOTE_PER_RESP) {
        r->e[r->n] = rq[(rqHead + r->n) % RQ_SIZE];
        r->n++;
      }
      portEXIT_CRITICAL(&mux);
      sentRemote = r->n;      // taken off the queue when this reply is fetched
      wsl_seal(*r);
      break;
    }

    case WSL_CMD_FW_STATUS: {
      auto* r = newResp<WslFwResp>(in[0]);
      r->version = fwVersionRunning();
      r->slot = fwSlot;
      if (fwTrial) r->flags |= WSL_FWF_TRIAL;
      if (fwHashKnown) {
        r->flags |= WSL_FWF_HASH;
        memcpy(r->hash, fwHash, sizeof(r->hash));
      }
      fw.status(*r, now);
      wsl_seal(*r);
      break;
    }

    case WSL_CMD_FW_BEGIN:
      if (len == 1 + (int)sizeof(WslFwBegin) + 1) {
        WslFwBegin b;
        memcpy(&b, in + 1, sizeof(b));
        fw.begin(b, now);
      }
      break;

    case WSL_CMD_FW_END:
      if (len == 2) fw.end(now);
      break;

    case WSL_CMD_FW_ABORT:
      if (len == 2) fw.abort(now);
      break;

    case WSL_CMD_FW_KEEP:
      if (len == 2) keepAsked = true;
      break;
  }
}

static void onI2cRequest() {
  // A reply is served once: if the master reads before the next command has
  // been processed it gets a byte that fails its check, never stale data.
  if (!respLen) {
    Wire.write((uint8_t)0);
    return;
  }
  Wire.write(resp, respLen);
  respLen = 0;
  if (sentTrack || sentRemote) {
    portENTER_CRITICAL(&mux);
    if (sentTrack && sentGen == trkGen && trkCount >= sentCount) {
      trkCount -= sentCount;
      trkSum -= sentSum;
      trkMax = -128;
    }
    if (sentRemote) {
      const uint8_t k = sentRemote < rqCount ? sentRemote : rqCount;
      rqHead = (rqHead + k) % RQ_SIZE;
      rqCount -= k;
    }
    portEXIT_CRITICAL(&mux);
    sentTrack = false;
    sentRemote = 0;
  }
}

// Joining the bus is refused when it is not idle at that instant, which
// happens whenever the Tab5 is talking to another node: just try again.
static void i2cJoin() {
  i2cUp = Wire.begin((uint8_t)(WSL_I2C_BASE + nodeId), sdaPin, sclPin, i2cFast ? 400000 : 0);
}
#endif

// ---------------------------------------------------------------- serial console

static void printInfo() {
  Serial.printf("WiFi Source Locator node  v%u role=%s id=%u", (unsigned)fwVersionRunning(),
                NODE_REMOTE ? "remote" : "wired", nodeId);
#if !NODE_REMOTE
  Serial.printf(" i2c=0x%02X sda=GPIO%d scl=GPIO%d%s", WSL_I2C_BASE + nodeId, (int)sdaPin, (int)sclPin,
                i2cUp ? "" : " (NOT JOINED: bus busy or a line held low)");
  Serial.printf(" slot=%u%s", fwSlot, fwTrial ? " (NEW FIRMWARE ON TRIAL)" : "");
#endif
  uint8_t cnt = 0;
  for (auto& d : devices) cnt += d.used;
#if NODE_BLE
  if (bleMode) {
    Serial.printf(" radio=bluetooth mode=%u devices=%u adverts=%lu", mode, cnt, (unsigned long)bleAdverts);
    if (bleFailed) Serial.printf(" (BLUETOOTH DID NOT START: stopped at step %u of 6)", bleStep);
    Serial.println();
  } else
#endif
    Serial.printf(" radio=wifi mode=%u ch=%u devices=%u\n", mode, curChannel, cnt);
  Serial.println("commands:  id <0-7>   info");
}

static void pollSerial() {
  static char line[32];
  static uint8_t n = 0;
  while (Serial.available()) {
    const char c = Serial.read();
    if (c == '\n' || c == '\r') {
      line[n] = 0;
      if (strncmp(line, "id ", 3) == 0) {
        char* end = nullptr;
        const long v = strtol(line + 3, &end, 10);
        if (end != line + 3 && *end == 0 && v >= 0 && v < WSL_MAX_WIRED) {
          prefs.putUChar("id", (uint8_t)v);
          Serial.printf("node id set to %ld, restarting\n", v);
          delay(100);
          ESP.restart();
        } else {
          Serial.println("id must be 0..7");
        }
      } else if (n) {
        printInfo();
      }
      n = 0;
    } else if (n < sizeof(line) - 1) {
      line[n++] = c;
    }
  }
}

// ---------------------------------------------------------------- main

static void wifiStart() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  wifi_country_t country = {"01", 1, MAX_CHANNEL, 20, WIFI_COUNTRY_POLICY_MANUAL};
  esp_wifi_set_country(&country);

  wifi_promiscuous_filter_t filt = {WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA |
                                    WIFI_PROMIS_FILTER_MASK_CTRL};
  esp_wifi_set_promiscuous_filter(&filt);
  // Only the control frames that name their sender. ACK and CTS do not, and
  // they are the most common frames on the air.
  wifi_promiscuous_filter_t ctrl = {WIFI_PROMIS_CTRL_FILTER_MASK_BAR | WIFI_PROMIS_CTRL_FILTER_MASK_BA |
                                    WIFI_PROMIS_CTRL_FILTER_MASK_PSPOLL | WIFI_PROMIS_CTRL_FILTER_MASK_RTS};
  esp_wifi_set_promiscuous_ctrl_filter(&ctrl);
  esp_wifi_set_promiscuous_rx_cb(onSniff);
  esp_wifi_set_promiscuous(true);
  nowInit();
}

void setup() {
  Serial.begin(115200);
  esp_log_level_set("*", ESP_LOG_NONE);   // library chatter goes to a slow serial port and stalls whoever prints it
  prefs.begin("wsl", false);
#if NODE_BLE
  // Bluetooth is for the one start-up that follows our own note: it is removed
  // as it is read, so power-up, the reset button and a crash all mean WiFi.
  if (prefs.getUChar("ble", 0)) {
    prefs.remove("ble");
    bleMode = true;
    wantCfg.flags = WSL_FLAG_BLE;   // our orders so far; anything else would restart us straight back
    curChannel = 0;
  }
#endif
#if !NODE_REMOTE
  fwSetup();
  const bool trial = fwTrial;
#else
  const bool trial = false;
#endif
  // An id set from the console sticks until firmware built for another id is
  // flashed over USB. Firmware that came as an update from the Tab5 changes
  // neither the id nor the pins (wsl_fw.h).
  {
    fwPrint = firmwarePrint();
    const wsl::NodeStore was = loadStore();
    wsl::NodeStore s = was;
    const wsl::NodeIdent me = wsl::identBoot(s, NODE_ID, NODE_SDA_PIN, NODE_SCL_PIN, fwPrint, flashedOverUsb());
    if (!trial) wsl::identSettle(s, fwPrint);
    saveStore(was, s);
    nodeId = me.id;
    sdaPin = me.sda;
    sclPin = me.scl;
  }

#if !NODE_REMOTE
  // The Tab5 switches all the wired nodes on at the same moment, and starting
  // the radio takes a short burst of current (around 0.3 A each). Take turns,
  // so the Tab5's 5 V output sees one burst at a time instead of all of them.
  delay(nodeId * 300);
#endif

#if defined(USE_EXT_ANTENNA) && CONFIG_IDF_TARGET_ESP32C6
  // XIAO ESP32-C6: route the radio to the U.FL connector instead of the ceramic antenna.
  pinMode(WIFI_ENABLE, OUTPUT);
  digitalWrite(WIFI_ENABLE, LOW);
  pinMode(WIFI_ANT_CONFIG, OUTPUT);
  digitalWrite(WIFI_ANT_CONFIG, HIGH);
#endif

  if (!bleMode) wifiStart();
#if NODE_BLE
  else bleFailed = !bleStart();
#endif

#if NODE_REMOTE
  wantCfg.mode = WSL_MODE_IDLE;
#else
  // Room for a piece of new firmware. Not more than 255: the library counts
  // what it hands over in a single byte.
  Wire.setBufferSize(255);
  Wire.onReceive(onI2cReceive);
  Wire.onRequest(onI2cRequest);
  for (int tries = 0; tries < 200 && !i2cUp; tries++) {
    i2cJoin();
    if (!i2cUp) delay(5 + (esp_random() & 31));
  }
#endif
  printInfo();
}

void loop() {
  const uint32_t now = millis();
  pollSerial();
#if !NODE_REMOTE
  fwLoop();
  // Orders wait while new firmware is on trial (changing radio means a
  // restart, and a restart during the trial counts as a failure) and while an
  // update is coming in.
  if (cfgDirty && !fwTrial && !fw.busy()) applyCfg();
#else
  if (cfgDirty) applyCfg();
#endif

#if NODE_REMOTE
  static uint32_t lastReportMs = 0;
  static uint8_t seq = 0;
  const bool linked = beaconHeard && since(now, lastBeaconMs) < 5000;
  if (!linked) {
    // No relay in earshot: walk the band until we hear its beacon.
    if (now - lastHopMs >= 350) {
      lastHopMs = now;
      mode = WSL_MODE_IDLE;
      setChannel(curChannel % MAX_CHANNEL + 1);
    }
  } else if (mode == WSL_MODE_TRACK && now - lastReportMs >= 200) {
    lastReportMs = now;
    WslNowReport r;
    memcpy(r.magic, WSL_NOW_MAGIC, 4);
    r.type = WSL_NOW_REPORT;
    portENTER_CRITICAL(&mux);
    r.e.node_id = WSL_MAX_WIRED + nodeId;
    r.e.seq = ++seq;
    r.e.channel = curChannel;
    r.e.max = trkMax;
    r.e.count = trkCount;
    r.e.sum = trkSum;
    trkCount = 0; trkSum = 0; trkMax = -128;
    portEXIT_CRITICAL(&mux);
    esp_now_send(BROADCAST, (const uint8_t*)&r, sizeof(r));
  }
#else
  static uint32_t lastJoinMs = 0;
  if (!i2cUp && now - lastJoinMs >= 250) {   // still not on the bus: keep trying
    lastJoinMs = now;
    i2cJoin();
  }
  if (!bleMode && mode == WSL_MODE_SCAN && now - lastHopMs >= hopMs) {
    lastHopMs = now;
    setChannel(curChannel % MAX_CHANNEL + 1);
  }
  // Relay beacons for remote nodes: only while the Tab5 asks for them and is
  // still there to ask. Otherwise a wired node never transmits.
  if (!bleMode && (flags & WSL_FLAG_RELAY) && mode == WSL_MODE_TRACK && since(now, lastCmdMs) < 3000 &&
      now - lastBeaconMs >= 250) {
    lastBeaconMs = now;
    WslNowBeacon b;
    memcpy(b.magic, WSL_NOW_MAGIC, 4);
    b.type = WSL_NOW_BEACON;
    b.mode = mode;
    b.channel = curChannel;
    memcpy(b.mac, target, 6);
    esp_now_send(BROADCAST, (const uint8_t*)&b, sizeof(b));
  }
#endif
  delay(1);
}
