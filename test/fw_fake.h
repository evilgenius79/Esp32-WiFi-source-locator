// Stand-ins for a firmware file, the node bus and the nodes on it, so that
// sending new firmware to a node (wsl_fw.h) can be tried out on a PC: by the
// unit tests, and by the Tab5 preview in tab5/sim.
#pragma once
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

#include "wsl_fw.h"

namespace fake {

inline void put32(std::vector<uint8_t>& f, uint32_t v) {
  for (int i = 0; i < 4; i++) f.push_back((uint8_t)(v >> (8 * i)));
}

// A node firmware file laid out the way the build tools lay one out: header,
// segments, checksum, SHA-256, and our tag somewhere in the first segment.
inline std::vector<uint8_t> makeImage(uint8_t chip, uint16_t version, uint32_t bytes, uint32_t seed,
                                      uint8_t role = wsl::FW_ROLE_WIRED, bool tagged = true) {
  std::mt19937 r(seed);
  std::vector<uint8_t> f(24, 0);
  f[0] = 0xE9;
  f[1] = 3;   // segments
  const unsigned chipId = chip == WSL_CHIP_C3 ? 5 : chip == WSL_CHIP_S3 ? 9 : chip == WSL_CHIP_C6 ? 13 : 18;
  f[12] = (uint8_t)chipId;
  f[13] = (uint8_t)(chipId >> 8);
  f[23] = 1;  // a SHA-256 follows
  const uint32_t lens[3] = {1024, bytes / 3, bytes - bytes / 3};
  uint8_t sum = 0xEF;
  for (int s = 0; s < 3; s++) {
    put32(f, 0x3C000000u + 0x100000u * s);
    put32(f, lens[s]);
    const size_t at = f.size();
    for (uint32_t i = 0; i < lens[s]; i++) f.push_back((uint8_t)r());
    if (s == 0) {
      const uint8_t desc[4] = {0x32, 0x54, 0xCD, 0xAB};   // "application description"
      memcpy(&f[at], desc, 4);
      // Make sure the only tag in the file is the one put there on purpose.
      for (size_t i = at + 4; i < f.size(); i++)
        if (f[i] == 'W') f[i] = 'w';
      if (tagged) {
        const wsl::FwTag t = wsl::fwMakeTag(version, chip, role);
        memcpy(&f[at + 600], &t, sizeof(t));
      }
    } else {
      for (size_t i = at; i < f.size(); i++)
        if (f[i] == 'W') f[i] = 'w';
    }
    for (size_t i = at; i < f.size(); i++) sum ^= f[i];
  }
  while ((f.size() + 1) % 16) f.push_back(0);
  f.push_back(sum);
  wsl::Sha256 sha;
  sha.add(f.data(), f.size());
  uint8_t h[32];
  sha.finish(h);
  f.insert(f.end(), h, h + 32);
  return f;
}

// The same program inside a complete flash image, as flashed at address 0.
inline std::vector<uint8_t> makeFlashImage(const std::vector<uint8_t>& app) {
  std::vector<uint8_t> f(0x10000, 0xFF);
  f[0] = 0xE9;   // a bootloader also starts like this
  f.insert(f.end(), app.begin(), app.end());
  return f;
}

// One node: two firmware slots, the receiver from wsl_fw.h, and the behaviour
// of the real firmware around it (off the bus while it makes room, a restart,
// new firmware on trial, falling back to the old one).
struct Node : wsl::FwTarget {
  // What it is.
  uint8_t chip = WSL_CHIP_C3;
  uint32_t room = 0x140000;
  bool canUpdate = true;            // false: firmware from before updates over the wire
  std::vector<uint8_t> slotImage[2];
  int running = 0, bootSlot = 0;
  // How it behaves.
  uint32_t eraseMs = 2500, bootMs = 1200, checkMs = 400, keepMs = 80;
  bool nextFirmwareDead = false;    // what arrives next cannot use the bus
  bool nextFirmwareMute = false;    // what arrives next hears the bus, but its answers get lost
  bool flashBroken = false;         // writes fail
  // Where it is at.
  std::unique_ptr<wsl::FwReceiver> rx;
  uint32_t now = 0, upAt = 0, bootAt = 0;
  bool up = true, fast = false, trial = false, pendingTrial = false, dead = false, mute = false, wantRestart = false;
  bool keepAsked = false;
  // The real node's main loop stands still while it erases, and its receiver
  // only counts quiet time from when that is over. Here time goes on, so the
  // receiver is given a clock that leaves the erasing out.
  bool erasing = false;
  uint32_t skew = 0;
  uint32_t local() const { return now - skew; }
  std::vector<uint8_t> incoming;
  uint32_t incomingSize = 0;
  int restarts = 0, begins = 0;
  uint16_t version = 0;
  uint8_t hash[4] = {0};

  Node(uint8_t chip_, const std::vector<uint8_t>& firmware) : chip(chip_) {
    slotImage[0] = firmware;
    boot();
    up = true;
  }

  void boot() {
    running = bootSlot;
    rx.reset(new wsl::FwReceiver);
    rx->chip = chip;
    rx->room = room;
    fast = false;
    up = false;
    upAt = now + bootMs;
    bootAt = now;
    erasing = false;
    trial = pendingTrial;
    pendingTrial = false;
    dead = trial && nextFirmwareDead;
    if (dead) nextFirmwareDead = false;
    mute = trial && nextFirmwareMute;
    if (mute) nextFirmwareMute = false;
    keepAsked = false;
    wsl::FwFileInfo info;
    wsl::fwScanImage(slotImage[running].data(), slotImage[running].size(), info);
    version = info.version;
    memcpy(hash, info.hash, 4);
  }

