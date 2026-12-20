// WiFi Source Locator - Tab5 application state, logic and UI.
//
// Nothing in here touches hardware: main.cpp feeds it node data and touch
// input and hands it something to draw on. That keeps it runnable on a PC
// (see tab5/sim) for checking the screens without a Tab5.
#pragma once
#include <M5GFX.h>
#include <stdint.h>
#include <array>
#include <vector>

#include "wsl_ble.h"
#include "wsl_fw.h"
#include "wsl_locate.h"
#include "wsl_log.h"
#include "wsl_nmea.h"
#include "wsl_proto.h"

namespace app {

constexpr int SCREEN_W = 1280, SCREEN_H = 720;
constexpr int MAP_GRID = 40;
constexpr int HIST_N = 240;          // 60 s at 4 Hz
constexpr int MAX_DEVS = 300;
constexpr int MAX_SURVEY = 56;       // + 8 remote nodes = the solver's 64-point limit
constexpr uint32_t CAL_MS = 12000;

enum Screen : uint8_t { SCR_SCAN, SCR_HUNT, SCR_MAP, SCR_NODES };
enum Radio : uint8_t { RADIO_WIFI, RADIO_BLE };   // what the nodes listen for

struct Node {
  bool present = false;
  uint8_t chip = 0;
  uint8_t caps = 0;    // WSL_FLAG_* from its last status: knows Bluetooth? listening for it? takes updates?
  bool fwKnown = false;      // it has said which firmware it runs (firmware from version 4 on does)
  uint16_t fwVersion = 0;
  uint8_t fails = 0;
  uint32_t errors = 0;
  uint32_t lastOkMs = 0;
  uint8_t lastSeq = 0;
  wsl::RssiFilter filt;
  float cal = 0;       // dB added to this node's readings
  float angle = 0;     // where its antenna points, degrees clockwise from the Tab5's top edge
  float mx = 0, my = 0;  // map position in metres (remote nodes)
};

struct Dev {
  uint8_t mac[6];
  uint8_t kind = 0;
  uint8_t channel = 0;
  uint8_t ble = 0;        // Bluetooth devices: address class and type (wsl_ble_info)
  uint8_t ssidMask = 0;   // which wired nodes know this AP's name
  char ssid[33] = {0};
  int8_t rssi[WSL_MAX_WIRED];
  uint32_t seenMs[WSL_MAX_WIRED];
  int8_t best = -128;
  int8_t sortRssi = -128;   // `best`, but only moved in steps of 3 dB so rows hold still
  uint32_t lastMs = 0;
};

struct Gps {
  bool present = false;      // a receiver is talking to us
  bool fix = false;          // ...and has a current position
  uint8_t quality = 0, sats = 0;
  float hdop = 99;
  double lat = 0, lon = 0;
  uint32_t lastFixMs = 0;
  char port[24] = {0};       // e.g. "G38 @ 115200", or what the search is doing
  bool timeValid = false, dateValid = false;   // UTC, as the receiver reports it
  uint16_t year = 0;
  uint8_t month = 0, day = 0, hour = 0, minute = 0, second = 0;
};

// Read by the hardware layer, shown by the UI.
struct Battery {
  bool known = false;        // there is a battery and it could be read
  uint8_t percent = 0;       // estimated from its voltage, so only a rough guide
  bool charging = false;
};

enum SdState : uint8_t {
  SD_NONE,        // no card in the slot
  SD_UNREADABLE,  // a card, but not one we can read (not FAT32)
  SD_FULL,        // a card that will not take data: full, locked or faulty
  SD_READY,       // card in, nothing being logged
  SD_LOGGING,     // a hunt is being written to it
};

struct SdCard {
  SdState state = SD_NONE;
  uint16_t fileNo = 0;       // huntNNNN.csv
  uint32_t rows = 0;         // written to that file
  uint32_t dropped = 0;      // rows lost because the card could not keep up
};

// --- New firmware for the nodes, from the SD card (see wsl_fw.h).

// A node firmware file found on the card. The hardware layer keeps the program
// itself in memory for as long as it is listed here.
struct FwFile {
  const uint8_t* data = nullptr;
  uint32_t size = 0, crc32 = 0;
  uint16_t version = 0;
  char name[40] = {0};
};

// What the card holds: for each kind of board, the newest file there is.
struct FwCard {
  FwFile chip[4];          // by WSL_CHIP_*
  uint8_t why = 0;         // a .bin file that cannot be used, and what is wrong with it (wsl::FW_FILE_*)
  char badName[40] = {0};
};

enum FwDialog : uint8_t { FWD_NONE, FWD_OFFER, FWD_RUNNING, FWD_RESULT };

enum FwNodeState : uint8_t {
  FWN_ABSENT,     // nobody at this address
  FWN_OLD,        // firmware from before updates over the wires: needs USB once more
  FWN_NO_FILE,    // nothing on the card for this kind of board
  FWN_SAME,       // already runs what the card has, or something newer
  FWN_DUE,        // older than the card's: to be sent
  FWN_NOW,        // being sent
  FWN_OK,
  FWN_FAILED,     // see why[] and nodeErr[]
  FWN_NOT_SENT,   // its turn never came: the update was stopped
};

struct Fw {
  FwCard card;
  uint16_t cardGen = 0;      // counts the times the card was read
  uint16_t offeredGen = 0;   // the reading for which an update has been offered already
  uint8_t dialog = FWD_NONE;
  uint32_t openedMs = 0;     // when the dialog came up: taps just after it are not meant for it
  uint8_t state[WSL_MAX_WIRED] = {0};                      // FwNodeState, from the moment an update starts
  uint8_t why[WSL_MAX_WIRED] = {0}, nodeErr[WSL_MAX_WIRED] = {0};
  uint16_t from[WSL_MAX_WIRED] = {0}, to[WSL_MAX_WIRED] = {0};   // versions, for the record on screen
  int8_t cur = -1;           // the node being sent to
  bool stopping = false;
  uint32_t startMs = 0, endMs = 0;
  uint32_t doneBytes = 0, totalBytes = 0;   // nodes finished so far / everything this run has to send
  wsl::FwSender tx;
};

struct Btn {
  int16_t x, y, w, h;
  int id;
};

struct App {
  Screen screen = SCR_SCAN;
  Node nodes[WSL_MAX_NODES];
  bool anglesCustom = false;
  uint8_t ringN = 0;       // antennas in the ring; it grows as nodes appear, never shrinks by itself
  bool remotes = false;    // remote (ESP-NOW) nodes in use: makes one wired node transmit beacons
  bool flip = false;       // screen turned 180 degrees, for a Tab5 mounted the other way up

