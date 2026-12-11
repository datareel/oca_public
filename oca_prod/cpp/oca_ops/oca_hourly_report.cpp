// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/23/2026
// Date Last Modified: 11/23/2026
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
// oca_hourly_report: the hourly OCA report (owner 11/23: "hourly alerts on CIP trades and P/L and hourly validation
// and confidence score alerts, the pushover alert is a concise summary and the email has a detailed report").
// Reads the CIP trader (virtual) status and reports, today's ledger, and today's validation so far with the
// confidence model it gives (automate/oca_run.sh hourly_report makes those in a scratch root first, so the live
// validation files and the confidence the trader reads are never touched during the day).
//
//   oca_hourly_report --status FILE --validation DIR [--send] [--now UNIX]
//     FILE: `oca_trader status --mode virtual` output; DIR: the scratch root's screeners/cip/validation
//     without --send: print the push line and the email; with it: automate/oca_alert.sh --no-sms (the first body line
//     is the push, normal priority). OCA_ALERT_CMD names another sender (tests). Exit 0, 1 send failed, 64 usage.
// ----------------------------------------------------------- //
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_common/oca_args.h"
#include "../oca_common/oca_clock.h"
#include "../oca_common/oca_main_guard.h"
#include "nlohmann/json.hpp"
#include "oca_env.h"

namespace fs = std::filesystem;
using json = nlohmann::json;
using Row = std::map<std::string, std::string>;

static std::string read_text(const std::string &p) { std::ifstream in(p); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }
static json read_json(const std::string &p) { try { return json::parse(read_text(p)); } catch(...) { return json(); } }

static std::vector<std::string> split_csv(const std::string &l) {
  std::vector<std::string> out; std::string cur; bool q = false;
  for(size_t i = 0; i < l.size(); i++) {
    char c = l[i];
    if(q) { if(c == '"') { if(i + 1 < l.size() && l[i + 1] == '"') { cur += '"'; i++; } else q = false; } else cur += c; }
    else if(c == '"') q = true; else if(c == ',') { out.push_back(cur); cur.clear(); } else if(c != '\r') cur += c;
  }
  out.push_back(cur);
  return out;
}
static std::vector<Row> read_csv(const std::string &p) {
  std::ifstream in(p);
  std::string l;
  std::vector<Row> rows;
  if(!std::getline(in, l)) return rows;
  auto h = split_csv(l);
  while(std::getline(in, l)) {
    if(l.empty()) continue;
    auto v = split_csv(l);
    Row r;
    for(size_t i = 0; i < h.size(); i++) r[h[i]] = i < v.size() ? v[i] : "";
    rows.push_back(r);
  }
  return rows;
}
static double num(const std::string &s, double d = 0) { try { size_t n; double v = std::stod(s, &n); return n ? v : d; } catch(...) { return d; } }
static double jnum(const json &j, const char *k, double d = 0) { return j.is_object() && j.contains(k) && j[k].is_number() ? j[k].get<double>() : d; }
static std::string money(double v) { char b[40]; snprintf(b, sizeof(b), "%s$%.2f", v < 0 ? "-" : (v > 0 ? "+" : ""), std::fabs(v)); return b; }
static std::string plain(double v) { char b[40]; snprintf(b, sizeof(b), "%.2f", v); return b; }
static std::string pct(double v) { char b[40]; snprintf(b, sizeof(b), "%+.1f%%", v * 100); return b; }
static std::string pad(std::string s, size_t n) { if(s.size() > n) s = s.substr(0, n); return s + std::string(n - s.size(), ' '); }

