// WiFi Source Locator - the rows of the SD card log, as CSV text.
// Plain C++ so it is tested on a PC.
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace wsl {

constexpr int LOG_ANTENNAS = 8;

// One sample of a hunt. Anything not known at that moment is left out of the
// row (an empty field), never written as a made-up number.
struct LogRow {
  uint32_t ms = 0;               // since the Tab5 was switched on

  bool timeValid = false, dateValid = false;   // UTC from the GPS receiver
  uint16_t year = 0;
  uint8_t month = 0, day = 0, hour = 0, minute = 0, second = 0;

  bool fix = false;              // GPS position
  double lat = 0, lon = 0;
  uint8_t quality = 0, sats = 0;
  float hdop = 99;
  bool courseValid = false;      // direction of travel, degrees true
  float course = 0;

  bool live = false;             // the target is being heard
  float rssi = 0;                // strongest antenna, dBm
  bool bearingValid = false;     // as shown on the Hunt screen (smoothed)
  float bearing = 0, conf = 0;   // degrees clockwise from the Tab5's top edge, 0..1
  bool rawValid = false;         // the estimate from this instant's levels alone
  float rawBearing = 0, rawConf = 0;
  bool antValid[LOG_ANTENNAS] = {false};
  float ant[LOG_ANTENNAS] = {0}; // calibrated level per antenna, dBm

  bool posValid = false;         // where we are on the map, metres
  float posX = 0, posY = 0;
  bool estValid = false;         // where the map puts the source, metres
  float estX = 0, estY = 0;
  bool estGeo = false;           // ...and as latitude / longitude (GPS maps)
  double estLat = 0, estLon = 0;
  int readings = 0;              // map readings so far
};

inline const char* logHeader() {
  return "ms,utc,lat,lon,fix,sats,hdop,course,rssi,bearing,conf,raw_bearing,raw_conf,"
         "a0,a1,a2,a3,a4,a5,a6,a7,pos_x,pos_y,est_x,est_y,est_lat,est_lon,readings\n";
}

namespace detail {
struct LogBuf {
  char* out;
  size_t n, o = 0;
  bool fits = true;
  void put(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
    if (!fits) return;
    va_list ap;
    va_start(ap, fmt);
    const int w = vsnprintf(out + o, n - o, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= n - o) fits = false;
    else o += (size_t)w;
  }
};
}  // namespace detail

// Writes one row, newline included. Returns its length, or 0 if it did not fit.
inline int logLine(char* out, size_t n, const LogRow& r) {
  if (n < 2) return 0;
  detail::LogBuf b{out, n};

  b.put("%lu,", (unsigned long)r.ms);
  if (r.timeValid && r.dateValid)
    b.put("%04u-%02u-%02uT%02u:%02u:%02uZ", r.year, r.month, r.day, r.hour, r.minute, r.second);
  else if (r.timeValid)
    b.put("%02u:%02u:%02u", r.hour, r.minute, r.second);
  b.put(",");
  if (r.fix) b.put("%.7f,%.7f,%u,%u,%.1f,", r.lat, r.lon, r.quality, r.sats, (double)r.hdop);
  else b.put(",,,,,");
  if (r.courseValid) b.put("%.1f", (double)r.course);
  b.put(",");
  if (r.live) b.put("%.1f", (double)r.rssi);
  b.put(",");
  if (r.bearingValid) b.put("%.1f,%.2f,", (double)r.bearing, (double)r.conf);
  else b.put(",,");
  if (r.rawValid) b.put("%.1f,%.2f,", (double)r.rawBearing, (double)r.rawConf);
  else b.put(",,");
  for (int i = 0; i < LOG_ANTENNAS; i++) {
    if (r.antValid[i]) b.put("%.1f", (double)r.ant[i]);
    b.put(",");
  }
  if (r.posValid) b.put("%.2f,%.2f,", (double)r.posX, (double)r.posY);
  else b.put(",,");
  if (r.estValid) b.put("%.2f,%.2f,", (double)r.estX, (double)r.estY);
  else b.put(",,");
  if (r.estValid && r.estGeo) b.put("%.7f,%.7f,", r.estLat, r.estLon);
  else b.put(",,");
  b.put("%d\n", r.readings);
  return b.fits ? (int)b.o : 0;
}

}  // namespace wsl
