// WiFi Source Locator - wire protocol shared by the XIAO nodes and the Tab5.
//
// Wired nodes are I2C slaves at WSL_I2C_BASE + node id (0..7). The Tab5 is the
// master. Every exchange is two separate transactions:
//
//   1. master writes   [cmd][args...][crc8]
//   2. master reads    a fixed-size response for that cmd, ending in crc8
//
// Remote (wireless) nodes talk ESP-NOW broadcast to whichever wired node the
// Tab5 has flagged as relay; they show up as node ids 8..15.
//
// A wired node listens either for WiFi or for Bluetooth LE, whichever the
// Tab5 asks for with WSL_FLAG_BLE. That was added without changing the size or
// layout of anything, so old and new firmware still understand each other:
// a node that knows Bluetooth says so in its status (WSL_FLAG_CAN_BLE), and
// one that does not simply goes on listening for WiFi.
//
// The same goes for new firmware sent over these wires (WSL_CMD_FW_*, see
// wsl_fw.h): a node that takes it says so with WSL_FLAG_CAN_UPDATE.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define WSL_PROTO_VERSION 1
#define WSL_I2C_BASE      0x30
#define WSL_MAX_WIRED     8
#define WSL_MAX_NODES     16  // 0..7 wired, 8..15 remote
#define WSL_MAGIC         0xA5
#define WSL_DEV_PER_PAGE  16
#define WSL_REMOTE_PER_RESP 8
#define WSL_AGE_NEVER     0xFFFF

enum : uint8_t {
  WSL_CMD_SET_MODE    = 1,  // args: WslModeArgs
  WSL_CMD_GET_STATUS  = 2,  // -> WslStatusResp
  WSL_CMD_GET_TRACK   = 3,  // -> WslTrackResp (clears the accumulators)
  WSL_CMD_GET_DEVICES = 4,  // args: page -> WslDevResp
  WSL_CMD_GET_SSID    = 5,  // args: mac[6] -> WslSsidResp
  WSL_CMD_GET_REMOTE  = 6,  // -> WslRemoteResp (drains the relay queue)
  // New firmware for the node, from the Tab5 (wsl_fw.h tells the whole story).
  WSL_CMD_FW_STATUS   = 7,  // -> WslFwResp: the firmware it runs, and how an update is going
  WSL_CMD_FW_BEGIN    = 8,  // args: WslFwBegin. The node makes room; it is off the bus while it does
  WSL_CMD_FW_DATA     = 9,  // the next piece (its own, longer frame: see WSL_FW_CHUNK)
  WSL_CMD_FW_END      = 10, // all sent: check it, and restart into it
  WSL_CMD_FW_ABORT    = 11, // give up: restart into the firmware it has
  WSL_CMD_FW_KEEP     = 12, // to new firmware on trial: we hear you, stay
};

enum : uint8_t { WSL_MODE_IDLE = 0, WSL_MODE_SCAN = 1, WSL_MODE_TRACK = 2 };

enum : uint8_t {
  WSL_KIND_UNKNOWN = 0,
  WSL_KIND_AP      = 1,
  WSL_KIND_STA     = 2,
  WSL_KIND_BLE     = 3,     // a Bluetooth LE device (see wsl_ble.h)
  WSL_KIND_MASK    = 0x0F,
  WSL_KIND_HAS_SSID = 0x80, // the node knows its name: fetch it with WSL_CMD_GET_SSID
};

enum : uint8_t {
  // Orders (WslModeArgs.flags), echoed in the status.
  WSL_FLAG_RELAY    = 0x01, // send beacons for remote nodes while tracking
  WSL_FLAG_BLE      = 0x02, // listen for Bluetooth LE instead of WiFi; in a status: doing so
  // Status only (WslStatusResp.flags).
  WSL_FLAG_CAN_UPDATE = 0x20, // this firmware takes new firmware over the wire (WSL_CMD_FW_*)
  WSL_FLAG_CAN_BLE  = 0x40, // this firmware knows the Bluetooth mode
  WSL_FLAG_BLE_FAIL = 0x80, // asked for Bluetooth, but the radio would not start
};

enum : uint8_t { WSL_CHIP_OTHER = 0, WSL_CHIP_C3 = 1, WSL_CHIP_S3 = 2, WSL_CHIP_C6 = 3 };

#pragma pack(push, 1)

struct WslModeArgs {
  uint8_t mode;
  uint8_t channel;    // track channel (ignored while scanning, and for Bluetooth)
  uint8_t mac[6];     // transmitter address to track
  uint8_t flags;      // WSL_FLAG_*
  uint8_t hop_10ms;   // scan dwell per channel, in 10 ms units
};

struct WslStatusResp {
  uint8_t magic, cmd;
  uint8_t proto, node_id, chip, mode, channel, flags;
  uint8_t dev_count;
  uint8_t remote_pending;
  uint16_t uptime_s;
  uint8_t crc;
};

struct WslTrackResp {
  uint8_t magic, cmd;
  uint8_t seq;
  uint8_t channel;    // the WiFi channel being listened on; 0 = listening for Bluetooth
  uint16_t count;     // target frames heard since the previous GET_TRACK
  int32_t sum;        // sum of their RSSI values (dBm)
  int8_t max;
  uint16_t age_ms;    // time since the most recent target frame, WSL_AGE_NEVER if none
  uint8_t crc;
};

