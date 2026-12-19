// WiFi Source Locator - Bluetooth LE: reading what a node's Bluetooth radio
// hands over (HCI packets), and working out from an advertisement what kind of
// device sent it. Plain C++, no hardware dependencies, so it is tested on a PC.
//
// A node in Bluetooth mode only listens ("passive scanning"): it never
// transmits, so it also never asks a device for its name. A name is shown only
// when the device puts it in the advertisement itself.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// ---------------------------------------------------------------- addresses

// How long a Bluetooth address can be expected to stay the same.
enum : uint8_t {
  WSL_BLE_ADDR_PUBLIC  = 0,   // fixed for the life of the device
  WSL_BLE_ADDR_STATIC  = 1,   // random, but kept (at least until the device restarts)
  WSL_BLE_ADDR_PRIVATE = 2,   // random and replaced every few minutes: cannot be followed for long
};

// addrType: as in an advertising report (0 public, 1 random, 2 / 3 the same
// after the radio resolved a private address). top: the address's most
// significant byte, whose upper two bits say what sort of random address it is.
static inline uint8_t wsl_ble_addr_class(uint8_t addrType, uint8_t top) {
  if (addrType == 0 || addrType == 2) return WSL_BLE_ADDR_PUBLIC;
  if (addrType == 3 || (top & 0xC0) == 0xC0) return WSL_BLE_ADDR_STATIC;
  return WSL_BLE_ADDR_PRIVATE;
}

// ---------------------------------------------------------------- what is it?

// What a device gives itself away as. Ordered from the most telling to the
// least: when a device sends several kinds of advertisement, the lowest
// number seen is kept. These numbers travel from the nodes to the Tab5 (in
// bits 2..7 of a device entry's `channel` byte), so only ever add at the end
// of a group's spare room - never renumber.
enum : uint8_t {
  WSL_BLE_TAG_NONE = 0,

  // Location trackers.
  WSL_BLE_TAG_FINDMY = 1,       // Apple Find My network: an AirTag, or another Apple device away from its owner
  WSL_BLE_TAG_TILE = 2,
  WSL_BLE_TAG_SMARTTAG = 3,     // Samsung Galaxy SmartTag
  WSL_BLE_TAG_GOOGLE_FMD = 4,   // Google Find My Device network tag
  WSL_BLE_TAG_CHIPOLO = 5,
  WSL_BLE_TAG_TRACKER_LAST = 9,

  // Things that say what they are.
  WSL_BLE_TAG_IBEACON = 10,
  WSL_BLE_TAG_EDDYSTONE = 11,
  WSL_BLE_TAG_AIRPODS = 12,     // Apple "proximity pairing": AirPods, Beats
  WSL_BLE_TAG_FASTPAIR = 13,    // Google Fast Pair: mostly earbuds and headphones
  WSL_BLE_TAG_EXPOSURE = 14,    // COVID exposure notification
  WSL_BLE_TAG_BTHOME = 15,
  WSL_BLE_TAG_HEART_RATE = 16,
  WSL_BLE_TAG_HID = 17,         // keyboard, mouse, remote control
  WSL_BLE_TAG_CYCLING = 18,     // bike speed / cadence / power sensor
  WSL_BLE_TAG_FITNESS = 19,     // treadmill, rower, indoor bike
  WSL_BLE_TAG_ENVIRONMENT = 20, // temperature / humidity sensor

  // Things that only say who made them.
  WSL_BLE_TAG_APPLE = 32,
  WSL_BLE_TAG_MICROSOFT = 33,
  WSL_BLE_TAG_SAMSUNG = 34,
  WSL_BLE_TAG_GOOGLE = 35,
  WSL_BLE_TAG_XIAOMI = 36,
  WSL_BLE_TAG_HUAMI = 37,       // Amazfit, Mi Band
  WSL_BLE_TAG_AMAZON = 38,
  WSL_BLE_TAG_GARMIN = 39,
  WSL_BLE_TAG_SONY = 40,
  WSL_BLE_TAG_BOSE = 41,
  WSL_BLE_TAG_HUAWEI = 42,
  WSL_BLE_TAG_LG = 43,
  WSL_BLE_TAG_POLAR = 44,
  WSL_BLE_TAG_RUUVI = 45,
  WSL_BLE_TAG_ESPRESSIF = 46,