static int send(const std::string &repo, const std::string &subject, const std::string &body) {
  std::string cmd = getenv("OCA_ALERT_CMD") ? getenv("OCA_ALERT_CMD") : repo + "/automate/oca_alert.sh";
  int fds[2];
  if(pipe(fds) != 0) return 1;
  pid_t p = fork();
  if(p < 0) { close(fds[0]); close(fds[1]); return 1; }
  if(p == 0) {
    dup2(fds[0], 0);
    for(int fd = 3; fd < 1024; fd++) close(fd);
    setenv("OCA_ALERT_PUSH_PRIORITY", "0", 1);          // a report, not an alarm: normal priority, quiet hours kept
    execl("/usr/bin/timeout", "timeout", "400", cmd.c_str(), "--no-sms", subject.c_str(), (char *)nullptr);
    _exit(127);
  }
  close(fds[0]);
  if(write(fds[1], body.data(), body.size()) < 0) {}
  close(fds[1]);
  int st = 0;
  waitpid(p, &st, 0);
  return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

int main(int argc, char **argv) {
  std::string status_path, vdir;
  bool do_send = false;
  long long now = (long long)time(nullptr);
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if(a == "--status" && i + 1 < argc) status_path = argv[++i];
    else if(a == "--validation" && i + 1 < argc) vdir = argv[++i];
    else if(a == "--send") do_send = true;
    else if(a == "--now" && i + 1 < argc) now = (long long)oca::args::to_num(argv[++i], a);
    else { std::cerr << "usage: oca_hourly_report --status FILE --validation DIR [--send] [--now UNIX]\n"; return 64; }
  }
  if(status_path.empty() || vdir.empty()) { std::cerr << "usage: oca_hourly_report --status FILE --validation DIR [--send] [--now UNIX]\n"; return 64; }
  oca::Env env = oca::load_env();
  std::string screeners = env.get("OCAscreeners", env.data + "/screeners"), trading = env.get("OCAtrading", env.data + "/trading");
  std::string repo = env.home.empty() ? fs::canonical("/proc/self/exe").parent_path().parent_path().parent_path().string() : env.home;
  oca::clock::Local et = oca::clock::to_et(now);
  std::string today = et.date();
  char hhmm[8]; snprintf(hhmm, sizeof(hhmm), "%02d:%02d", et.hour, et.minute);

  // ---- the CIP trader (virtual) ----
  json st = read_json(status_path);
  if(!st.is_object()) st = json::object();              // no status (the trader lock was busy): zeros, said below
  double day_pnl = jnum(st, "day_pnl"), fees = jnum(st, "fees"), cash = jnum(st, "cash"), start_cash = jnum(st, "start_cash");
  json summary = read_json(screeners + "/cip/trader/cip_trader.json");
  auto trades = read_csv(screeners + "/cip/trader/cip_trader_trades.csv");
  auto days = read_csv(screeners + "/cip/trader/cip_trader_days.csv");
  std::vector<Row> today_trades;
  for(auto &t : trades) if(t["Day"] == today) today_trades.push_back(t);
  int open_n = 0, closed_n = 0, wins_today = 0;
  for(auto &t : today_trades) { if(t["Result"] == "Open") open_n++; else { closed_n++; if(t["Result"] == "Win") wins_today++; } }
  // today's ledger: orders placed, fills, refusals by reason
  int placed = 0, fills = 0;
  std::map<std::string, int> refused;
  {
    std::ifstream in(trading + "/coinbase/virtual/" + today + ".jsonl");
    std::string l;
    while(std::getline(in, l)) {
      json e;
      try { e = json::parse(l); } catch(...) { continue; }
      if(!e.is_object()) continue;
      std::string ev = e.value("event", "");
      if(ev == "placed") placed++;
      else if(ev == "status" && e.value("status", "") == "FILLED") fills++;
      else if(ev == "refused") {
        std::string r = e.value("reason", "");
        // the numbers vary run to run: each number becomes N, so the same reason groups
        std::string key;
        for(size_t i = 0; i < r.size(); i++) {
          if(isdigit((unsigned char)r[i])) { key += 'N'; while(i + 1 < r.size() && (isdigit((unsigned char)r[i + 1]) || r[i + 1] == '.' || r[i + 1] == ',')) i++; }
          else key += r[i];
        }
        if(key.size() > 90) key = key.substr(0, 90) + "...";
        refused[key]++;
      }
    }
  }

  // ---- today's validation so far and the confidence model ----
  auto val = read_csv(vdir + "/cip_validation_" + today + ".csv");
  int vtaken = 0, vwins = 0; double vnet = 0;
  for(auto &v : val) {
    bool entered = v["Entered"] == "True";
    if(entered) { vtaken++; vnet += num(v["Net_Dollars"]); if(num(v["Net_Dollars"]) > 0) vwins++; }
  }
  json conf = read_json(vdir + "/cip_confidence.json");
  json cs = conf.is_object() && conf.contains("confidence") ? conf["confidence"] : json::object();
  json ov = conf.is_object() && conf.contains("overall") ? conf["overall"] : json::object();
  double score = jnum(cs, "score");
  std::string label = cs.is_object() ? cs.value("label", "") : "";

  // ---- the push: one line ----
  char b[512];
  snprintf(b, sizeof(b), "CIP %s P/L %s (fees %s), %d open %d closed, total %s | validation %d of %zu taken, %s | confidence %.0f %s",
           today.substr(5).c_str(), money(day_pnl).c_str(), plain(fees).c_str(), open_n, closed_n, money(jnum(summary, "net")).c_str(),
           vtaken, val.size(), money(vnet).c_str(), score, label.c_str());
  std::string push = b;

  // ---- the email ----
  std::ostringstream m;
  m << push << "\n\n";
  m << "OCA hourly report, " << today << " " << hhmm << " ET\n\n";
  m << "== CIP trader (virtual) ==\n";
  if(st.empty()) m << "(the trader's status was not readable this hour: P/L and cash below are 0)\n";
  m << "Today's P/L " << money(day_pnl) << " after fees " << plain(fees) << "; orders placed " << placed << ", fills " << fills
    << "; cash free " << plain(cash) << " of " << plain(start_cash) << "; kill switch " << st.value("kill", "?") << "\n";
  if(st.is_object() && st.contains("held") && st["held"].is_object() && !st["held"].empty()) {
    m << "Held:";
    for(auto it = st["held"].begin(); it != st["held"].end(); ++it)
      if(it->is_array() && it->size() >= 2) m << " " << it.key() << " " << (*it)[0].get<double>() << " @ " << (*it)[1].get<double>();
    m << "\n";
  } else m << "Held: nothing\n";
  m << "\nToday's trades:\n";
  if(today_trades.empty()) m << "  none\n";
  else {
    m << "  " << pad("Coin", 14) << pad("Result", 8) << pad("Net", 11) << pad("Net %", 8) << pad("Cost", 10) << pad("Entry/exit", 20) << "Exits\n";
    for(auto &t : today_trades)
      m << "  " << pad(t["Product"], 14) << pad(t["Result"], 8) << pad(money(num(t["Net"])), 11) << pad(pct(num(t["Net_Pct"])), 8)
        << pad(plain(num(t["Cost"])), 10) << pad(t["Entry"] + "/" + t["Exit_Mode"], 20) << t["Exits"] << "\n";
  }
  if(!refused.empty()) {
    std::vector<std::pair<int, std::string>> r;
    for(auto &kv : refused) r.push_back({kv.second, kv.first});
    std::sort(r.rbegin(), r.rend());
    m << "\nEntries refused today (top reasons):\n";
    for(size_t i = 0; i < r.size() && i < 5; i++) m << "  " << r[i].first << "x  " << r[i].second << "\n";
  }
  m << "\nSince the start: " << (int)jnum(summary, "trades") << " trades, " << (int)jnum(summary, "wins") << " wins of "
    << (int)jnum(summary, "closed") << " closed, net " << money(jnum(summary, "net")) << ", fees " << plain(jnum(summary, "fees")) << "\n";
  if(!days.empty()) {
    m << "Last days:  Day         Trades Wins  Net        Cumulative\n";
    for(size_t i = days.size() > 7 ? days.size() - 7 : 0; i < days.size(); i++)
      m << "            " << pad(days[i]["Day"], 12) << pad(days[i]["Trades"], 7) << pad(days[i]["Wins"], 6) << pad(money(num(days[i]["Net"])), 11)
        << money(num(days[i]["Cumulative"])) << "\n";
  }
  m << "\n== Validation of today's CIP list so far (" << today << ", as the trader would trade it) ==\n";
  if(val.empty()) m << "  no list validated yet today\n";
  else {
    m << vtaken << " of " << val.size() << " picks entered, " << vwins << " winning, net " << money(vnet) << " on $1000 each\n";
    m << "  " << pad("#", 4) << pad("Coin", 14) << pad("Score", 7) << pad("Risk", 10) << pad("Outcome", 14) << pad("Net", 11) << "Why\n";
    for(auto &v : val)
      m << "  " << pad(v["DT_Rank"], 4) << pad(v["Product"], 14) << pad(v["Day_Trade_Score"], 7) << pad(v["Collapse_Risk"], 10) << pad(v["Outcome"], 14)
        << pad(money(num(v["Net_Dollars"])), 11) << v["Exit_Reason"] << "\n";
  }
  m << "\n== Confidence ==\n";
  if(!cs.is_object() || cs.empty()) m << "  no confidence model yet\n";
  else {
    snprintf(b, sizeof(b), "Score %.0f: %s. %s\n", score, label.c_str(), cs.value("basis", "").c_str());
    m << b;
    snprintf(b, sizeof(b), "Overall: %d picks, %d taken, %d wins, net %s, expectancy %s\n", (int)jnum(ov, "picks"), (int)jnum(ov, "taken"),
             (int)jnum(ov, "wins"), money(jnum(ov, "net_dollars")).c_str(),
             ov.is_object() && ov.contains("expectancy") && ov["expectancy"].is_number() ? pct(ov["expectancy"].get<double>()).c_str() : "-");
    m << b;
    if(conf.contains("calibration") && conf["calibration"].is_array()) {
      m << "  " << pad("Score band", 12) << pad("Picks", 7) << pad("Taken", 7) << pad("Wins", 6) << "Net\n";
      for(auto &c : conf["calibration"])
        if(c.is_object()) m << "  " << pad(c.value("band", ""), 12) << pad(std::to_string((int)jnum(c, "picks")), 7) << pad(std::to_string((int)jnum(c, "taken")), 7)
          << pad(std::to_string((int)jnum(c, "wins")), 6) << money(jnum(c, "net_dollars")) << "\n";
    }
  }
  m << "\nThe nightly validation (00:40 ET) replaces today's numbers with the full day's.\n";
  std::string subject = "OCA hourly " + today + " " + hhmm + " ET: CIP P/L " + money(day_pnl);
  if(!do_send) { std::cout << "Subject: " << subject << "\n\n" << m.str(); return 0; }
  int rc = send(repo, subject, m.str());
  std::cout << "sent: " << subject << " (rc " << rc << ")\n";
  return rc == 0 ? 0 : 1;
}