  // Scan
  uint8_t radio = RADIO_WIFI;    // WiFi or Bluetooth LE: the list, and any target, belong to this one
  std::vector<Dev> devs;
  std::vector<uint16_t> order;   // indices into devs, filtered and sorted for display
  int filter = 0;                // WiFi: 0 all, 1 access points, 2 clients. Bluetooth: 0 all, 1 trackers
  bool hideUnnamed = false;      // leave out networks that hide their name / Bluetooth devices that say nothing
  int scrollY = 0;
  bool hasSel = false;
  uint8_t selMac[6] = {0};
  uint32_t lastSortMs = 0;
  uint32_t scanHoldMs = 0;       // time spent tracking: the scan list does not age meanwhile
  std::vector<std::array<uint8_t, 6>> rowMacs;   // which device each drawn row is

  // Target
  bool hasTarget = false;
  uint8_t target[6] = {0};
  uint8_t targetCh = 1;          // 0 for a Bluetooth target
  uint8_t targetKind = 0;
  uint8_t targetBle = 0;
  char targetName[33] = {0};

  // Hunt
  float headRssi = -100;         // strongest calibrated wired reading
  bool headLive = false;
  wsl::Bearing bearing;          // latest raw estimate
  float bvx = 0, bvy = 0;        // smoothed bearing vector, length = confidence
  int8_t hist[HIST_N];
  int histPos = 0;
  uint32_t lastHistMs = 0;
  bool mute = false;
  bool calRunning = false;
  uint32_t calStartMs = 0;
  float calSum[WSL_MAX_WIRED] = {0};
  uint32_t calN[WSL_MAX_WIRED] = {0};
  uint32_t calTicks = 0;

  // GPS (optional)
  Gps gps;
  bool useGps = true;            // take map positions from GPS rather than taps
  bool originSet = false;
  double lat0 = 0, lon0 = 0;     // where local (0, 0) is
  bool posValid = false;
  float posX = 0, posY = 0;      // where we are: metres east / north of the origin
  bool headingValid = false;
  float heading = 0;             // direction of travel, degrees true
  uint32_t headingMs = 0;