  WSL_BLE_TAG_MAX = 63,
};

static inline bool wsl_ble_is_tracker(uint8_t tag) { return tag >= 1 && tag <= WSL_BLE_TAG_TRACKER_LAST; }

// The more telling of two tags (0 = none).
static inline uint8_t wsl_ble_better_tag(uint8_t a, uint8_t b) { return !a ? b : !b ? a : a < b ? a : b; }

// Text for the Tab5's list; nullptr for "nothing known".
static inline const char* wsl_ble_tag_name(uint8_t tag) {
  switch (tag) {
    case WSL_BLE_TAG_FINDMY: return "Apple Find My device";
    case WSL_BLE_TAG_TILE: return "Tile tracker";
    case WSL_BLE_TAG_SMARTTAG: return "Samsung SmartTag";
    case WSL_BLE_TAG_GOOGLE_FMD: return "Google Find My Device tag";
    case WSL_BLE_TAG_CHIPOLO: return "Chipolo tracker";
    case WSL_BLE_TAG_IBEACON: return "iBeacon";
    case WSL_BLE_TAG_EDDYSTONE: return "Eddystone beacon";
    case WSL_BLE_TAG_AIRPODS: return "Apple AirPods / Beats";
    case WSL_BLE_TAG_FASTPAIR: return "Fast Pair earbuds / headset";
    case WSL_BLE_TAG_EXPOSURE: return "Exposure notification";
    case WSL_BLE_TAG_BTHOME: return "BTHome sensor";
    case WSL_BLE_TAG_HEART_RATE: return "Heart-rate sensor";
    case WSL_BLE_TAG_HID: return "Keyboard / mouse / remote";
    case WSL_BLE_TAG_CYCLING: return "Bike sensor";
    case WSL_BLE_TAG_FITNESS: return "Fitness machine";
    case WSL_BLE_TAG_ENVIRONMENT: return "Temperature sensor";
    case WSL_BLE_TAG_APPLE: return "Apple device";
    case WSL_BLE_TAG_MICROSOFT: return "Microsoft device";
    case WSL_BLE_TAG_SAMSUNG: return "Samsung device";
    case WSL_BLE_TAG_GOOGLE: return "Google device";
    case WSL_BLE_TAG_XIAOMI: return "Xiaomi device";
    case WSL_BLE_TAG_HUAMI: return "Amazfit / Mi Band";
    case WSL_BLE_TAG_AMAZON: return "Amazon device";
    case WSL_BLE_TAG_GARMIN: return "Garmin device";
    case WSL_BLE_TAG_SONY: return "Sony device";
    case WSL_BLE_TAG_BOSE: return "Bose device";
    case WSL_BLE_TAG_HUAWEI: return "Huawei device";
    case WSL_BLE_TAG_LG: return "LG device";
    case WSL_BLE_TAG_POLAR: return "Polar device";
    case WSL_BLE_TAG_RUUVI: return "Ruuvi sensor";
    case WSL_BLE_TAG_ESPRESSIF: return "ESP32 device";
    default: return nullptr;
  }
}

// A Bluetooth device's entry in a node's device list carries this in the
// `channel` byte (Bluetooth has no channel to report).
static inline uint8_t wsl_ble_info(uint8_t addrClass, uint8_t tag) { return (uint8_t)((tag << 2) | (addrClass & 3)); }
static inline uint8_t wsl_ble_info_class(uint8_t info) { return info & 3; }
static inline uint8_t wsl_ble_info_tag(uint8_t info) { return info >> 2; }

// ---------------------------------------------------------------- advertisement contents

struct WslBleAdv {
  const uint8_t* name = nullptr;   // the device's own name, if the advertisement carries it
  uint8_t nameLen = 0;
  bool nameComplete = false;       // false: a shortened name
  uint8_t tag = WSL_BLE_TAG_NONE;
};

