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
// feeds.h: the database feeds from production's own files (oca_public python/oca_db jsonl.py and feeds/cip.py,
// feeds/learn.py twins, the same JSONL lines): $OCA_DATA/var/oca_db/<database>/<ET day>.jsonl, one object per line in
// the spec's key order, an event id already in the day's file skipped. oca_db --import-feed builds the day from it.
//
//   cip    a CIP run's files (screeners/cip/reports): CipDay > CipRun > ScanRow / ListPick > BlockLevel
//   learn  a day's trader ledger: TradeDay > TradeBook > Trade > Fill / Lesson
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCADB_FEEDS_H__
#define __OCADB_FEEDS_H__

#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "ledger.h"
#include "oca_clock.h"
#include "py_fmt.h"
#include "pyobj.h"
#include "spec_classes.h"
#include "trader.h"

namespace ocadb {
namespace feeds {

namespace fs = std::filesystem;
using oca::py::Obj;

inline const SchemaDef &schema(const std::string &name) {
  for(auto &s : spec_classes()) if(name == s.name) return s;
  throw std::runtime_error("no class " + name + " in the spec");
}

// jsonl.clean: a value in its member type's JSON form
inline Obj clean(const Obj *v, char t) {
  bool missing = !v || v->is_none() || v->is_nan();
  switch(t) {
    case 'f':
      if(missing || (v->kind == Obj::STR && v->s.empty())) return Obj::number(NAN);
      if(v->kind == Obj::BOOL) return Obj::number(v->b ? 1.0 : 0.0);
      return Obj::number(v->num());
    case 'i':
      if(missing) return Obj::integer(-1);
      if(v->kind == Obj::FLOAT) return Obj::integer((long long)v->f);
      if(v->kind == Obj::BOOL) return Obj::integer(v->b);
      if(v->kind == Obj::STR) return Obj::integer(std::stoll(v->s));
      return Obj::integer(v->i);
    case 'b':
      if(missing || (v->kind == Obj::STR && v->s.empty())) return Obj::none();
      if(v->kind == Obj::STR) {
        std::string s = v->s;
        while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
        while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
        for(auto &c : s) c = (char)tolower((unsigned char)c);
        return Obj::boolean(s == "true" || s == "1" || s == "yes");
      }
      return Obj::boolean(v->truthy());
    case 's': case 'r':
      if(missing) return Obj::str("");
      return Obj::str(v->pystr());
    case 'l': {
      Obj o = Obj::new_list();
      if(v && v->kind == Obj::LIST) for(auto &x : v->list) o.push(Obj::str(x.pystr()));
      return o;
    }
    case 'n': {
      Obj o = Obj::new_list();
      if(v && v->kind == Obj::LIST) for(auto &x : v->list) o.push(Obj::number(x.is_none() ? NAN : x.num()));
      return o;
    }
  }
  return Obj::none();
}

inline std::string node_name() {
  const char *e = getenv("OCA_NODE");
  if(e && *e) return e;
  char h[256] = {0};
  gethostname(h, sizeof(h) - 1);
  std::string s = h;
  s = s.substr(0, s.find('.'));
  return s.empty() ? "node" : s;
}

// jsonl.make: one object row in key order (unknown members refused)
inline Obj make(const std::string &cls, const std::string &event_id, const std::string &parent, int64_t when_s, const std::string &src,
                const std::vector<std::pair<std::string, Obj>> &members, const std::string &narrative) {
  const SchemaDef &s = schema(cls);
  for(auto &m : members) {
    bool ok = false;
    for(auto &f : s.fields) if(m.first == f.name) ok = true;
    if(!ok) throw std::runtime_error(cls + ": not members: " + m.first);
  }
  Obj row = Obj::new_dict();
  row.set("class", Obj::str(cls)); row.set("event_id", Obj::str(event_id));
  if(!parent.empty()) row.set("parent", Obj::str(parent));
  row.set("time_us", Obj::integer(when_s * 1000000)); row.set("node", Obj::str(node_name()));
  row.set("src", Obj::str(src)); row.set("src_off", Obj::integer(-1));
  for(auto &f : s.fields)
    for(auto &m : members) if(m.first == f.name) { row.set(f.name, clean(&m.second, f.type)); break; }
  row.set("narrative", Obj::str(narrative));
  return row;
}

inline std::string member_name(const std::string &c) {
  if(c == "Product") return "product_id";
  std::string o = c;
  for(auto &ch : o) ch = (char)tolower((unsigned char)ch);
  return o;
}

inline std::vector<std::pair<std::string, Obj>> members_of(const Obj &row) {
  std::vector<std::pair<std::string, Obj>> out;
  for(auto &kv : row.dict) out.push_back({member_name(kv.first), kv.second});
  return out;
}

// %s of a value, as Python prints it
inline std::string S(const Obj *v) { return v ? v->pystr() : "None"; }

// jsonl.append: the rows not yet in the day's file (by event id); returns how many were written
inline size_t append(const std::string &var_dir, const std::string &database, const std::string &day, const std::vector<Obj> &rows,
                     std::string &path) {
  path = var_dir + "/oca_db/" + database + "/" + day + ".jsonl";
  std::set<std::string> seen;
  {
    std::ifstream in(path);
    std::string line;
    while(std::getline(in, line)) {
      if(line.find_first_not_of(" \t\r") == std::string::npos) continue;
      Obj r = oca::py::loads(line);
      if(r.get("event_id")) seen.insert(r.get("event_id")->text());
    }
  }
  fs::create_directories(fs::path(path).parent_path());
  std::ofstream f(path, std::ios::app | std::ios::binary);
  size_t n = 0;
  for(auto &r : rows) {
    std::string id = r.get("event_id")->text();
    if(seen.insert(id).second) { f << r.dumps() << "\n"; n++; }
  }
  return n;
}

inline int64_t et_stamp_utc(const std::string &stamp) {     // YYYYMMDD_HHMMSS ET -> UTC seconds
  int y, mo, d, h, mi, s;
  sscanf(stamp.c_str(), "%4d%2d%2d_%2d%2d%2d", &y, &mo, &d, &h, &mi, &s);
  return oca::clock::et_to_utc(y, (unsigned)mo, (unsigned)d, h, mi, s);
}

// ---- the CIP run feed ----
inline std::string run_objects(const std::string &reports, const std::string &stamp, const std::string &core, std::vector<Obj> &out) {
  Obj market = Obj::new_dict();
  if(fs::exists(reports + "/cip_market.json")) {
    std::ifstream in(reports + "/cip_market.json");
    std::stringstream ss;
    ss << in.rdbuf();
    market = oca::py::loads(ss.str());
  }
  const Obj *tdv = market.get("Trading_Day");
  std::string day = tdv && tdv->truthy() ? tdv->pystr().substr(0, 10) : "";
  if(day.empty()) throw std::runtime_error(reports + ": cip_market.json has no Trading_Day");
  int64_t when = et_stamp_utc(stamp);
  std::string root = "cip:" + day, run = "cip:" + day + ":run:" + stamp;
  auto rows = [&](const char *f) { return oca::trader::read_csv_records(reports + "/" + f); };
  std::vector<Obj> scans = rows("cip_candidates.csv"), picks = rows("cip_daytrade_top10.csv"), blocks = rows("cip_daytrade_levels_24h.csv");
  const Obj *fgp = market.get("Fear_Greed");
  Obj fg = fgp && fgp->truthy() ? *fgp : Obj::new_dict();
  const Obj *pkp = market.get("Market_Peak_Status");
  Obj peak = pkp && pkp->truthy() ? *pkp : Obj::new_dict();
  auto mget = [&](const char *k) -> Obj { const Obj *v = market.get(k); return v ? *v : Obj::none(); };
  auto mstr = [&](const char *k, const std::string &d) -> Obj { const Obj *v = market.get(k); return v ? *v : Obj::str(d); };
  bool weekend = mget("Weekend").truthy();
  out.push_back(make("CipDay", root, "", when, "cip_market.json",
                     {{"day", Obj::str(day)}, {"weekend", mget("Weekend")}, {"flatten_time", mstr("Flatten_Time", "")}},
                     "CIP plans for " + day + ", flattened by " + mstr("Flatten_Time", "23:55").pystr() + " ET" + (weekend ? " (a weekend day)" : "") + "."));
  std::string top;
  for(size_t i = 0; i < picks.size() && i < 5; i++) top += (i ? ", " : "") + picks[i]["Product"].pystr();
  Obj sessions = mget("Sessions");
  if(!sessions.truthy()) sessions = Obj::new_list();
  oca::trader::opt btc = oca::trader::num(market.get("BTC_Change_24h"));
  std::string btc_s = btc ? oca::py::f(100 * *btc, 1, true) + "%" : "unknown";
  const Obj *fgv = fg.get("value");
  const Obj *fgl = fg.get("label");
  const Obj *pst = peak.get("state");
  out.push_back(make("CipRun", run, root, when, "cip_market.json",
                     {{"stamp", Obj::str(stamp)}, {"generated", mstr("Generated", "")}, {"trading_day", Obj::str(day)}, {"core", Obj::str(core)},
                      {"analyzed", Obj::integer((long long)scans.size())}, {"picks", Obj::integer((long long)picks.size())},
                      {"session", mstr("Session", "")}, {"sessions", sessions}, {"btc_price", mget("BTC_Price")},
                      {"btc_change_24h", mget("BTC_Change_24h")}, {"fear_greed", fgv ? *fgv : Obj::none()},
                      {"fear_greed_label", fgl ? *fgl : Obj::str("")}, {"market_peak", mstr("Market_Peak", "")},
                      {"market_peak_state", pst ? *pst : Obj::str("")}},
                     "Run " + stamp + ": " + std::to_string(scans.size()) + " coins analyzed in the " + mstr("Session", "?").pystr() +
                         " session, " + std::to_string(picks.size()) + " picks" + (top.empty() ? "" : " led by " + top) + "; BTC " + btc_s +
                         " over 24 hours."));
  for(auto &r : scans) {
    const Obj *reasons = r.get("Reasons");
    std::string rs = reasons && reasons->truthy() ? reasons->pystr() : "no reasons";
    out.push_back(make("ScanRow", run + ":scan:" + r["Product"].pystr(), run, when, "cip_candidates.csv", members_of(r),
                       r["Product"].pystr() + " scored " + S(r.get("CIP_Score")) + " (" + S(r.get("Action")) + "): " + rs));
  }
  std::map<std::string, std::vector<const Obj *>> by_block;
  for(auto &b : blocks) by_block[b.get("Product")->pystr()].push_back(&b);
  for(auto &r : picks) {
    std::string pid = r["Product"].pystr(), pick = run + ":pick:" + pid;
    const Obj *w = r.get("Warnings");
    std::string warn = w && w->kind == Obj::STR && !w->s.empty() ? w->s : "no warnings";
    const Obj *ew = r.get("Entry_Window");
    auto m = members_of(r);
    m.push_back({"scan", Obj::str(run + ":scan:" + pid)});
    out.push_back(make("ListPick", pick, run, when, "cip_daytrade_top10.csv", m,
                       "Rank " + S(r.get("DT_Rank")) + " " + pid + ": day trade score " + S(r.get("Day_Trade_Score")) + ", collapse risk " +
                           S(r.get("Collapse_Risk")) + "; buy from " + S(r.get("Buy_Start")) + ", add at " + S(r.get("Add_Price")) +
                           ", stop " + S(r.get("Stop_Exit")) + ", sell " + S(r.get("Sell_Target_1")) + " to " + S(r.get("Sell_Target_4")) +
                           "; window " + (ew && ew->truthy() ? ew->pystr() : "none") + "; " + warn + "."));
    for(auto *b : by_block[pid])
      out.push_back(make("BlockLevel", pick + ":" + (*b).get("Block")->pystr(), pick, when, "cip_daytrade_levels_24h.csv", members_of(*b),
                         pid + " " + S(b->get("Block")) + " block " + S(b->get("Start")) + "-" + S(b->get("End")) + ": buy " + S(b->get("Buy")) +
                             ", stop " + S(b->get("Stop")) + ", sell " + S(b->get("Sell_1")) + " / " + S(b->get("Sell_2")) + "."));
  }
  return day;
}

// ---- the learning feed ----
struct TradeRow { Obj t; };

inline std::string exits_of(oca::trader::DayState &st, const std::string &product) {
  std::vector<std::string> out;
  for(auto &p : st.orders) {
    const Obj &o = p.second;
    if(o.get("product")->text() != product || o.get("side")->text() != "SELL" || o.get("status")->text() != "FILLED") continue;
    if(o.get("purpose")->text() == "flatten") out.push_back("flatten");
    else if(oca::trader::or0(o.get("filled_price")) >= oca::trader::or0(o.get("limit_price")) * (1 - 1e-9)) out.push_back("T" + o.get("leg")->text().substr(1));
    else out.push_back("stop");
  }
  std::string j;
  for(size_t i = 0; i < out.size(); i++) j += (i ? ", " : "") + out[i];
  return j;
}

// report.day_trades (prices None): the round trips and the day's net and fees (ints when there are no trades)
inline std::vector<Obj> day_trades(const std::string &day, oca::trader::DayState &st, Obj &net_total, Obj &fees_total) {
  std::vector<Obj> trades;
  oca::py::Sum ns, fs_;
  for(auto &hp : st.holdings) {
    const oca::trader::Holding &h = hp.second;
    if(h.bought <= 0) continue;
    double open_qty = h.qty(), last = h.avg_cost();
    double net = h.realized() + open_qty * (last - h.avg_cost());
    Obj t = Obj::new_dict();
    t.set("Day", Obj::str(day)); t.set("Product", Obj::str(hp.first));
    t.set("Entry", Obj::str(st.entry_modes.count(hp.first) ? st.entry_modes[hp.first] : ""));
    t.set("Exit_Mode", Obj::str(st.exit_modes.count(hp.first) ? st.exit_modes[hp.first] : ""));
    t.set("Result", Obj::str(open_qty ? "Open" : net > 0 ? "Win" : "Loss"));
    t.set("Net", Obj::number(oca::py::round(net, 2)));
    t.set("Net_Pct", h.cost ? Obj::number(net / h.cost) : Obj::none());
    t.set("Fees", Obj::number(oca::py::round(h.fees, 2))); t.set("Cost", Obj::number(oca::py::round(h.cost, 2)));
    t.set("Avg_Buy", Obj::number(h.avg_cost())); t.set("Avg_Sell", h.sold ? Obj::number(h.proceeds / h.sold) : Obj::none());
    t.set("Exits", Obj::str(exits_of(st, hp.first)));
    ns.add(t["Net"].num()); fs_.add(t["Fees"].num());
    trades.push_back(t);
  }
  net_total = trades.empty() ? Obj::integer(0) : Obj::number(oca::py::round(ns.value(), 2));
  fees_total = trades.empty() ? Obj::integer(0) : Obj::number(oca::py::round(fs_.value(), 2));
  return trades;
}

inline std::vector<std::string> tags_of(const Obj &t) {
  std::vector<std::string> tags;
  std::string res = t.get("Result")->text();
  for(auto &c : res) c = (char)tolower((unsigned char)c);
  if(!res.empty()) tags.push_back(res);
  std::string ex = t.get("Exits")->text(), exl = ex;
  for(auto &c : exl) c = (char)tolower((unsigned char)c);
  for(auto kv : std::vector<std::pair<std::string, std::string>>{{"stop", "stopped"}, {"T1", "target_1"}, {"T2", "target_2"}, {"flatten", "flattened"}}) {
    std::string k = kv.first;
    for(auto &c : k) c = (char)tolower((unsigned char)c);
    if(exl.find(k) != std::string::npos) tags.push_back(kv.second);
  }
  std::string em = t.get("Exit_Mode")->text();
  if(!em.empty()) { for(auto &c : em) c = (char)tolower((unsigned char)c); tags.push_back("exit_" + em); }
  return tags;
}

inline std::string day_objects(const std::string &ledger_path, const std::string &api, const std::string &mode, const std::string &core_in,
                               std::vector<Obj> &out) {
  std::string day = fs::path(ledger_path).stem().string();
  std::string core = core_in.empty() ? "public" : core_in;
  oca::trader::Ledger ledger(ledger_path, []() { return (int64_t)0; });
  oca::trader::DayState st = ledger.state();
  Obj net, fees;
  std::vector<Obj> trades = day_trades(day, st, net, fees);
  const Obj *start = nullptr;
  bool flattened = false;
  for(auto &r : ledger.records) {
    if(!start && r.get("event")->text() == "start_of_day") start = &r;
    if(r.get("event")->text() == "flattened") flattened = true;
  }
  std::string root = "learn:" + day, book = root + ":" + api + ":" + mode + ":" + core;
  int y = std::stoi(day.substr(0, 4)), m = std::stoi(day.substr(5, 2)), d = std::stoi(day.substr(8, 2));
  int64_t days = oca::clock::days_from_civil(y, (unsigned)m, (unsigned)d);
  int64_t when = oca::clock::et_to_utc(y, (unsigned)m, (unsigned)d, 0, 0);
  std::string src = fs::path(ledger_path).filename().string();
  out.push_back(make("TradeDay", root, "", when, src, {{"day", Obj::str(day)}, {"weekend", Obj::boolean(oca::clock::weekday_of_days(days) >= 5)}},
                     "The trader record of " + day + "."));
  long long wins = 0;
  for(auto &t : trades) if(t["Result"].text() == "Win") wins++;
  const Obj *sc = start ? start->get("cash") : nullptr;
  out.push_back(make("TradeBook", book, root, when, src,
                     {{"api", Obj::str(api)}, {"mode", Obj::str(mode)}, {"core", Obj::str(core)}, {"start_cash", sc ? *sc : Obj::none()},
                      {"trades", Obj::integer((long long)trades.size())}, {"wins", Obj::integer(wins)}, {"net", net}, {"fees", fees},
                      {"flattened", Obj::boolean(flattened)}},
                     api + " " + mode + " (" + core + "): " + std::to_string(trades.size()) + " trades, " + std::to_string(wins) + " wins, net " +
                         net.pystr() + " after " + fees.pystr() + " fees" + (flattened ? "; flattened at the end of the day" : "") + "."));
  // the filled orders: placed intents, then the last FILLED status of each
  std::vector<std::pair<std::string, std::pair<Obj, Obj>>> filled;     // cid -> (intent, fill)
  auto slot = [&](const std::string &cid) -> std::pair<Obj, Obj> & {
    for(auto &f : filled) if(f.first == cid) return f.second;
    filled.push_back({cid, {Obj(), Obj()}});
    return filled.back().second;
  };
  for(auto &r : ledger.records) {
    std::string ev = r.get("event")->text();
    if(ev == "placed") { auto &s = slot(r.get("intent")->get("client_order_id")->text()); if(s.first.is_none()) s.first = *r.get("intent"); }
    else if(ev == "status" && r.get("status") && r.get("status")->text() == "FILLED") slot(r.get("client_order_id")->text()).second = r;
  }
  std::map<std::string, long long> seq;
  for(auto &t : trades) {
    std::string pid = t["Product"].text();
    long long n = ++seq[pid];
    std::string tid = book + ":trade:" + pid + ":" + std::to_string(n);
    std::vector<std::pair<std::string, Obj>> mem;
    for(auto &kv : t.dict) mem.push_back({member_name(kv.first), kv.second});
    mem.push_back({"n", Obj::integer(n)});
    std::string entry = t["Entry"].truthy() ? t["Entry"].text() : "-", exits = t["Exits"].truthy() ? t["Exits"].text() : "-";
    out.push_back(make("Trade", tid, book, when, src, mem,
                       pid + ": entered " + entry + ", exits " + exits + "; " + t["Result"].pystr() + ", net " + t["Net"].pystr() + " (" +
                           t["Net_Pct"].pystr() + ") after " + t["Fees"].pystr() + " fees."));
    for(auto &f : filled) {
      const Obj &intent = f.second.first, &fill = f.second.second;
      if(fill.is_none() || !intent.get("product") || intent.get("product")->text() != pid) continue;
      auto g = [](const Obj &o, const char *k) -> Obj { const Obj *v = o.kind == Obj::DICT ? o.get(k) : nullptr; return v ? *v : Obj::none(); };
      out.push_back(make("Fill", tid + ":fill:" + f.first, tid, when, src,
                         {{"client_order_id", Obj::str(f.first)}, {"product_id", Obj::str(pid)}, {"leg", g(intent, "leg")},
                          {"side", g(intent, "side")}, {"order_type", g(intent, "order_type")}, {"purpose", g(intent, "purpose")},
                          {"filled_qty", g(fill, "filled_qty")}, {"filled_price", g(fill, "filled_price")}, {"fee", g(fill, "fee")},
                          {"fill_time", g(fill, "time")}},
                         g(intent, "side").pystr() + " " + g(fill, "filled_qty").pystr() + " " + pid + " (" + g(intent, "leg").pystr() + ") at " +
                             g(fill, "filled_price").pystr() + "."));
    }
    Obj tags = Obj::new_list();
    for(auto &x : tags_of(t)) tags.push(Obj::str(x));
    std::string res = t["Result"].truthy() ? t["Result"].text() : "trade";
    for(auto &c : res) c = (char)tolower((unsigned char)c);
    out.push_back(make("Lesson", tid + ":lesson", tid, when, src,
                       {{"product_id", Obj::str(pid)}, {"result", t["Result"]}, {"net", t["Net"]}, {"tags", tags}},
                       pid + " was a " + res + ": " + (t["Exits"].truthy() ? t["Exits"].text() : std::string("no exits recorded")) + "."));
  }
  return day;
}

}  // namespace feeds
}  // namespace ocadb

#endif  // __OCADB_FEEDS_H__