  // One turn of its main loop.
  void tick(uint32_t t) {
    now = t;
    if (wantRestart) {
      wantRestart = false;
      restarts++;
      boot();
      return;
    }
    if (!up && (int32_t)(now - upAt) >= 0) {
      up = true;
      if (erasing) {
        erasing = false;
        skew += eraseMs;
      }
    }
    if (trial && now - bootAt > 40000) {   // nobody told it to stay: back to the other slot
      bootSlot = 1 - running;
      wantRestart = true;
      return;
    }
    if (keepAsked) {   // told to stay: off the bus for a moment while it notes that down
      keepAsked = false;
      trial = false;
      up = false;
      upAt = now + keepMs;
    }
    if (!dead && !erasing) rx->work(*this);
  }

  bool reachable(uint32_t hz) const { return up && !dead && (fast || hz <= 100000); }

  // A write from the Tab5 (what onI2cReceive does on the real node).
  void frame(const uint8_t* in, size_t len) {
    if (len < 2 || len > WSL_FW_FRAME_MAX || !canUpdate) return;
    if (in[0] == WSL_CMD_FW_DATA) return rx->data(in, (int)len, local());
    if (len > 16 || wsl_crc8(in, len - 1) != in[len - 1]) return;
    if (in[0] == WSL_CMD_FW_BEGIN && len == 2 + sizeof(WslFwBegin)) {
      WslFwBegin b;
      memcpy(&b, in + 1, sizeof(b));
      rx->begin(b, local());
    } else if (in[0] == WSL_CMD_FW_END && len == 2) {
      rx->end(local());
    } else if (in[0] == WSL_CMD_FW_ABORT && len == 2) {
      rx->abort(local());
    } else if (in[0] == WSL_CMD_FW_KEEP && len == 2) {
      keepAsked = trial;
    }
  }

  // WSL_CMD_FW_STATUS and the reply being fetched.
  bool fwStatus(WslFwResp& r) {
    if (!canUpdate || mute) return false;
    memset(&r, 0, sizeof(r));
    r.magic = WSL_MAGIC;
    r.cmd = WSL_CMD_FW_STATUS;
    r.version = version;
    r.slot = (uint8_t)running;
    r.flags = WSL_FWF_HASH | (trial ? WSL_FWF_TRIAL : 0);
    memcpy(r.hash, hash, 4);
    rx->status(r, local());
    wsl_seal(r);
    return true;   // (being asked is not being told to stay: that takes WSL_CMD_FW_KEEP)
  }

  // --- wsl::FwTarget
  uint32_t ms() override { return local(); }
  bool begin(uint32_t size) override {
    begins++;
    incoming.clear();
    incomingSize = size;
    up = false;                // off the bus while it erases
    upAt = now + eraseMs;
    erasing = true;
    fast = true;
    return size <= room;
  }
  bool write(const uint8_t* d, size_t n) override {
    if (flashBroken) return false;
    incoming.insert(incoming.end(), d, d + n);
    return true;
  }
  uint8_t finish() override {
    up = false;                // off the bus while it checks; it comes back only to say no
    upAt = now + checkMs;
    wsl::FwFileInfo info;
    wsl::fwScanImage(incoming.data(), incoming.size(), info);
    // The real node checks the SHA-256 and the chip; it knows nothing of tags.
    if (incoming.size() != incomingSize || info.why == wsl::FW_FILE_NOT_FIRMWARE ||
        info.why == wsl::FW_FILE_DAMAGED || info.chip != chip)
      return WSL_FW_ERR_IMAGE;
    slotImage[1 - running] = incoming;
    bootSlot = 1 - running;
    pendingTrial = true;
    return WSL_FW_OK;
  }
  void restart() override { wantRestart = true; }   // at the next tick: the receiver is still in use here
};

// The wires. Faults to order: a top speed above which nothing gets through,
// and frames lost or damaged at random.
struct Bus : wsl::FwBus {
  Node* nodes[WSL_MAX_WIRED] = {};
  uint32_t hz = 100000;
  uint32_t maxHz = 400000;
  double loss = 0;
  std::mt19937 rng{7};
  uint32_t sends = 0, asks = 0;
  double wireMs = 0;   // time the bus was busy, roughly

  bool chance(double p) { return p > 0 && std::uniform_real_distribution<double>(0, 1)(rng) < p; }
  bool garbled() { return hz > maxHz || chance(loss); }

  bool send(uint8_t node, const uint8_t* f, size_t n) override {
    sends++;
    wireMs += (n + 1) * 9 * 1000.0 / hz;
    Node* x = node < WSL_MAX_WIRED ? nodes[node] : nullptr;
    if (!x || !x->reachable(hz)) return false;
    if (garbled()) {   // it arrives, with a bit wrong
      std::vector<uint8_t> g(f, f + n);
      g[rng() % n] ^= 0x20;
      x->frame(g.data(), n);
    } else {
      x->frame(f, n);
    }
    return true;
  }
  bool status(uint8_t node, WslFwResp& r) override {
    asks++;
    wireMs += (3 + sizeof(WslFwResp) + 1) * 9 * 1000.0 / hz;
    Node* x = node < WSL_MAX_WIRED ? nodes[node] : nullptr;
    if (!x || !x->reachable(hz)) return false;
    if (garbled()) return false;
    return x->fwStatus(r) && wsl_check(r, WSL_CMD_FW_STATUS);
  }
  void speed(uint32_t h) override { hz = h; }

  void tick(uint32_t now) {
    for (Node* x : nodes)
      if (x) x->tick(now);
  }
};

}  // namespace fake