static inline uint8_t wsl_ble_uuid16_tag(uint16_t u, const uint8_t* data, int n) {
  switch (u) {
    case 0xFEED: case 0xFEEC: return WSL_BLE_TAG_TILE;
    case 0xFD5A: return WSL_BLE_TAG_SMARTTAG;
    case 0xFE33: return WSL_BLE_TAG_CHIPOLO;
    case 0xFEAA:   // Eddystone; Google's tracker network reuses it with its own frame types
      if (n >= 1 && (data[0] == 0x40 || data[0] == 0x41)) return WSL_BLE_TAG_GOOGLE_FMD;
      return WSL_BLE_TAG_EDDYSTONE;
    case 0xFE2C: return WSL_BLE_TAG_FASTPAIR;
    case 0xFD6F: return WSL_BLE_TAG_EXPOSURE;
    case 0xFCD2: return WSL_BLE_TAG_BTHOME;
    case 0xFE95: return WSL_BLE_TAG_XIAOMI;
    case 0x180D: return WSL_BLE_TAG_HEART_RATE;
    case 0x1812: return WSL_BLE_TAG_HID;
    case 0x1816: case 0x1818: return WSL_BLE_TAG_CYCLING;
    case 0x1826: return WSL_BLE_TAG_FITNESS;
    case 0x181A: return WSL_BLE_TAG_ENVIRONMENT;
    default: return WSL_BLE_TAG_NONE;
  }
}

// d/n: manufacturer data after the two company-id bytes.
static inline uint8_t wsl_ble_company_tag(uint16_t company, const uint8_t* d, int n) {
  switch (company) {
    case 0x004C: {   // Apple: a run of [type][length][data] messages
      uint8_t tag = WSL_BLE_TAG_APPLE;
      for (int i = 0; i + 2 <= n;) {
        const uint8_t t = d[i], l = d[i + 1];
        if (t == 0x12) tag = wsl_ble_better_tag(tag, WSL_BLE_TAG_FINDMY);
        else if (t == 0x02 && l == 0x15) tag = wsl_ble_better_tag(tag, WSL_BLE_TAG_IBEACON);
        else if (t == 0x07) tag = wsl_ble_better_tag(tag, WSL_BLE_TAG_AIRPODS);
        i += 2 + l;
      }
      return tag;
    }
    case 0x0006: return WSL_BLE_TAG_MICROSOFT;
    case 0x0075: return WSL_BLE_TAG_SAMSUNG;
    case 0x00E0: return WSL_BLE_TAG_GOOGLE;
    case 0x038F: return WSL_BLE_TAG_XIAOMI;
    case 0x0157: return WSL_BLE_TAG_HUAMI;
    case 0x0171: return WSL_BLE_TAG_AMAZON;
    case 0x0087: return WSL_BLE_TAG_GARMIN;
    case 0x012D: return WSL_BLE_TAG_SONY;
    case 0x009E: return WSL_BLE_TAG_BOSE;
    case 0x027D: return WSL_BLE_TAG_HUAWEI;
    case 0x00C4: return WSL_BLE_TAG_LG;
    case 0x006B: return WSL_BLE_TAG_POLAR;
    case 0x0499: return WSL_BLE_TAG_RUUVI;
    case 0x02E5: return WSL_BLE_TAG_ESPRESSIF;
    default: return WSL_BLE_TAG_NONE;
  }
}

// p/len: the data part of an advertisement, a run of [length][type][data]
// fields. Anything malformed ends the walk; what was read before it stands.
static inline void wsl_ble_parse_adv(const uint8_t* p, int len, WslBleAdv& out) {
  out = WslBleAdv();
  for (int i = 0; i + 1 < len;) {
    const uint8_t l = p[i];
    if (l == 0 || i + 1 + l > len) break;
    const uint8_t type = p[i + 1];
    const uint8_t* d = p + i + 2;
    const int n = l - 1;
    switch (type) {
      case 0x08:   // shortened local name
      case 0x09:   // complete local name
        if (n > 0 && n <= 32 && (type == 0x09 || !out.name)) {
          out.name = d;
          out.nameLen = (uint8_t)n;
          out.nameComplete = type == 0x09;
        }
        break;
      case 0x02:   // lists of 16-bit service ids
      case 0x03:
        for (int k = 0; k + 2 <= n; k += 2)
          out.tag = wsl_ble_better_tag(out.tag, wsl_ble_uuid16_tag((uint16_t)(d[k] | d[k + 1] << 8), nullptr, 0));
        break;
      case 0x16:   // service data: a 16-bit service id, then that service's bytes
        if (n >= 2) out.tag = wsl_ble_better_tag(out.tag, wsl_ble_uuid16_tag((uint16_t)(d[0] | d[1] << 8), d + 2, n - 2));
        break;
      case 0xFF:   // manufacturer data: a company id, then whatever the maker likes
        if (n >= 2) out.tag = wsl_ble_better_tag(out.tag, wsl_ble_company_tag((uint16_t)(d[0] | d[1] << 8), d + 2, n - 2));
        break;
    }
    i += 1 + l;
  }
}