  // Map
  float mapSize = 20.0f;         // metres across (tap mode)
  float nExp = 3.0f;             // path-loss exponent
  std::vector<wsl::MapPoint> survey;
  std::vector<uint16_t> surveyN; // how many samples were averaged into each reading
  bool surveyGps = false;        // readings are GPS-positioned (north up) rather than tapped
  float binRadius = 1.5f;        // GPS readings closer than this are averaged together
  int spanBoost = 0;
  float vx0 = 0, vy0 = 0, vspan = 20.0f;   // world square shown on the map = solver search area
  bool vnorth = false;
  wsl::MapResult mapRes;
  bool mapFlat = false;          // the readings are too alike to say where the source is
  bool mapFar = false;           // GPS map: it is too far outside the walk to say how far
  float heat[MAP_GRID * MAP_GRID];
  bool heatValid = false;
  uint32_t lastMapMs = 0;

  // UI plumbing
  std::vector<Btn> btns;
  bool tDown = false, tMoved = false, tOnList = false;
  int tx0 = 0, ty0 = 0, tx = 0, ty = 0, tScroll0 = 0, tDragNode = -1;
  char toast[80] = {0};
  uint32_t toastUntil = 0;
  uint32_t lastTickMs = 0;
  uint32_t lastTouchMs = 0;
  bool prefsDirty = false;

  Battery batt;
  SdCard sd;
  Fw fw;

  // Timing, filled in by the hardware layer and shown on the Nodes screen.
  struct Perf {
    uint16_t drawMs = 0, pushMs = 0, fps = 0, busPct = 0;
  } perf;

  App();
};

// --- data in
void busStuck(App& a, uint32_t now);   // the node bus is jammed (a line held low)
void notice(App& a, uint32_t now, const char* msg);   // a line of text shown for a moment
void mergeDevice(App& a, int node, const WslDevEntry& e, uint32_t now);
void setSsid(App& a, const uint8_t* mac, const char* ssid, int len);
void feedTrack(App& a, int node, uint32_t count, int32_t sum, uint32_t now);
void nodePresence(App& a, int node, bool present, uint8_t chip, uint32_t now);
void gpsStatus(App& a, bool present, const char* port);         // receiver found / lost / being searched for
void gpsUpdate(App& a, const wsl::GpsFix& f, uint32_t now);      // after each position sentence
void sdStatus(App& a, const SdCard& s, uint32_t now);            // what the SD card is doing

// --- new firmware for the nodes
// One .bin file from the card, already examined by wsl::fwScanImage; `program`
// is where its program starts in memory. True: it is now the file listed for
// its kind of board, and has to stay in memory.
bool fwCardAdd(FwCard& c, const char* name, const wsl::FwFileInfo& info, const uint8_t* program);
void fwCard(App& a, const FwCard& c);                            // the card has been read (or is gone)
// A node has said what it runs. Returns what to tell it in reply, if anything
// (WSL_CMD_FW_KEEP, WSL_CMD_FW_ABORT; 0: nothing). Not while fwBusy.
uint8_t nodeFirmware(App& a, int node, const WslFwResp& r);
bool fwBusy(const App& a);                                       // an update has the node bus to itself
void fwStep(App& a, wsl::FwBus& bus, uint32_t now);              // while fwBusy: as often as there is time for

// --- logic
void tick(App& a, uint32_t now);
bool tracking(const App& a);                       // nodes should lock onto the target
bool gpsMode(const App& a);                        // map readings come from GPS
void desiredMode(const App& a, bool relay, WslModeArgs& out);
void setTarget(App& a, const Dev& d);
void setRadio(App& a, uint8_t radio, uint32_t now);   // clears the list and the target
inline bool nodeCanBle(const Node& n) { return n.caps & WSL_FLAG_CAN_BLE; }
inline bool nodeInBle(const Node& n) { return nodeCanBle(n) && (n.caps & WSL_FLAG_BLE); }
int beepIntervalMs(const App& a, int* freqOut);    // 0 = silent

// --- SD card log (see wsl_log.h): what is being hunted and how the antennas
// are set up, as a comment line, and the current sample as a row.
void logContext(const App& a, char* out, size_t n);
void logRow(const App& a, uint32_t now, wsl::LogRow& out);

// --- UI
void draw(App& a, lgfx::LovyanGFX& g, uint32_t now);
void touch(App& a, bool pressed, int x, int y, uint32_t now);

}  // namespace app
