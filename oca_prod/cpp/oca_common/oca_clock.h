// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/18/2026
// Date Last Modified: 11/18/2026
// Copyright (c) 2001-2026 DataReel Software Development
// ----------------------------------------------------------- //
/*
This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version, with the additional terms in the
NOTICE file.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program. If not, see <https://www.gnu.org/licenses/>.

NOT FINANCIAL ADVICE: for data analysis only; see NOTICE.
*/
// SPDX-License-Identifier: GPL-3.0-or-later
// ----------------------------------------------------------- //
// oca_clock.h: the OCA 24/7 clock. Crypto never closes, so OCA keeps time the way open_crypto's Python does
// (oca_market/sessions.py, oca_cip/daytrade.py trading_day): every time is US Eastern (America/New_York), the
// OCA day is the US Eastern calendar day, every position is flattened at 23:55 ET (the flatten setting), a run
// after the flatten plans for the next day, and Saturday and Sunday are the weekend (half size).
//
// US Eastern is worked out here from the US daylight saving rule in force since 2007 (second Sunday of March
// 02:00 EST to first Sunday of November 02:00 EDT), so the result never depends on the node's TZ setting or
// tz database. Times in are Unix seconds (UTC).
// ----------------------------------------------------------- //
#ifndef __OCA_CLOCK_H__
#define __OCA_CLOCK_H__

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace oca {
namespace clock {

// Days since 1970-01-01 for a proleptic Gregorian date (H. Hinnant's days_from_civil)
inline int64_t days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

inline void civil_from_days(int64_t z, int &y, unsigned &m, unsigned &d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t yy = (int64_t)yoe + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = (int)(yy + (m <= 2));
}

inline int64_t floor_div(int64_t a, int64_t b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

// 0 = Monday ... 6 = Sunday (pandas dayofweek)
inline int weekday_of_days(int64_t days) { return (int)((days % 7 + 7 + 3) % 7); }

// The day of month of the n-th (1-based) Sunday of a month
inline unsigned nth_sunday(int y, unsigned m, int n) {
  int wd = weekday_of_days(days_from_civil(y, m, 1));   // weekday of the 1st
  unsigned first = (unsigned)(1 + (6 - wd + 7) % 7);
  return first + 7 * (unsigned)(n - 1);
}

// Is US daylight saving time in force at this UTC instant (rules since 2007)
inline bool us_eastern_dst(int64_t utc) {
  int y; unsigned m, d;
  civil_from_days(floor_div(utc, 86400), y, m, d);
  // starts 02:00 EST = 07:00 UTC, ends 02:00 EDT = 06:00 UTC
  int64_t start = days_from_civil(y, 3, nth_sunday(y, 3, 2)) * 86400 + 7 * 3600;
  int64_t end = days_from_civil(y, 11, nth_sunday(y, 11, 1)) * 86400 + 6 * 3600;
  return utc >= start && utc < end;
}

inline int et_offset_seconds(int64_t utc) { return us_eastern_dst(utc) ? -4 * 3600 : -5 * 3600; }

struct Local {
  int year = 1970;
  unsigned month = 1, day = 1;
  int hour = 0, minute = 0, second = 0;
  int weekday = 3;      // 0 = Monday ... 6 = Sunday
  int offset = 0;       // seconds from UTC (-14400 EDT, -18000 EST)
  int64_t days = 0;     // local days since 1970-01-01
  int minute_of_day() const { return hour * 60 + minute; }
  bool weekend() const { return weekday >= 5; }
  std::string date() const {   // YYYY-MM-DD
    char b[16];
    snprintf(b, sizeof(b), "%04d-%02u-%02u", year, month, day);
    return b;
  }
  std::string stamp() const {  // YYYY-MM-DDTHH:MM:SS-04:00 (oca_public clock.stamp)
    char b[40];
    int off = offset < 0 ? -offset : offset;
    snprintf(b, sizeof(b), "%04d-%02u-%02uT%02d:%02d:%02d%c%02d:%02d", year, month, day, hour, minute, second,
             offset < 0 ? '-' : '+', off / 3600, (off % 3600) / 60);
    return b;
  }
};

inline Local to_et(int64_t utc) {
  Local t;
  t.offset = et_offset_seconds(utc);
  int64_t local = utc + t.offset;
  t.days = floor_div(local, 86400);
  int64_t sod = local - t.days * 86400;
  civil_from_days(t.days, t.year, t.month, t.day);
  t.hour = (int)(sod / 3600);
  t.minute = (int)((sod % 3600) / 60);
  t.second = (int)(sod % 60);
  t.weekday = weekday_of_days(t.days);
  return t;
}

// The UTC instant of a US Eastern wall time (the first one when the hour repeats in November; a time in the
// skipped March hour is read with the standard offset)
inline int64_t et_to_utc(int y, unsigned m, unsigned d, int hh, int mm, int ss = 0) {
  int64_t wall = days_from_civil(y, m, d) * 86400 + hh * 3600 + mm * 60 + ss;
  int64_t as_edt = wall + 4 * 3600;
  if(us_eastern_dst(as_edt)) return as_edt;
  return wall + 5 * 3600;
}

// "23:55" -> 1435; -1 when it is not HH:MM
inline int parse_hhmm(const std::string &s) {
  int h = -1, m = -1;
  char extra = 0;
  if(sscanf(s.c_str(), "%d:%d%c", &h, &m, &extra) != 2) return -1;
  if(h < 0 || h > 23 || m < 0 || m > 59) return -1;
  return h * 60 + m;
}

const int DEFAULT_FLATTEN_MINUTE = 23 * 60 + 55;

// The trading day a plan is for: today until the flatten time, else tomorrow (oca_public clock.plan_day,
// open_crypto daytrade.py trading_day)
struct TradingDay {
  std::string day;      // YYYY-MM-DD
  std::string label;    // "today" or "tomorrow"
  bool weekend = false;
  int64_t days = 0;     // days since 1970-01-01 of that day
};

inline TradingDay plan_day(int64_t utc, int flatten_minute = DEFAULT_FLATTEN_MINUTE) {
  Local t = to_et(utc);
  TradingDay r;
  if(t.minute_of_day() < flatten_minute) {
    r.days = t.days;
    r.label = "today";
  } else {
    r.days = t.days + 1;
    r.label = "tomorrow";
  }
  int y; unsigned m, d;
  civil_from_days(r.days, y, m, d);
  char b[16];
  snprintf(b, sizeof(b), "%04d-%02u-%02u", y, m, d);
  r.day = b;
  r.weekend = weekday_of_days(r.days) >= 5;
  return r;
}

// The UTC instant of a day's flatten (days = local days since 1970-01-01; oca_public clock.flatten_at)
inline int64_t flatten_at(int64_t days, int flatten_minute = DEFAULT_FLATTEN_MINUTE) {
  int y; unsigned m, d;
  civil_from_days(days, y, m, d);
  return et_to_utc(y, m, d, flatten_minute / 60, flatten_minute % 60);
}

// The OCA day (US Eastern calendar day) of an instant, as local days since 1970-01-01 (oca_public clock.oca_day)
inline int64_t oca_day(int64_t utc) { return to_et(utc).days; }

inline std::string day_string(int64_t days) {
  int y; unsigned m, d;
  civil_from_days(days, y, m, d);
  char b[16];
  snprintf(b, sizeof(b), "%04d-%02u-%02u", y, m, d);
  return b;
}

// The UTC bounds [start, end) of an OCA day: 23, 24 or 25 hours (oca_public clock.day_bounds)
inline void day_bounds(int64_t days, int64_t &start, int64_t &end) {
  int y; unsigned m, d;
  civil_from_days(days, y, m, d);
  start = et_to_utc(y, m, d, 0, 0);
  civil_from_days(days + 1, y, m, d);
  end = et_to_utc(y, m, d, 0, 0);
}

// One stamp for an instant: YYYY-MM-DDTHH:MM:SS-05:00 in US Eastern
inline std::string stamp(int64_t utc) { return to_et(utc).stamp(); }

// 0 = Monday 00:00-00:59 ET ... 167 = Sunday 23:00-23:59 ET (sessions.py hour_of_week)
inline int hour_of_week(int64_t utc) {
  Local t = to_et(utc);
  return t.weekday * 24 + t.hour;
}

inline std::string how_label(int how) {
  static const char *names[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
  how = ((how % 168) + 168) % 168;
  char b[16];
  snprintf(b, sizeof(b), "%s %02d:00", names[how / 24], how % 24);
  return b;
}

// The global sessions (sessions.py SESSIONS / OVERLAP, US Eastern minutes; a start after the end wraps midnight)
struct Session {
  const char *name;
  int start, end;
};
inline const std::vector<Session> &sessions() {
  static const std::vector<Session> s = {
      {"Asia", 20 * 60, 4 * 60}, {"Europe", 3 * 60, 11 * 60 + 30}, {"US", 9 * 60 + 30, 16 * 60},
      {"US evening", 16 * 60, 20 * 60}};
  return s;
}
inline const Session &overlap_session() {
  static const Session o = {"EU/US overlap", 9 * 60 + 30, 11 * 60 + 30};
  return o;
}
inline bool inside(int minute, int start, int end) {
  return start <= end ? (start <= minute && minute < end) : (minute >= start || minute < end);
}

// Every session open at utc, e.g. {"Europe", "US", "EU/US overlap"} (sessions.py sessions_at)
inline std::vector<std::string> sessions_at(int64_t utc) {
  Local t = to_et(utc);
  int minute = t.minute_of_day();
  std::vector<std::string> out;
  for(const auto &s : sessions())
    if(inside(minute, s.start, s.end)) out.push_back(s.name);
  if(inside(minute, overlap_session().start, overlap_session().end)) out.push_back(overlap_session().name);
  if(t.weekend()) out.push_back("Weekend");
  return out;
}

// One label: Weekend, then the overlap, US, Europe, Asia, US evening, else Off-peak (sessions.py primary_session)
inline std::string primary_session(int64_t utc) {
  std::vector<std::string> names = sessions_at(utc);
  for(const char *want : {"Weekend", "EU/US overlap", "US", "Europe", "Asia", "US evening"})
    for(const auto &n : names)
      if(n == want) return n;
  return "Off-peak";
}

}  // namespace clock
}  // namespace oca

#endif  // __OCA_CLOCK_H__