// ---------------------------------------------------------------- HCI: the radio's own language
//
// The nodes talk to their Bluetooth radio directly, without a Bluetooth
// "host" stack: four commands start a scan, and from then on the radio sends
// an event for every advertisement it hears. Packets start with a type byte
// (1 = command, 4 = event).

enum : uint16_t {
  WSL_HCI_RESET          = 0x0C03,
  WSL_HCI_SET_EVENT_MASK = 0x0C01,
  WSL_HCI_LE_SCAN_PARAMS = 0x200B,
  WSL_HCI_LE_SCAN_ENABLE = 0x200C,
};

// Writes a command packet to out (room for 4 + n bytes); returns its length.
static inline int wsl_hci_cmd(uint8_t* out, uint16_t opcode, const uint8_t* params, uint8_t n) {
  out[0] = 0x01;
  out[1] = (uint8_t)opcode;
  out[2] = (uint8_t)(opcode >> 8);
  out[3] = n;
  if (n) memcpy(out + 4, params, n);
  return 4 + n;
}

// True if this packet is the radio's answer to a command; status 0 = done.
static inline bool wsl_hci_cmd_result(const uint8_t* p, int len, uint16_t& opcode, uint8_t& status) {
  if (len < 7 || p[0] != 0x04) return false;
  if (p[1] == 0x0E) {          // Command Complete
    opcode = (uint16_t)(p[4] | p[5] << 8);
    status = p[6];
    return true;
  }
  if (p[1] == 0x0F && p[3]) {  // Command Status, used here only to refuse a command
    opcode = (uint16_t)(p[5] | p[6] << 8);
    status = p[3];
    return true;
  }
  return false;
}

struct WslBleReport {
  uint8_t evtType;       // 0 ADV_IND, 1 ADV_DIRECT_IND, 2 ADV_SCAN_IND, 3 ADV_NONCONN_IND, 4 SCAN_RSP
                         // (from an extended report: the low byte of its own event type)
  uint8_t addrType;
  const uint8_t* addr;   // 6 bytes, least significant first (as sent; written the other way round)
  const uint8_t* data;
  uint8_t dataLen;
  int8_t rssi;           // dBm; 127 = not measured
};

// Calls fn(const WslBleReport&) for each advertising report in an event
// packet and returns how many there were. Anything else, and anything that
// does not add up, gives 0 or stops early.
//
// Reports come in two layouts. The plain one (subevent 0x02) is what the scan
// we ask for produces. The extended one (0x0D) is what a Bluetooth 5 radio
// sends for an extended scan; we never ask for one, and take it all the same.
template <typename F> static inline int wsl_hci_adv_reports(const uint8_t* p, int len, F fn) {
  if (len < 5 || p[0] != 0x04 || p[1] != 0x3E) return 0;   // not an LE Meta event
  const bool ext = p[3] == 0x0D;
  if (p[3] != 0x02 && !ext) return 0;                      // not an advertising report
  const int end = 3 + p[2] < len ? 3 + p[2] : len;
  int left = p[4], i = 5, done = 0;
  while (left-- > 0) {
    if (ext) {
      // type(2) addrType addr(6) phy phy set power level interval(2) directType direct(6) length data
      if (i + 24 > end) break;
      const uint8_t dl = p[i + 23];
      if (i + 24 + dl > end) break;
      if (p[i + 2] != 0xFF) {   // 0xFF: sent without an address, so nothing to file it under
        const WslBleReport r = {p[i], p[i + 2], p + i + 3, p + i + 24, dl, (int8_t)p[i + 13]};
        fn(r);
        done++;
      }
      i += 24 + dl;
    } else {
      // type addrType addr(6) length data level
      if (i + 10 > end) break;
      const uint8_t dl = p[i + 8];
      if (dl > 31 || i + 10 + dl > end) break;
      const WslBleReport r = {p[i], p[i + 1], p + i + 2, p + i + 9, dl, (int8_t)p[i + 9 + dl]};
      fn(r);
      done++;
      i += 10 + dl;
    }
  }
  return done;
}
