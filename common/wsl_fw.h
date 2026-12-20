// WiFi Source Locator - new firmware for the nodes, sent by the Tab5 over the
// same four wires it polls them on.
//
// What happens, one node at a time:
//
//   1. The Tab5 reads a node firmware file from its SD card and checks it from
//      end to end (fwScanImage): the right kind of file, undamaged, and saying
//      which board it is for.
//   2. WSL_CMD_FW_BEGIN. The node leaves the bus, erases its spare firmware
//      slot and comes back with its I2C timing set for a fast bus. The Tab5
//      tries 400 kHz, then 200, and otherwise stays at 100: whatever the wiring
//      carries.
//   3. WSL_CMD_FW_DATA, 240 bytes at a time. The node only owns up to a piece
//      once it is in flash, so one that got lost or damaged is simply sent again.
//   4. WSL_CMD_FW_END. The node leaves the bus once more, checks the whole
//      image and restarts into it.
//   5. The new firmware is on trial. The Tab5 asks it what it runs, and when
//      the answer arrives in one piece tells it to stay (WSL_CMD_FW_KEEP). If
//      that has not happened after 40 seconds (firmware that cannot use the
//      bus, say, or that hangs) the node goes back to the old one by itself.
//
// Until step 4 succeeds the firmware the node was running is untouched, so
// pulling the plug at any point costs nothing but the time.
//
// Plain C++ throughout, so that all of it runs in the PC tests: the node's side
// (FwReceiver) and the Tab5's (FwSender) are tested against each other there.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <atomic>

#include "wsl_proto.h"