struct WslDevEntry {
  uint8_t mac[6];
  int8_t rssi;
  uint8_t channel;    // WiFi channel; for WSL_KIND_BLE: address class and type (wsl_ble_info)
  uint8_t kind;       // WSL_KIND_* | WSL_KIND_HAS_SSID
  uint8_t age_s;
  uint16_t count;
};

struct WslDevResp {
  uint8_t magic, cmd;
  uint8_t page, pages, n;
  WslDevEntry e[WSL_DEV_PER_PAGE];
  uint8_t crc;
};

struct WslSsidResp {
  uint8_t magic, cmd;
  uint8_t mac[6];
  uint8_t len;        // 0 = unknown / hidden
  char ssid[32];      // network name, or a Bluetooth device's own name
  uint8_t crc;
};

struct WslRemoteEntry {
  uint8_t node_id;    // 8..15
  uint8_t seq;
  uint8_t channel;
  int8_t max;
  uint16_t count;
  int32_t sum;
};

struct WslRemoteResp {
  uint8_t magic, cmd;
  uint8_t n;
  WslRemoteEntry e[WSL_REMOTE_PER_RESP];
  uint8_t crc;
};

// --- New firmware over the wire.
//
// A piece of firmware travels as  [WSL_CMD_FW_DATA][offset: 3 bytes][data][crc16: 2 bytes],
// low byte first. (The other commands end in a crc8; 240 bytes deserve better.)
// The whole frame must stay under 256 bytes: the I2C library on the node
// counts what it receives in a single byte.
#define WSL_FW_CHUNK     240
#define WSL_FW_FRAME_MAX (1 + 3 + WSL_FW_CHUNK + 2)

struct WslFwBegin {
  uint32_t size;      // bytes of firmware to come
  uint32_t crc32;     // of all of them
  uint8_t chip;       // WSL_CHIP_* it was built for
  uint8_t spare;      // 0
};

enum : uint8_t {      // WslFwResp.state
  WSL_FW_IDLE      = 0,  // no update going on
  WSL_FW_PREPARING = 1,  // making room (never seen on the wire: the node is off the bus)
  WSL_FW_RECEIVING = 2,  // ready for the piece at `offset`
  WSL_FW_CHECKING  = 3,  // all received, being checked (off the bus again)
  WSL_FW_DONE      = 4,  // checked and accepted: restarting into it
  WSL_FW_FAILED    = 5,  // see `error`
};

enum : uint8_t {      // WslFwResp.error
  WSL_FW_OK        = 0,
  WSL_FW_ERR_CHIP  = 1,  // built for another kind of board
  WSL_FW_ERR_SIZE  = 2,  // does not fit
  WSL_FW_ERR_ROOM  = 3,  // no second firmware slot to write to, or it would not erase
  WSL_FW_ERR_WRITE = 4,  // the flash would not take it
  WSL_FW_ERR_CRC   = 5,  // what arrived is not what was sent
  WSL_FW_ERR_IMAGE = 6,  // it arrived whole, but it is not valid firmware for this chip
  WSL_FW_ERR_BOOT  = 7,  // could not be made the firmware to start
};

enum : uint8_t {      // WslFwResp.flags
  WSL_FWF_BUSY  = 0x01,  // a piece is being written right now
  WSL_FWF_TRIAL = 0x02,  // running new firmware that it has not been told to keep yet (WSL_CMD_FW_KEEP)
  WSL_FWF_HASH  = 0x04,  // `hash` has been worked out
};

struct WslFwResp {
  uint8_t magic, cmd;
  uint8_t state;      // WSL_FW_*
  uint8_t error;      // WSL_FW_ERR_*, while state is WSL_FW_FAILED
  uint32_t offset;    // bytes of new firmware written so far
  uint16_t version;   // of the firmware that is running
  uint8_t flags;      // WSL_FWF_*
  uint8_t slot;       // which of its two firmware slots is running: a successful update changes it
  uint8_t hash[4];    // start of the running firmware's SHA-256, the one at the end of its file
  uint8_t crc;
};

// ESP-NOW payloads (broadcast).
#define WSL_NOW_MAGIC "WSL1"
enum : uint8_t { WSL_NOW_BEACON = 1, WSL_NOW_REPORT = 2 };

struct WslNowBeacon {   // relay node -> remote nodes, ~4 Hz while tracking
  char magic[4];
  uint8_t type;
  uint8_t mode;
  uint8_t channel;
  uint8_t mac[6];
};

struct WslNowReport {   // remote node -> relay node, ~5 Hz while tracking
  char magic[4];
  uint8_t type;
  WslRemoteEntry e;
};

#pragma pack(pop)

static inline uint8_t wsl_crc8(const uint8_t* d, size_t n) {
  uint8_t c = 0x5A;
  while (n--) {
    c ^= *d++;
    for (int i = 0; i < 8; i++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
  }
  return c;
}

// Fill in / verify the trailing crc of a response struct.
template <typename T> static inline void wsl_seal(T& r) {
  r.crc = wsl_crc8((const uint8_t*)&r, sizeof(T) - 1);
}
template <typename T> static inline bool wsl_check(const T& r, uint8_t cmd) {
  return r.magic == WSL_MAGIC && r.cmd == cmd &&
         r.crc == wsl_crc8((const uint8_t*)&r, sizeof(T) - 1);
}