namespace wsl {

// ---------------------------------------------------------------- checksums

static inline uint16_t fwCrc16(const uint8_t* d, size_t n, uint16_t c = 0xFFFF) {
  while (n--) {
    c ^= (uint16_t)(*d++ << 8);
    for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
  }
  return c;
}

// The usual CRC-32 (zip, PNG). Pass the previous result back in to carry on.
static inline uint32_t fwCrc32(const uint8_t* d, size_t n, uint32_t c = 0) {
  c = ~c;
  while (n--) {
    c ^= *d++;
    for (int i = 0; i < 8; i++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
  }
  return ~c;
}

// SHA-256, to check a firmware file against the digest at its end.
class Sha256 {
 public:
  Sha256() { reset(); }
  void reset() {
    static const uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h, init, sizeof(h));
    total = 0;
    fill = 0;
  }
  void add(const uint8_t* d, size_t n) {
    total += n;
    while (n) {
      if (fill == 0 && n >= 64) {
        block(d);
        d += 64;
        n -= 64;
        continue;
      }
      const size_t k = n < 64 - fill ? n : 64 - fill;
      memcpy(buf + fill, d, k);
      fill += k;
      d += k;
      n -= k;
      if (fill == 64) {
        block(buf);
        fill = 0;
      }
    }
  }
  void finish(uint8_t out[32]) {
    const uint64_t bits = total * 8;
    const uint8_t one = 0x80, zero = 0;
    add(&one, 1);
    while (fill != 56) add(&zero, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    add(len, 8);
    for (int i = 0; i < 8; i++)
      for (int k = 0; k < 4; k++) out[4 * i + k] = (uint8_t)(h[i] >> (24 - 8 * k));
  }

 private:
  uint32_t h[8];
  uint8_t buf[64];
  uint64_t total;
  size_t fill;

  static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
  void block(const uint8_t* p) {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
      w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
      const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
      const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
      const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      hh = g; g = f; f = e; e = d + t1;
      d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
};

// ---------------------------------------------------------------- what a firmware file is
//
// Every node firmware from version 4 on carries a small tag, so that the Tab5
// can tell what a file is before it sends it anywhere: its version, the board
// it is for, and whether it is for a wired node at all.

enum : uint8_t { FW_ROLE_WIRED = 0, FW_ROLE_REMOTE = 1 };

#pragma pack(push, 1)
struct FwTag {
  char magic[8];      // "WSL#NODE"
  uint16_t version;
  uint8_t chip;       // WSL_CHIP_*
  uint8_t role;       // FW_ROLE_*
  uint8_t proto;      // WSL_PROTO_VERSION
  uint8_t crc;        // wsl_crc8 of all the above
};
#pragma pack(pop)

constexpr uint8_t fwCrc8c(const uint8_t* d, int n) {   // wsl_crc8, usable while compiling
  uint8_t c = 0x5A;
  for (int k = 0; k < n; k++) {
    c ^= d[k];
    for (int i = 0; i < 8; i++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
  }
  return c;
}

constexpr FwTag fwMakeTag(uint16_t version, uint8_t chip, uint8_t role) {
  const uint8_t b[13] = {'W', 'S', 'L', '#', 'N', 'O', 'D', 'E', (uint8_t)(version & 0xFF),
                         (uint8_t)(version >> 8), chip, role, WSL_PROTO_VERSION};
  return FwTag{{'W', 'S', 'L', '#', 'N', 'O', 'D', 'E'}, version, chip, role, WSL_PROTO_VERSION, fwCrc8c(b, 13)};
}

static inline bool fwFindTag(const uint8_t* d, size_t n, FwTag& out) {
  static const char M[8] = {'W', 'S', 'L', '#', 'N', 'O', 'D', 'E'};
  for (size_t i = 0; i + sizeof(FwTag) <= n; i++) {
    if (d[i] != (uint8_t)M[0] || memcmp(d + i, M, 8) != 0) continue;
    if (wsl_crc8(d + i, sizeof(FwTag) - 1) != d[i + sizeof(FwTag) - 1]) continue;
    memcpy(&out, d + i, sizeof(FwTag));
    return true;
  }
  return false;
}

enum : uint8_t {          // why a file cannot be sent to a node
  FW_FILE_OK = 0,
  FW_FILE_NOT_FIRMWARE,   // not a program for an ESP32 at all
  FW_FILE_OTHER_CHIP,     // for a chip that no node uses (the Tab5's own firmware, say)
  FW_FILE_DAMAGED,        // cut short, or its checksums do not add up
  FW_FILE_NO_TAG,         // a program, but not node firmware of version 4 or later
  FW_FILE_REMOTE,         // for a remote node: those have no wires to be reached by
  FW_FILE_MIXED_UP,       // its tag and its header name different chips
  FW_FILE_TOO_NEW,        // talks to the Tab5 in a way this Tab5 firmware does not know yet
  FW_FILE_TOO_OLD,        // ...or no longer knows
};

struct FwFileInfo {
  uint8_t why = FW_FILE_NOT_FIRMWARE;
  uint32_t start = 0;     // where the program begins in the file
  uint32_t size = 0;      // its length
  uint32_t crc32 = 0;
  uint8_t chip = WSL_CHIP_OTHER;
  uint16_t version = 0;
  uint8_t hash[32] = {0}; // the SHA-256 at its end: tells any two builds apart
  bool ok() const { return why == FW_FILE_OK; }
};

static inline uint32_t fwLe32(const uint8_t* p) {
  return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// Checks a whole firmware file held in memory. Both kinds of file work: the
// program alone, and a complete flash image (bootloader and all, the kind that
// is flashed at address 0), where the program sits at 0x10000.
static inline bool fwScanImage(const uint8_t* f, size_t len, FwFileInfo& out) {
  out = FwFileInfo();
  // A program starts with 0xE9 and, 32 bytes in, the "application description".
  const auto isApp = [&](size_t at) { return len >= at + 64 && f[at] == 0xE9 && fwLe32(f + at + 32) == 0xABCD5432u; };
  size_t start = 0;
  if (!isApp(0)) {
    if (!isApp(0x10000)) return false;
    start = 0x10000;
  }
  const uint8_t* a = f + start;
  const size_t n = len - start;
  const unsigned chipId = a[12] | a[13] << 8;
  out.chip = chipId == 5 ? WSL_CHIP_C3 : chipId == 9 ? WSL_CHIP_S3 : chipId == 13 ? WSL_CHIP_C6 : WSL_CHIP_OTHER;
  if (out.chip == WSL_CHIP_OTHER) {
    out.why = FW_FILE_OTHER_CHIP;
    return false;
  }

  // A 24-byte header, then a[1] segments of [address][length][data], padding
  // up to a checksum byte that ends a 16-byte row, and a SHA-256 of all that.
  out.why = FW_FILE_DAMAGED;
  const int segs = a[1];
  if (segs < 1 || segs > 16 || a[23] != 1) return false;   // a[23]: "a SHA-256 follows"
  size_t pos = 24;
  uint8_t sum = 0xEF;
  for (int s = 0; s < segs; s++) {
    if (pos + 8 > n) return false;
    const uint32_t l = fwLe32(a + pos + 4);
    pos += 8;
    if (l > n - pos) return false;
    for (uint32_t i = 0; i < l; i++) sum ^= a[pos + i];
    pos += l;
  }
  const size_t body = (pos + 16) & ~(size_t)15;
  if (body + 32 > n || a[body - 1] != sum) return false;
  Sha256 sha;
  sha.add(a, body);
  sha.finish(out.hash);
  if (memcmp(out.hash, a + body, 32) != 0) return false;
  out.start = (uint32_t)start;
  out.size = (uint32_t)(body + 32);
  out.crc32 = fwCrc32(a, out.size);

  FwTag tag;
  if (!fwFindTag(a, out.size, tag)) {
    out.why = FW_FILE_NO_TAG;
    return false;
  }
  out.version = tag.version;
  if (tag.chip != out.chip) {
    out.why = FW_FILE_MIXED_UP;
    return false;
  }
  if (tag.role != FW_ROLE_WIRED) {
    out.why = FW_FILE_REMOTE;
    return false;
  }
  if (tag.proto != WSL_PROTO_VERSION) {   // a node running this would not be understood
    out.why = tag.proto > WSL_PROTO_VERSION ? FW_FILE_TOO_NEW : FW_FILE_TOO_OLD;
    return false;
  }
  out.why = FW_FILE_OK;
  return true;
}

// ---------------------------------------------------------------- who a node is
//
// A node's number and I2C pins come from how its firmware was built
// (-DNODE_ID=.., -DSAME_SIDE_WIRING), and the number can be changed from its
// console. One firmware file from the SD card goes to every node, though, so
// across such an update a node has to stay who it was, whatever that file was
// built for. The rule:
//
//   - Firmware flashed over USB means what it says: the node takes its number
//     and pins from it. (A number set from the console outlives that, unless
//     the new firmware was built for a different number than the last one.)
//   - Firmware that arrived as an update changes neither.
//
// The node tells the two apart by its chip's own record of how the running
// firmware got there (`viaUsb`), and, should a flashing tool have left that
// record alone, by a fingerprint of the firmware it last settled on: firmware
// with another fingerprint, and no note that an update was on its way, can
// only have come over USB too. This is the book-keeping for that; the node
// keeps a NodeStore in its settings.

struct NodeStore {
  bool hasId = false;
  uint8_t id = 0;             // the number set from the console
  bool hasUsb = false;
  uint8_t usbId = 0;          // the number the firmware last flashed over USB was built for
  bool hasPins = false;
  uint8_t sda = 0, scl = 0;   // ...and its pins
  bool hasFp = false;
  uint32_t fp = 0;            // fingerprint of the firmware last settled on
  bool keep = false;          // an update is on its way in: stay as you are until it has proved itself
};

struct NodeIdent {
  uint8_t id, sda, scl;
};

// At start-up: who is this node? `fp` is the running firmware's fingerprint.
static inline NodeIdent identBoot(NodeStore& s, uint8_t buildId, uint8_t buildSda, uint8_t buildScl, uint32_t fp,
                                  bool viaUsb) {
  const bool overUsb = viaUsb || (!s.keep && (!s.hasFp || s.fp != fp));
  if (overUsb) {   // (every start of such firmware comes through here; after the first it changes nothing)
    if (!s.hasUsb || s.usbId != buildId) s.hasId = false;   // built for another number: that is the one meant
    s.hasUsb = true;
    s.usbId = buildId;
    s.hasPins = true;
    s.sda = buildSda;
    s.scl = buildScl;
  }
  // (Nothing on record and no USB flash to go by cannot happen. If it does,
  // the firmware's own values are the best there is.)
  if (!s.hasUsb) {
    s.hasUsb = true;
    s.usbId = buildId;
  }
  if (!s.hasPins) {
    s.hasPins = true;
    s.sda = buildSda;
    s.scl = buildScl;
  }
  NodeIdent me;
  me.id = (uint8_t)((s.hasId ? s.id : s.usbId) % WSL_MAX_WIRED);
  me.sda = s.sda;
  me.scl = s.scl;
  return me;
}

// Once the running firmware is here to stay: at start-up if it is not on
// trial, otherwise when the Tab5 says it may stay.
static inline void identSettle(NodeStore& s, uint32_t fp) {
  s.hasFp = true;
  s.fp = fp;
  s.keep = false;
}

// Just before restarting into firmware that arrived as an update.
static inline void identCarry(NodeStore& s, const NodeIdent& me) {
  if (!s.hasId && !s.hasUsb) {
    s.hasUsb = true;
    s.usbId = me.id;
  }
  if (!s.hasPins) {
    s.hasPins = true;
    s.sda = me.sda;
    s.scl = me.scl;
  }
  s.keep = true;
}

// ---------------------------------------------------------------- the node's side

// What the receiver needs from the board it runs on.
struct FwTarget {
  virtual uint32_t ms() = 0;
  // Leave the bus, make room for `size` bytes, come back. False: there is none.
  virtual bool begin(uint32_t size) = 0;
  virtual bool write(const uint8_t* d, size_t n) = 0;
  // Leave the bus, check what was written and make it the firmware to start.
  // 0, and still off the bus (a restart follows); or back on it with a WSL_FW_ERR_*.
  virtual uint8_t finish() = 0;
  virtual void restart() = 0;   // on a real node this does not return
};

// Frames arrive in the I2C task; flash is written from the main loop. The two
// only meet in a handful of single values, each written by one side only:
// the I2C side posts requests and hands over one piece at a time (`pend`), the
// loop owns the state, the offset and everything that touches flash.
class FwReceiver {
 public:
  uint8_t chip = WSL_CHIP_OTHER;   // what this node is...
  uint32_t room = 0;               // ...and how much firmware its spare slot holds

  // --- I2C side (the crc8 of these frames has been checked by the caller)
  void begin(const WslFwBegin& b, uint32_t now) {
    lastCmd = now;
    const uint8_t s = st;
    if (req != REQ_NONE || !(s == WSL_FW_IDLE || s == WSL_FW_RECEIVING || s == WSL_FW_FAILED)) return;
    want = b;
    req = REQ_BEGIN;
  }
  void end(uint32_t now) {
    lastCmd = now;
    if (req == REQ_NONE && st == WSL_FW_RECEIVING && pend == 0 && offset == size) req = REQ_END;
  }
  void abort(uint32_t now) {
    lastCmd = now;
    req = REQ_ABORT;
  }
  // One WSL_CMD_FW_DATA frame, complete with its own crc16.
  void data(const uint8_t* in, int len, uint32_t now) {
    if (len < 1 + 3 + 1 + 2 || len > WSL_FW_FRAME_MAX) return;
    if (fwCrc16(in, len - 2) != (uint16_t)(in[len - 2] | in[len - 1] << 8)) return;
    lastCmd = now;
    if (req != REQ_NONE || st != WSL_FW_RECEIVING || pend != 0) return;
    const uint32_t off = in[1] | (uint32_t)in[2] << 8 | (uint32_t)in[3] << 16;
    const uint32_t n = (uint32_t)len - 6;
    if (off != offset || n > size - off) return;   // not the piece we are waiting for: a repeat, usually
    memcpy(buf, in + 4, n);
    pend = (uint16_t)n;
  }
  // Fills in the update's part of a WSL_CMD_FW_STATUS reply.
  void status(WslFwResp& r, uint32_t now) {
    lastCmd = now;
    const uint8_t q = req;
    r.state = q == REQ_BEGIN ? (uint8_t)WSL_FW_PREPARING : q == REQ_END ? (uint8_t)WSL_FW_CHECKING : (uint8_t)st;
    r.error = error;
    r.offset = offset;
    if (pend) r.flags |= WSL_FWF_BUSY;
  }

  // --- main loop
  void work(FwTarget& t) {
    const uint8_t q = req.exchange(REQ_NONE);
    if (q == REQ_ABORT) {
      if (active) {
        t.restart();
        return;
      }
      pend = 0;
      error = WSL_FW_OK;
      st = WSL_FW_IDLE;
      return;
    }
    if (q == REQ_BEGIN) {
      pend = 0;
      offset = 0;
      crc = 0;
      error = WSL_FW_OK;
      if (want.chip != chip) return fail(WSL_FW_ERR_CHIP);
      if (want.size < 4096 || want.size > room) return fail(WSL_FW_ERR_SIZE);
      size = want.size;
      active = true;
      st = WSL_FW_PREPARING;
      if (!t.begin(size)) return fail(WSL_FW_ERR_ROOM);
      lastCmd = t.ms();
      st = WSL_FW_RECEIVING;
      return;
    }
    if (q == REQ_END) {
      st = WSL_FW_CHECKING;
      if (crc != want.crc32) return fail(WSL_FW_ERR_CRC);
      const uint8_t e = t.finish();
      if (e) return fail(e);
      st = WSL_FW_DONE;
      t.restart();
      return;
    }
    const uint8_t s = st;
    if (s == WSL_FW_RECEIVING && pend) {
      const uint16_t n = pend;
      if (!t.write(buf, n)) {
        fail(WSL_FW_ERR_WRITE);
      } else {
        crc = fwCrc32(buf, n, crc);
        offset = offset + n;
      }
      pend = 0;   // last: only now may the next piece come in
      return;
    }
    if (s == WSL_FW_DONE) {
      t.restart();
      return;
    }
    // The Tab5 has gone quiet in the middle of it all: back to work.
    if (active && (s == WSL_FW_RECEIVING || s == WSL_FW_FAILED) && (int32_t)(t.ms() - lastCmd) > QUIET_MS) t.restart();
  }

  static constexpr int32_t QUIET_MS = 10000;

  // An update has this node's attention: it leaves its radio alone meanwhile.
  bool busy() const { return active; }

 private:
  enum : uint8_t { REQ_NONE, REQ_BEGIN, REQ_END, REQ_ABORT };
  std::atomic<uint8_t> req{REQ_NONE}, st{WSL_FW_IDLE}, error{WSL_FW_OK};
  std::atomic<uint16_t> pend{0};
  std::atomic<uint32_t> offset{0}, lastCmd{0};
  WslFwBegin want = {};
  uint32_t size = 0, crc = 0;
  bool active = false;
  uint8_t buf[WSL_FW_CHUNK];

  void fail(uint8_t e) {
    error = e;
    st = WSL_FW_FAILED;
  }
};

// ---------------------------------------------------------------- the Tab5's side

// What the sender needs from the bus.
struct FwBus {
  virtual bool send(uint8_t node, const uint8_t* frame, size_t n) = 0;   // one write; false if nobody took it
  virtual bool status(uint8_t node, WslFwResp& r) = 0;   // WSL_CMD_FW_STATUS and its reply; false unless it checks out
  virtual void speed(uint32_t hz) = 0;
};

enum : uint8_t {       // why an update did not go through (FwSender::why)
  FW_WHY_NONE = 0,
  FW_WHY_SILENT,       // the node did not answer
  FW_WHY_REFUSED,      // the node said no: see nodeError (a WSL_FW_ERR_*)
  FW_WHY_NO_ROOM,      // it never came back from making room
  FW_WHY_LINK,         // too many pieces lost on the way, even at the slowest speed
  FW_WHY_RESTARTED,    // the node restarted in the middle
  FW_WHY_NOT_BACK,     // it took the firmware and was not heard from again
  FW_WHY_OLD,          // it took the firmware, and then went back to the old one
  FW_WHY_STOPPED,      // stopped by the user
};

// Sends one firmware image to one node. step() does at most one exchange on
// the bus and returns; call it as often as there is time for.
class FwSender {
 public:
  enum Phase : uint8_t { PH_OFF, PH_HELLO, PH_BEGIN, PH_ROOM, PH_PROBE, PH_SEND, PH_ACK, PH_END, PH_CHECK, PH_BACK, PH_OK, PH_FAILED };
  static constexpr uint32_t NORMAL_HZ = 100000;
  static constexpr uint32_t HELLO_MS = 10000;   // how long a node may take to answer at all: it may be restarting
  static constexpr int N_SPEEDS = 3;
  static constexpr uint32_t speedOf(int i) { return i <= 0 ? 400000u : i == 1 ? 200000u : NORMAL_HZ; }

  Phase phase = PH_OFF;
  uint8_t node = 0;
  uint8_t why = FW_WHY_NONE;
  uint8_t nodeError = WSL_FW_OK;
  uint32_t sent = 0, size = 0;   // bytes the node has confirmed, of how many
  uint32_t errors = 0;           // exchanges that had to be repeated
  uint32_t hz = NORMAL_HZ;       // what the firmware is travelling at

  bool running() const { return phase != PH_OFF && phase != PH_OK && phase != PH_FAILED; }
  bool ok() const { return phase == PH_OK; }

  // `image` has to stay where it is until the sender has finished.
  void start(uint8_t node_, const uint8_t* image_, uint32_t size_, uint32_t crc32_, uint8_t chip_, uint32_t now) {
    *this = FwSender();
    node = node_;
    image = image_;
    size = size_;
    crc32 = crc32_;
    chip = chip_;
    phase = PH_HELLO;
    waitUntil = phaseAt = now;
  }

  // Gives up, if the firmware is not all across yet. After that the node is
  // left to finish, which takes seconds: stopping then would only confuse.
  void stop(FwBus& bus) {
    if (!running() || phase >= PH_END) return;
    shortCmd(bus, WSL_CMD_FW_ABORT);   // at the speed it was being talked to...
    bus.speed(NORMAL_HZ);
    shortCmd(bus, WSL_CMD_FW_ABORT);   // ...and at the one it listens to otherwise
    fail(FW_WHY_STOPPED);
  }

  void step(FwBus& bus, uint32_t now) {
    if (!running() || (int32_t)(now - waitUntil) < 0) return;
    WslFwResp r;
    switch (phase) {
      case PH_HELLO: {   // is it there, and what is it running?
        bus.speed(NORMAL_HZ);
        hz = NORMAL_HZ;
        const bool heard = bus.status(node, r);
        const bool finishing = heard && (r.state == WSL_FW_CHECKING || r.state == WSL_FW_DONE);
        const bool onTrial = heard && (r.flags & WSL_FWF_TRIAL);
        if (heard && !finishing && !onTrial) {
          slot0 = r.slot;
          phase = PH_BEGIN;
          phaseAt = now;
          return;
        }
        if (now - phaseAt > HELLO_MS) return fail(FW_WHY_SILENT);
        // New firmware it has not been told to keep: it takes no other until it has.
        if (onTrial && !finishing) shortCmd(bus, WSL_CMD_FW_KEEP);
        waitUntil = now + 250;
        return;
      }

      case PH_BEGIN: {
        uint8_t f[1 + sizeof(WslFwBegin) + 1] = {WSL_CMD_FW_BEGIN};
        WslFwBegin b = {};
        b.size = size;
        b.crc32 = crc32;
        b.chip = chip;
        memcpy(f + 1, &b, sizeof(b));
        f[sizeof(f) - 1] = wsl_crc8(f, sizeof(f) - 1);
        if (!bus.send(node, f, sizeof(f))) {   // (it may have answered just now with a restart already under way)
          if (now - phaseAt > HELLO_MS) return fail(FW_WHY_SILENT);
          waitUntil = now + 250;
          return;
        }
        begins++;
        phase = PH_ROOM;
        phaseAt = now;
        waitUntil = now + 500;
        return;
      }

      case PH_ROOM:   // it is off the bus while it erases: no answer is the expected answer
        if (bus.status(node, r)) {
          if (r.state == WSL_FW_RECEIVING && r.offset == 0) {
            phase = PH_PROBE;
            speedIdx = 0;
            probes = misses = 0;
            lastGood = now;
            setSpeed(bus);
            waitUntil = now + 20;
            return;
          }
          if (r.state == WSL_FW_FAILED) return refused(bus, r.error);
          if (r.state != WSL_FW_PREPARING && now - phaseAt > 1500) {   // it never heard us
            if (begins >= 3) return fail(FW_WHY_SILENT);
            phase = PH_BEGIN;
            phaseAt = now;
            return;
          }
        }
        if (now - phaseAt > 60000) return fail(FW_WHY_NO_ROOM);
        waitUntil = now + 250;
        return;

      case PH_PROBE:   // the fastest speed at which six questions get answered, with one slip allowed
        if (bus.status(node, r) && r.state == WSL_FW_RECEIVING) {
          if (++probes >= 6) phase = PH_SEND;
        } else if (++misses < 2) {
          // once is chance
        } else if (speedIdx < N_SPEEDS - 1) {
          speedIdx++;
          probes = misses = 0;
          setSpeed(bus);
        } else {
          phase = PH_SEND;   // the slowest: it worked a moment ago, and sending gives up if it no longer does
        }
        waitUntil = now + 2;
        return;

      case PH_SEND: {
        chunk = size - sent < WSL_FW_CHUNK ? size - sent : WSL_FW_CHUNK;
        uint8_t f[WSL_FW_FRAME_MAX];
        f[0] = WSL_CMD_FW_DATA;
        f[1] = (uint8_t)sent;
        f[2] = (uint8_t)(sent >> 8);
        f[3] = (uint8_t)(sent >> 16);
        memcpy(f + 4, image + sent, chunk);
        const uint16_t c = fwCrc16(f, 4 + chunk);
        f[4 + chunk] = (uint8_t)c;
        f[5 + chunk] = (uint8_t)(c >> 8);
        bus.send(node, f, 6 + chunk);   // whether it arrived is for the node to say
        phase = PH_ACK;
        polls = 0;
        settle = true;
        return;
      }

      case PH_ACK:
        if (settle) {   // The node is writing the piece to its flash now, and asking in the middle of that
          settle = false;           // only disturbs. (Counted from here: `now` in PH_SEND was before the
          waitUntil = now + 2;      // piece went out, which takes longer than this by itself.)
          return;
        }
        if (!bus.status(node, r)) {
          trouble(bus, now);
          if (!running()) return;
          if (++polls >= 3) phase = PH_SEND;   // send it again; a piece it already has is ignored
          waitUntil = now + (streak < 8 ? 4 : 60);   // nobody there at all: no point in hammering
          return;
        }
        if (r.state == WSL_FW_FAILED) return refused(bus, r.error);
        if (r.state != WSL_FW_RECEIVING) return fail(FW_WHY_RESTARTED);
        if (r.offset == sent + chunk) {
          sent += chunk;
          streak = 0;
          goodHere++;
          lastGood = now;
          phase = sent == size ? PH_END : PH_SEND;
          return;
        }
        if (r.offset == sent) {
          if ((r.flags & WSL_FWF_BUSY) && ++polls < 250) {   // it has it, and is still writing
            waitUntil = now + 2;
            return;
          }
          trouble(bus, now);            // it never arrived
          if (!running()) return;
          phase = PH_SEND;
          waitUntil = now + 1;
          return;
        }
        if (r.offset > size) return fail(FW_WHY_LINK);
        sent = r.offset;                // somewhere else entirely: take the node's word for it
        phase = sent == size ? PH_END : PH_SEND;
        return;

      case PH_END:
        shortCmd(bus, WSL_CMD_FW_END);
        if (!ends++) phaseAt = now;
        lastWord = now;
        phase = PH_CHECK;
        waitUntil = now + 300;
        return;

      case PH_CHECK:   // it checks what it has off the bus and restarts if all is well: silence is the good sign
        if (bus.status(node, r)) {
          lastWord = now;
          if (r.state == WSL_FW_FAILED) return refused(bus, r.error);
          if (r.state == WSL_FW_DONE || r.state == WSL_FW_IDLE) return goBack(bus, now);
          if (r.state == WSL_FW_RECEIVING) return endAgain();   // our "that was all" got lost
        } else if (now - lastWord > 1500) {
          return goBack(bus, now);   // What it runs next settles it.
        }
        if (now - phaseAt > 40000) return fail(FW_WHY_NOT_BACK);
        waitUntil = now + 300;
        return;

      case PH_BACK:   // restarted, and running from the other slot? Then it is what we sent:
                      // the node only changes slot for firmware it has checked against its SHA-256.
        if (bus.status(node, r)) {
          if (r.state == WSL_FW_FAILED) return refused(bus, r.error);   // its own check turned the firmware down
          if (r.state == WSL_FW_RECEIVING) return endAgain();           // it never heard that this was all
          if (r.state == WSL_FW_IDLE) {
            if (r.slot == slot0) return fail(FW_WHY_OLD);
            if (!(r.flags & WSL_FWF_TRIAL)) {
              phase = PH_OK;
              return;
            }
            // On trial, and we hear it: that is all it had to show. It may stay
            // (and takes itself off the bus for a moment to note that down).
            shortCmd(bus, WSL_CMD_FW_KEEP);
            if (now - phaseAt > 60000) return fail(FW_WHY_NOT_BACK);
            waitUntil = now + 200;
            return;
          }
        }
        if (now - phaseAt > 60000) return fail(FW_WHY_NOT_BACK);
        waitUntil = now + 500;
        return;

      default:
        return;
    }
  }

 private:
  const uint8_t* image = nullptr;
  uint32_t crc32 = 0, chunk = 0;
  uint8_t chip = 0, slot0 = 0;
  uint32_t waitUntil = 0, phaseAt = 0, lastWord = 0;
  uint32_t lastGood = 0;          // when the node last confirmed a piece
  int begins = 0, ends = 0, probes = 0, misses = 0, polls = 0, speedIdx = N_SPEEDS - 1;
  int streak = 0, errsHere = 0, goodHere = 0;   // trouble in a row / at this speed, and pieces through at this speed
  bool settle = false;

  void shortCmd(FwBus& bus, uint8_t cmd) {
    uint8_t f[2];
    f[0] = cmd;
    f[1] = wsl_crc8(f, 1);
    bus.send(node, f, 2);
  }
  void setSpeed(FwBus& bus) {
    hz = speedOf(speedIdx);
    bus.speed(hz);
  }
  void fail(uint8_t w) {
    why = w;
    phase = PH_FAILED;
  }
  void endAgain() {
    if (ends >= 5) return fail(FW_WHY_LINK);
    phase = PH_END;
  }
  void refused(FwBus& bus, uint8_t err) {
    nodeError = err;
    shortCmd(bus, WSL_CMD_FW_ABORT);   // so that it goes back to work rather than wait for us
    fail(FW_WHY_REFUSED);
  }
  void goBack(FwBus& bus, uint32_t now) {
    phase = PH_BACK;
    phaseAt = now;
    hz = NORMAL_HZ;
    bus.speed(NORMAL_HZ);
    waitUntil = now + 2000;
  }
  // Something had to be repeated. Often, or several times running: slow down.
  // At the slowest speed there is nothing left to try but patience, and that
  // runs out after eight seconds without a single piece getting through. (Long
  // enough for a node that restarted to be back and say so.)
  void trouble(FwBus& bus, uint32_t now) {
    errors++;
    streak++;
    errsHere++;
    if (speedIdx < N_SPEEDS - 1) {
      if (streak >= 4 || (errsHere >= 10 && errsHere * 8 > goodHere)) {
        speedIdx++;
        streak = errsHere = goodHere = 0;
        setSpeed(bus);
      }
    } else if (now - lastGood > 8000) {
      fail(FW_WHY_LINK);
    }
  }
};

}  // namespace wsl
