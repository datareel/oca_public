// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/19/2026
// Date Last Modified: 11/19/2026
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
// feeds_more.h: the journal, settings history and realtime event feeds (owner 11/19: OSA's databases for OCA, PROD the
// primary writer; oca_public python/oca_db/feeds/journal.py, settings.py and realtime.py's twins, the shared spec's
// classes 120-169):
//
//   journal:<day>:<mode>:<core>          JournalDay > Refusal (each product + reason once), Missed (a validated win never
//                                        entered), Scorecard
//   settings:<day>                       SettingsDay > SettingsSnapshot (a settings file whose text changed) > SettingsChange
//                                        (one per changed top-level key); never a file or key that looks like a secret
//   realtime:<day>                       RealtimeDay > MarketEvent (24h moves past +-10/20/30%, listings, status changes),
//                                        TraderEvent (every ledger line but cycle_ok and goal), ServiceStatus (manager runs)
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_DB_FEEDS_MORE_H__
#define __OCA_DB_FEEDS_MORE_H__

#include <openssl/sha.h>

#include <filesystem>
#include <regex>
#include <set>

#include <sys/stat.h>
#include <unistd.h>

#include <sstream>

#include "feeds.h"
#include "records.h"

namespace ocadb {
namespace feeds {

using oca::py::Obj;
namespace ffs = std::filesystem;

inline std::vector<Obj> read_records(const std::string &path) {
  std::vector<Obj> out;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) {
    if(line.find_first_not_of(" \t\r") == std::string::npos) continue;
    Obj o = oca::py::loads(line);
    out.push_back(o);
  }
  return out;
}
inline std::string tx(const Obj *v) { return v && v->kind == Obj::STR ? v->s : ""; }
inline const Obj *at(const Obj &o, const char *k) { return o.kind == Obj::DICT ? o.get(k) : nullptr; }

inline std::string pyval(const Obj *v) { return v ? (v->kind == Obj::FLOAT && std::isnan(v->f) ? std::string("nan") : v->pystr()) : "None"; }

// ---- journal.py ----
inline std::string reason_key(const std::string &reason) {
  static const std::regex re(R"([-+]?\$?[\d.,]+%?)");
  std::string s = std::regex_replace(reason, re, "#");
  size_t a = s.find_first_not_of(" \t\n\r\f\v"), b = s.find_last_not_of(" \t\n\r\f\v");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
inline std::string word_key(const std::string &key) {   // re.sub(r'\W+', '_', key)[:60]
  static const std::regex re(R"([^A-Za-z0-9_]+)");
  std::string s = std::regex_replace(key, re, "_");
  return s.substr(0, 60);
}

inline std::vector<Obj> journal_objects(const std::string &day, const std::string &ledger_path, const std::vector<Obj> &ledger, const std::vector<Obj> &outcomes,
                                        const std::string &mode, const std::string &core, int64_t now, const std::string &list_stamp = "") {
  std::string root = "journal:" + day + ":" + mode + ":" + core;
  struct R { std::string reason, first_time; long long count = 0; };
  std::vector<std::pair<std::pair<std::string, std::string>, R>> refusals;   // insertion order
  for(auto &r : ledger) {
    if(tx(at(r, "event")) != "refused") continue;
    // (the shorts ledger says 'why')
    const Obj *rp = at(r, "reason") && at(r, "reason")->truthy() ? at(r, "reason") : at(r, "why") && at(r, "why")->truthy() ? at(r, "why") : nullptr;
    std::string reason = rp ? rp->pystr() : "";
    std::pair<std::string, std::string> k{at(r, "product") ? at(r, "product")->pystr() : "", reason_key(reason)};
    auto it = std::find_if(refusals.begin(), refusals.end(), [&](const std::pair<std::pair<std::string, std::string>, R> &x) { return x.first == k; });
    if(it == refusals.end()) {
      R d;
      d.reason = reason;
      d.first_time = at(r, "time") ? at(r, "time")->pystr() : "";
      refusals.push_back({k, d});
      it = refusals.end() - 1;
    }
    it->second.count++;
  }
  std::set<std::string> entered;
  for(auto &r : ledger) {
    if(tx(at(r, "event")) != "placed") continue;
    const Obj *in = at(r, "intent");
    if(in && in->kind == Obj::DICT && tx(in->get("purpose")) == "entry") entered.insert(in->get("product") ? in->get("product")->pystr() : "None");
  }
  for(auto &r : ledger) if(tx(at(r, "event")) == "entry_placed" && at(r, "spot")) entered.insert(at(r, "spot")->pystr());   // shorts
  std::vector<Obj> out;
  out.push_back(make("JournalDay", root, "", now, "ledger", {{"day", Obj::str(day)}, {"mode", Obj::str(mode)}, {"core", Obj::str(core)}},
                     "The " + mode + " trader journal of " + day + "."));
  auto sorted_ref = refusals;
  std::sort(sorted_ref.begin(), sorted_ref.end(), [](const std::pair<std::pair<std::string, std::string>, R> &a, const std::pair<std::pair<std::string, std::string>, R> &b) { return a.first < b.first; });
  for(auto &x : sorted_ref) {
    const R &d = x.second;
    out.push_back(make("Refusal", root + ":refusal:" + x.first.first + ":" + word_key(x.first.second), root, now, "ledger",
                       {{"product_id", Obj::str(x.first.first)}, {"reason", Obj::str(d.reason)}, {"first_time", Obj::str(d.first_time)}, {"count", Obj::integer(d.count)}},
                       x.first.first + " refused " + std::to_string(d.count) + " times: " + d.reason));
  }
  std::vector<std::string> missed;
  long long picks_won = 0;
  for(auto &o : outcomes) {
    std::string pid = o.get("Product") ? o.get("Product")->pystr() : "None";
    const Obj *oc = o.get("Outcome");
    bool won = oc && oc->pystr().rfind("Win", 0) == 0 && oc->kind == Obj::STR;
    if(won) picks_won++;
    if(won && !entered.count(pid)) {
      std::set<std::string> why_s;
      for(auto &x : refusals) if(x.first.first == pid) why_s.insert(x.second.reason);
      std::string why;
      for(auto &w : why_s) why += (why.empty() ? "" : "; ") + w;
      if(why.empty()) why = "never planned";
      missed.push_back(pid);
      const Obj *np = o.get("Net_Pct");
      out.push_back(make("Missed", root + ":missed:" + pid, root, now, "validation",
                         {{"product_id", Obj::str(pid)}, {"outcome", oc ? *oc : Obj::none()}, {"net_pct", np ? *np : Obj::none()}, {"why_not", Obj::str(why)},
                          {"pick", Obj::str(list_stamp.empty() ? "" : "cip:" + day + ":run:" + list_stamp + ":pick:" + pid)}},
                         pid + " won " + (np ? (np->kind == Obj::FLOAT && std::isnan(np->f) ? std::string("nan") : np->pystr()) : std::string("None")) +
                             " on the list but was not traded: " + why));
    }
  }
  std::vector<Obj> trades;
  Obj net = Obj::number(0.0), fees = Obj::number(0.0);
  try {
    if(!ledger_path.empty() && ffs::exists(ledger_path)) {
      oca::trader::Ledger led(ledger_path, []() { return (int64_t)0; });
      oca::trader::DayState st = led.state();
      trades = day_trades(day, st, net, fees);
    } else {
      net = Obj::integer(0); fees = Obj::integer(0);
    }
  } catch(...) { trades.clear(); net = Obj::number(0.0); fees = Obj::number(0.0); }
  std::vector<std::pair<std::string, long long>> reasons;
  for(auto &x : refusals) {
    auto it = std::find_if(reasons.begin(), reasons.end(), [&](const std::pair<std::string, long long> &y) { return y.first == x.first.second; });
    if(it == reasons.end()) reasons.push_back({x.first.second, x.second.count}); else it->second += x.second.count;
  }
  std::stable_sort(reasons.begin(), reasons.end(), [](const std::pair<std::string, long long> &a, const std::pair<std::string, long long> &b) { return a.second > b.second; });
  Obj top = Obj::new_list();
  std::string top3;
  for(size_t i = 0; i < reasons.size() && i < 5; i++) {
    top.push(Obj::str(reasons[i].first));
    if(i < 3) top3 += (top3.empty() ? "" : "; ") + reasons[i].first;
  }
  long long wins = 0, refused = 0;
  for(auto &t : trades) if(tx(t.get("Result")) == "Win") wins++;
  for(auto &x : refusals) refused += x.second.count;
  out.push_back(make("Scorecard", root + ":scorecard", root, now, "ledger+validation",
                     {{"trades", Obj::integer((long long)trades.size())}, {"wins", Obj::integer(wins)}, {"net", net}, {"fees", fees},
                      {"refused", Obj::integer(refused)}, {"missed_wins", Obj::integer((long long)missed.size())}, {"picks_won", Obj::integer(picks_won)},
                      {"picks", Obj::integer((long long)outcomes.size())}, {"top_reasons", top}},
                     std::to_string(trades.size()) + " trades (" + std::to_string(wins) + " won), net " + net.pystr() + "; " + std::to_string(refused) +
                         " refusals, mostly: " + (top3.empty() ? std::string("none") : top3) + "; " + std::to_string(missed.size()) + " winning picks not traded."));
  return out;
}

// journal.py loss_objects: one LossReview a losing trade (oca_trader/loss_review: the full record stays in
// trading/coinbase/<mode>/losses/<day>.jsonl); losses = the day file's current records, sorted by id
inline std::vector<Obj> loss_objects(const std::string &day, const std::vector<Obj> &losses, const std::string &mode, const std::string &core, int64_t now) {
  std::string root = "journal:" + day + ":" + mode + ":" + core;
  std::vector<Obj> out;
  for(auto &r : losses) {
    std::string id = r.get("id")->pystr(), n = id.substr(id.rfind(':') + 1);
    auto v = [&](const char *k) { const Obj *x = r.get(k); return x ? *x : Obj::none(); };
    const Obj *rg = r.get("regime"), *st = rg && rg->kind == Obj::DICT ? rg->get("state") : nullptr;
    const Obj *news = r.get("news"), *cs = r.get("causes"), *nr = r.get("narrative");
    out.push_back(make("LossReview", root + ":loss:" + r.get("product")->pystr() + ":" + n, root, now, "loss_review",
                       {{"product_id", v("product")}, {"side", v("side")}, {"entry_style", v("entry_style")}, {"exit_plan", v("exit_plan")},
                        {"entry_time", v("entry_time")}, {"exit_time", v("exit_time")}, {"avg_entry", v("avg_entry")}, {"avg_exit", v("avg_exit")},
                        {"net", v("net")}, {"net_pct", v("net_pct")}, {"btc_move_pct", v("btc_move_pct")},
                        {"regime", st && st->truthy() ? *st : Obj::str("")}, {"weekend", Obj::boolean(r.get("weekend") && r.get("weekend")->truthy())},
                        {"causes", cs && cs->truthy() ? *cs : Obj::new_list()}, {"news_count", Obj::integer(news && news->kind == Obj::LIST ? (long long)news->list.size() : 0)},
                        {"final", Obj::boolean(r.get("final") && r.get("final")->truthy())}, {"review", Obj::str(id)}},
                       nr && nr->truthy() ? nr->pystr() : ""));
  }
  return out;
}
inline std::vector<Obj> read_losses(const std::string &path) {     // loss_review.load_records: the last line of an id, sorted by id
  std::map<std::string, Obj> by;
  if(ffs::exists(path))
    for(auto &r : read_records(path)) if(r.kind == Obj::DICT && r.get("id") && r.get("id")->truthy()) by[r.get("id")->pystr()] = r;
  std::vector<Obj> out;
  for(auto &kv : by) out.push_back(kv.second);
  return out;
}

// ---- learn.py futures_day_objects: the shorts ledger as TradeBook mode virtual_futures ----
inline double or0(const Obj *v) { return v && v->kind != Obj::NONE ? v->num() : 0.0; }
inline std::string pys(const Obj *v) { return v ? pyval(v) : "None"; }

inline std::string futures_day_objects(const std::string &ledger_path, const std::string &api, const std::string &core_in, std::vector<Obj> &out) {
  std::string day = ffs::path(ledger_path).stem().string(), core = core_in.empty() ? "public" : core_in;
  std::vector<Obj> recs = ffs::exists(ledger_path) ? read_records(ledger_path) : std::vector<Obj>();
  std::string root = "learn:" + day, book = root + ":" + api + ":virtual_futures:" + core;
  int y = std::stoi(day.substr(0, 4)), m = std::stoi(day.substr(5, 2)), d = std::stoi(day.substr(8, 2));
  int64_t days = oca::clock::days_from_civil(y, (unsigned)m, (unsigned)d), when = oca::clock::et_to_utc(y, (unsigned)m, (unsigned)d, 0, 0);
  const Obj *start = nullptr;
  bool flattened = false;
  for(auto &r : recs) {
    if(!start && tx(at(r, "event")) == "start_of_day") start = &r;
    if(tx(at(r, "event")) == "flattened") flattened = true;
  }
  std::map<std::string, const Obj *> opens;
  struct T { const Obj *e, *r; double net, notional; };
  std::vector<T> trades;
  for(auto &r : recs) {
    std::string ev = tx(at(r, "event")), p = at(r, "product") ? at(r, "product")->pystr() : "";
    if(ev == "entry_filled") opens[p] = &r;
    else if(ev == "closed" && opens.count(p)) {
      const Obj *e = opens[p];
      opens.erase(p);
      double net = oca::py::round(or0(at(r, "pnl")) - or0(at(r, "fee")) - or0(e->get("fee")), 2);
      trades.push_back({e, &r, net, or0(e->get("price")) * or0(e->get("contracts"))});
    }
  }
  long long wins = 0;
  oca::py::Sum ns, fs_;
  for(auto &t : trades) { if(t.net > 0) wins++; ns.add(t.net); fs_.add(or0(t.r->get("fee")) + or0(t.e->get("fee"))); }
  std::string src = ffs::path(ledger_path).filename().string();
  out.push_back(make("TradeDay", root, "", when, src, {{"day", Obj::str(day)}, {"weekend", Obj::boolean(oca::clock::weekday_of_days(days) >= 5)}},
                     "The trader record of " + day + "."));
  out.push_back(make("TradeBook", book, root, when, src,
                     {{"api", Obj::str(api)}, {"mode", Obj::str("virtual_futures")}, {"core", Obj::str(core)},
                      {"start_cash", start && start->get("cash") ? *start->get("cash") : Obj::none()}, {"trades", Obj::integer((long long)trades.size())},
                      {"wins", Obj::integer(wins)}, {"net", Obj::number(oca::py::round(ns.value(), 2))}, {"fees", Obj::number(oca::py::round(fs_.value(), 6))},
                      {"flattened", Obj::boolean(flattened)}},
                     "Futures shorts: " + std::to_string(trades.size()) + " trades, " + std::to_string(wins) + " wins."));
  std::map<std::string, long long> seq;
  for(auto &t : trades) {
    std::string p = t.e->get("product")->pystr();
    long long n = ++seq[p];
    std::string tid = book + ":trade:" + p + ":" + std::to_string(n);
    std::string result = t.net > 0 ? "Win" : t.net < 0 ? "Loss" : "Breakeven", how = pys(t.r->get("how"));
    const Obj *hw = t.r->get("how");
    Obj howo = hw ? *hw : Obj::none();
    double fees = or0(t.r->get("fee")) + or0(t.e->get("fee"));
    out.push_back(make("Trade", tid, book, when, src,
                       {{"n", Obj::integer(n)}, {"day", Obj::str(day)}, {"product_id", Obj::str(p)},
                        {"entry", Obj::str("short " + pys(t.e->get("contracts")) + " x " + pys(t.e->get("price")))}, {"exit_mode", howo},
                        {"result", Obj::str(result)}, {"net", Obj::number(t.net)}, {"net_pct", t.notional ? Obj::number(t.net / t.notional) : Obj::none()},
                        {"fees", Obj::number(fees)}, {"cost", Obj::number(t.notional)}, {"avg_buy", t.r->get("price") ? *t.r->get("price") : Obj::none()},
                        {"avg_sell", t.e->get("price") ? *t.e->get("price") : Obj::none()}, {"exits", howo}},
                       p + " short: sold " + pys(t.e->get("contracts")) + " contracts at " + pys(t.e->get("price")) + ", bought back at " +
                           pys(t.r->get("price")) + " (" + how + "), net " + oca::py::repr(t.net) + "."));
    for(int leg = 0; leg < 2; leg++) {
      const Obj *x = leg == 0 ? t.e : t.r;
      std::string ln = leg == 0 ? "short" : "cover", side = leg == 0 ? "SELL" : "BUY";
      const Obj *cid = x->get("client_order_id");
      out.push_back(make("Fill", tid + ":fill:" + ln, tid, when, src,
                         {{"client_order_id", cid && cid->truthy() ? *cid : Obj::str(ln)}, {"product_id", Obj::str(p)}, {"leg", Obj::str(ln)},
                          {"side", Obj::str(side)}, {"order_type", Obj::str(leg == 0 ? "SELL_STOP" : (hw && hw->truthy() ? hw->pystr() : ""))},
                          {"purpose", Obj::str(leg == 0 ? "entry" : "exit")}, {"filled_qty", t.e->get("contracts") ? *t.e->get("contracts") : Obj::none()},
                          {"filled_price", x->get("price") ? *x->get("price") : Obj::none()}, {"fee", x->get("fee") ? *x->get("fee") : Obj::none()},
                          {"fill_time", x->get("time") ? *x->get("time") : Obj::none()}},
                         side + " " + p + " at " + pys(x->get("price")) + "."));
    }
    std::string rl = result;
    for(auto &c : rl) c = (char)tolower((unsigned char)c);
    Obj tags = Obj::new_list();
    tags.push(Obj::str(rl)); tags.push(Obj::str("short")); tags.push(Obj::str("exit_" + how));
    out.push_back(make("Lesson", tid + ":lesson", tid, when, src,
                       {{"product_id", Obj::str(p)}, {"result", Obj::str(result)}, {"net", Obj::number(t.net)}, {"tags", tags}},
                       p + " short was a " + rl + ": " + how + "."));
  }
  return day;
}

// ---- settings.py ----
inline bool secret_name(const std::string &s) {
  static const std::regex re("key|secret|token|password", std::regex::icase);
  return std::regex_search(s, re);
}
inline std::string sha1_hex(const std::string &s) {
  unsigned char d[SHA_DIGEST_LENGTH];
  SHA1((const unsigned char *)s.data(), s.size(), d);
  char hex[41];
  for(int i = 0; i < 20; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
  return std::string(hex, 40);
}
inline Obj sort_keys(const Obj &o) {
  Obj r = o;
  if(r.kind == Obj::DICT) {
    for(auto &kv : r.dict) kv.second = sort_keys(kv.second);
    std::stable_sort(r.dict.begin(), r.dict.end(), [](const std::pair<std::string, Obj> &a, const std::pair<std::string, Obj> &b) { return a.first < b.first; });
  } else if(r.kind == Obj::LIST) for(auto &x : r.list) x = sort_keys(x);
  return r;
}
// Python ==: dicts by keys and values (any order), lists element by element, 1 == 1.0 == True
inline bool py_eq(const Obj *a, const Obj *b) {
  if(!a || !b) return !a && !b;
  if(a->kind == Obj::DICT || b->kind == Obj::DICT) {
    if(a->kind != b->kind || a->dict.size() != b->dict.size()) return false;
    for(auto &kv : a->dict) if(!py_eq(&kv.second, b->get(kv.first))) return false;
    return true;
  }
  if(a->kind == Obj::LIST || b->kind == Obj::LIST) {
    if(a->kind != b->kind || a->list.size() != b->list.size()) return false;
    for(size_t i = 0; i < a->list.size(); i++) if(!py_eq(&a->list[i], &b->list[i])) return false;
    return true;
  }
  return *a == *b;
}
inline std::string slurp(const std::string &p) { std::ifstream in(p, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }

inline std::vector<std::string> settings_files(const std::string &root, const std::string &trading, const std::string &etc) {
  std::set<std::string> s{trading + "/trade_settings.json", root + "/cores/registry.json"};
  if(ffs::is_directory(etc))
    for(auto &e : ffs::recursive_directory_iterator(etc)) if(e.path().extension() == ".json") s.insert(e.path().string());
  if(ffs::is_directory(root + "/cores"))
    for(auto &e : ffs::directory_iterator(root + "/cores")) if(e.is_directory() && ffs::exists(e.path() / "core.json")) s.insert((e.path() / "core.json").string());
  std::vector<std::string> out;
  for(auto &p : s) if(ffs::is_regular_file(p) && !secret_name(ffs::path(p).filename().string())) out.push_back(p);
  return out;
}

inline std::vector<Obj> settings_objects(const std::string &day, const std::string &root, const std::string &trading, const std::string &etc, const std::string &var,
                                         int64_t now, std::vector<std::pair<std::string, std::string>> &saved) {
  std::string last_dir = var + "/oca_db/settings/last";
  ffs::create_directories(last_dir);
  std::string head = "settings:" + day;
  std::vector<Obj> out;
  saved.clear();
  for(auto &path : settings_files(root, trading, etc)) {
    std::string text = slurp(path), sha = sha1_hex(text);
    std::string rel = ffs::relative(path, root).string(), lname = rel;
    for(size_t i = 0; (i = lname.find('/', i)) != std::string::npos;) { lname.replace(i, 1, "__"); i += 2; }
    std::string last = last_dir + "/" + lname;
    bool had = ffs::exists(last);
    std::string old = had ? slurp(last) : "";
    if(had && old == text) continue;
    std::string snap = head + ":snap:" + rel + ":" + sha.substr(0, 12);
    out.push_back(make("SettingsSnapshot", snap, head, now, rel,
                       {{"file", Obj::str(rel)}, {"sha1", Obj::str(sha)}, {"text", Obj::str(text)}, {"snap_time", Obj::str(oca::records::utc_iso(now))}},
                       rel + " " + (had ? "changed" : "first snapshot") + "."));
    Obj a = Obj::new_dict(), b;
    bool ok = true;
    try { a = had && !old.empty() ? oca::py::loads(old) : Obj::new_dict(); b = oca::py::loads(text); } catch(...) { ok = false; }
    if(ok && a.kind == Obj::DICT && b.kind == Obj::DICT && had) {
      std::set<std::string> keys;
      for(auto &kv : a.dict) keys.insert(kv.first);
      for(auto &kv : b.dict) keys.insert(kv.first);
      for(auto &k : keys) {
        const Obj *x = a.get(k), *y = b.get(k);
        if(py_eq(x, y) || secret_name(k)) continue;
        std::string o = x ? sort_keys(*x).dumps() : "", n = y ? sort_keys(*y).dumps() : "";
        out.push_back(make("SettingsChange", snap + ":change:" + k, snap, now, rel,
                           {{"file", Obj::str(rel)}, {"key", Obj::str(k)}, {"old", Obj::str(o)}, {"new", Obj::str(n)}},
                           rel + ": " + k + " " + (o.empty() ? "(none)" : o) + " -> " + (n.empty() ? "(removed)" : n)));
      }
    }
    saved.push_back({last, text});
  }
  if(!out.empty()) out.insert(out.begin(), make("SettingsDay", head, "", now, "oca_db", {{"day", Obj::str(day)}}, "Settings changes on " + day + "."));
  return out;
}

// ---- realtime.py ----

// The market events of a day's products snapshots, one row at a time (performance review 12/04: oca_feed realtime ran
// every 5 minutes on each core and read the whole day file into memory first, up to ~100 MB of rows and ~650 MB of
// memory by evening; it now streams the file and keeps only each product's last status fields). The same events as
// before, in the same order (feeds_parity / market_events_test check it).
struct MarketEventScan {
  static constexpr int NKEYS = 5;
  struct Status { bool has[NKEYS]; Obj v[NKEYS]; };
  std::map<std::string, Status> seen;
  std::set<std::pair<std::string, double>> crossed;
  std::vector<Obj> out;
  static const char *key(int i) {
    static const char *STATUS_KEYS[NKEYS] = {"status", "trading_disabled", "cancel_only", "limit_only", "post_only"};
    return STATUS_KEYS[i];
  }
  void feed(const Obj &r) {
    static const double LEVELS[3] = {10.0, 20.0, 30.0};
    std::string pid = tx(at(r, "product_id")), ts = tx(at(r, "timestamp_utc"));
    if(pid.empty() || ts.empty()) return;
    const Obj *chp = r.get("change_24h_pct");
    Obj ch = chp ? *chp : Obj::none();
    const Obj *price = r.get("price");
    auto ev = [&](const char *kind, const Obj &value, const std::string &note) {
      Obj e = Obj::new_dict();
      e.set("product_id", Obj::str(pid)); e.set("event_time", Obj::str(ts)); e.set("kind", Obj::str(kind));
      e.set("price", price ? *price : Obj::none()); e.set("change_pct", ch); e.set("value", value); e.set("note", Obj::str(note));
      out.push_back(e);
    };
    if(ch.kind != Obj::NONE && !(ch.kind == Obj::FLOAT && std::isnan(ch.f))) {
      double c = ch.num();
      for(double lv : LEVELS)
        for(int sign : {1, -1}) {
          auto k = std::make_pair(pid, sign * lv);
          if(!crossed.count(k) && sign * c >= lv) {
            crossed.insert(k);
            ev("move", Obj::number(sign * lv), pid + " " + (sign > 0 ? "up" : "down") + " " + oca::py::g(lv, 6) + "% over 24 hours");
          }
        }
    }
    auto prev = seen.find(pid);
    const Obj *nw = r.get("new");
    if(prev == seen.end() && nw && nw->truthy()) ev("listing", Obj::none(), pid + " is a new Coinbase listing");
    if(prev != seen.end()) {
      std::string note;
      for(int i = 0; i < NKEYS; i++) {
        const Obj *a = prev->second.has[i] ? &prev->second.v[i] : nullptr, *b = r.get(key(i));
        Obj na = a ? *a : Obj::none(), nb = b ? *b : Obj::none();
        if(!(na == nb)) note += (note.empty() ? "" : ", ") + std::string(key(i)) + " " + pyval(a) + " -> " + pyval(b);
      }
      if(!note.empty()) ev("status", Obj::none(), note);
    }
    Status &st = prev == seen.end() ? seen[pid] : prev->second;
    for(int i = 0; i < NKEYS; i++) {
      const Obj *b = r.get(key(i));
      st.has[i] = b != nullptr;
      st.v[i] = b ? *b : Obj::none();
    }
  }
};

inline std::vector<Obj> market_events(const std::vector<Obj> &rows) {
  MarketEventScan scan;
  for(auto &r : rows) scan.feed(r);
  return std::move(scan.out);
}

// the same, read from a products day file line by line (a missing file has no events)
inline std::vector<Obj> market_events_file(const std::string &path) {
  MarketEventScan scan;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) {
    if(line.find_first_not_of(" \t\r") == std::string::npos) continue;
    scan.feed(oca::py::loads(line));
  }
  return std::move(scan.out);
}

// The incremental scan (performance review 12/04): oca_feed realtime runs every 5 minutes on each core over a products
// file that only grows (~100 MB by evening). The scan state (each product's status fields, the crossed move levels, the
// byte offset of the last whole line read) is kept in <realtime dir>/.<day>.products_scan.json, so a run reads only the
// lines added since the last one. The events it returns are then only the new ones; the realtime feed file is the same
// as with a full scan, because append() skips every event_id already in it (the day's RealtimeDay record included).
// A full scan runs whenever the state does not fit: no state, another file (inode), a shorter file, a missing or shorter
// feed file, or OCA_FEED_FULL=1. The state is saved by the caller only after the feed append worked.
struct ScanState { Obj doc; bool full = true; };

inline std::vector<Obj> market_events_since(const std::string &products, const std::string &feed_path, const std::string &state_path,
                                            ScanState &out_state) {
  MarketEventScan scan;
  struct stat ps;
  if(::stat(products.c_str(), &ps) != 0) { out_state.full = true; out_state.doc = Obj::none(); return {}; }
  struct stat fsb;
  long long feed_size = ::stat(feed_path.c_str(), &fsb) == 0 ? (long long)fsb.st_size : -1;
  long long start = 0;
  bool resume = false;
  const char *full_env = getenv("OCA_FEED_FULL");
  if(!(full_env && std::string(full_env) == "1") && feed_size >= 0) {
    try {
      std::ifstream in(state_path, std::ios::binary);
      if(in) {
        std::stringstream ss;
        ss << in.rdbuf();
        Obj st = oca::py::loads(ss.str());
        const Obj *v = at(st, "v"), *pth = at(st, "products"), *ino = at(st, "ino"), *off = at(st, "offset"), *fsz = at(st, "feed_size");
        if(v && v->num() == 1 && pth && pth->text() == products && ino && ino->text() == std::to_string((unsigned long long)ps.st_ino) &&
           off && off->num() >= 0 && (long long)off->num() <= (long long)ps.st_size && fsz && feed_size >= (long long)fsz->num()) {
          const Obj *seen = at(st, "seen"), *crossed = at(st, "crossed");
          if(seen && seen->kind == Obj::DICT && crossed && crossed->kind == Obj::LIST) {
            for(auto &kv : seen->dict) {
              if(kv.second.kind != Obj::LIST || kv.second.list.size() != (size_t)MarketEventScan::NKEYS) throw std::runtime_error("state");
              MarketEventScan::Status &x = scan.seen[kv.first];
              for(int i = 0; i < MarketEventScan::NKEYS; i++) {
                const Obj &e = kv.second.list[(size_t)i];
                if(e.kind != Obj::LIST || e.list.size() != 2) throw std::runtime_error("state");
                x.has[i] = e.list[0].truthy();
                x.v[i] = e.list[1];
              }
            }
            for(auto &c : crossed->list) {
              if(c.kind != Obj::LIST || c.list.size() != 2) throw std::runtime_error("state");
              scan.crossed.insert({c.list[0].text(), c.list[1].num()});
            }
            start = (long long)off->num();
            resume = true;
          }
        }
      }
    } catch(...) { resume = false; }
  }
  if(!resume) { scan = MarketEventScan(); start = 0; }
  std::ifstream in(products, std::ios::binary);
  in.seekg(start);
  std::string line;
  long long pos = start;
  while(std::getline(in, line)) {
    if(in.eof()) {                       // a last line without its newline (a pass still writing): read next time,
      if(!resume) {                      // except in a full scan, which reads it as the full scan always did
        if(line.find_first_not_of(" \t\r") != std::string::npos) scan.feed(oca::py::loads(line));
      }
      break;
    }
    pos += (long long)line.size() + 1;
    if(line.find_first_not_of(" \t\r") == std::string::npos) continue;
    scan.feed(oca::py::loads(line));
  }
  Obj doc = Obj::new_dict();
  doc.set("v", Obj::integer(1));
  doc.set("products", Obj::str(products));
  doc.set("ino", Obj::str(std::to_string((unsigned long long)ps.st_ino)));
  doc.set("offset", Obj::integer(pos));
  Obj seen = Obj::new_dict();
  for(auto &kv : scan.seen) {
    Obj l = Obj::new_list();
    for(int i = 0; i < MarketEventScan::NKEYS; i++) {
      Obj e = Obj::new_list();
      e.push(Obj::boolean(kv.second.has[i]));
      e.push(kv.second.v[i]);
      l.push(e);
    }
    seen.set(kv.first, l);
  }
  doc.set("seen", seen);
  Obj crossed = Obj::new_list();
  for(auto &c : scan.crossed) { Obj e = Obj::new_list(); e.push(Obj::str(c.first)); e.push(Obj::number(c.second)); crossed.push(e); }
  doc.set("crossed", crossed);
  out_state.doc = doc;
  out_state.full = !resume;
  return std::move(scan.out);
}

// after the feed append: the state with the feed file's size now (temp + rename; a failed write only means a full scan)
inline void save_scan_state(const std::string &state_path, ScanState &st, const std::string &feed_path) {
  if(st.doc.kind != Obj::DICT) return;
  struct stat fsb;
  st.doc.set("feed_size", Obj::integer(::stat(feed_path.c_str(), &fsb) == 0 ? (long long)fsb.st_size : 0));
  std::string tmp = state_path + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << st.doc.dumps() << "\n";
    f.flush();
    if(!f) { ::unlink(tmp.c_str()); return; }
  }
  if(::rename(tmp.c_str(), state_path.c_str()) != 0) ::unlink(tmp.c_str());
}

inline int64_t parse_naive_et(const std::string &t) {   // datetime.fromisoformat(t).replace(tzinfo=ET)
  int y, mo, d, h = 0, mi = 0, s = 0;
  sscanf(t.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s);
  return oca::clock::et_to_utc(y, (unsigned)mo, (unsigned)d, h, mi, s);
}

struct LedgerSet { std::string api, mode, core; std::vector<Obj> recs; };
struct History { std::string name; std::vector<Obj> recs; };

inline std::vector<Obj> realtime_objects_of(const std::string &day, const std::vector<Obj> &market, const std::vector<LedgerSet> &ledgers,
                                            const std::vector<History> &managers, int64_t now);
// products: the day's snapshot rows (market_events made here)
inline std::vector<Obj> realtime_objects(const std::string &day, const std::vector<Obj> &products, const std::vector<LedgerSet> &ledgers,
                                         const std::vector<History> &managers, int64_t now) {
  return realtime_objects_of(day, market_events(products), ledgers, managers, now);
}
// market: the market events already made (market_events_file, without holding the day's rows)
inline std::vector<Obj> realtime_objects_of(const std::string &day, const std::vector<Obj> &market, const std::vector<LedgerSet> &ledgers,
                                            const std::vector<History> &managers, int64_t now) {
  std::string root = "realtime:" + day;
  std::vector<Obj> ev;
  for(auto &e : market) {
    std::string et = tx(e.get("event_time"));
    std::vector<std::pair<std::string, Obj>> m;
    for(auto &kv : e.dict) m.push_back(kv);
    ev.push_back(make("MarketEvent", root + ":market:" + tx(e.get("product_id")) + ":" + tx(e.get("kind")) + ":" + et, root,
                      oca::records::parse_utc(et.substr(0, 19) + "Z"), "products", m, tx(e.get("note"))));
  }
  for(auto &l : ledgers) {
    long n = 0;
    for(auto &r : l.recs) {
      std::string event = tx(at(r, "event"));
      if(event == "cycle_ok" || event == "goal") continue;
      n++;
      int64_t when = at(r, "time") && at(r, "time")->truthy() ? parse_naive_et(at(r, "time")->pystr()) : now;
      const Obj *in = at(r, "intent");
      std::string pid = tx(at(r, "product"));
      if(pid.empty() && in && in->kind == Obj::DICT) pid = tx(in->get("product"));
      std::string cid = tx(at(r, "client_order_id"));
      if(cid.empty() && in && in->kind == Obj::DICT) cid = tx(in->get("client_order_id"));
      Obj detail = Obj::new_dict();
      for(auto &kv : r.dict) if(kv.first != "time" && kv.first != "event" && kv.first != "product") detail.set(kv.first, kv.second);
      std::string dj = sort_keys(detail).dumps();
      // [:2000] by characters
      size_t i = 0, k = 0;
      while(i < dj.size() && k < 2000) { unsigned char c = (unsigned char)dj[i]; i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; k++; }
      dj = dj.substr(0, std::min(i, dj.size()));
      const Obj *rs = at(r, "reason");
      ev.push_back(make("TraderEvent", root + ":trader:" + l.api + ":" + l.mode + ":" + std::to_string(n), root, when, "ledger",
                        {{"api", Obj::str(l.api)}, {"mode", Obj::str(l.mode)}, {"core", Obj::str(l.core)}, {"event_time", Obj::str(oca::clock::stamp(when))},
                         {"event", Obj::str(event)}, {"product_id", Obj::str(pid)}, {"client_order_id", Obj::str(cid)}, {"detail", Obj::str(dj)}},
                        l.mode + " " + event + " " + pid + " " + (rs && rs->truthy() ? rs->pystr() : "")));
    }
  }
  int64_t dnum = oca::clock::days_from_civil(std::stoi(day.substr(0, 4)), (unsigned)std::stoi(day.substr(5, 2)), (unsigned)std::stoi(day.substr(8, 2)));
  for(auto &m : managers) {
    for(auto &h : m.recs) {
      const Obj *st = at(h, "start");
      if(!st) continue;
      double start = st->num(), end = at(h, "end") ? at(h, "end")->num() : start;
      int64_t when = (int64_t)std::floor(start);
      if(oca::clock::oca_day(when) != dnum) continue;
      const Obj *rc = at(h, "rc");
      bool ok = rc && (rc->kind == Obj::INT) && (rc->i == 0 || rc->i == 2);
      std::string name = m.name, dotted = m.name;
      for(auto &c : dotted) if(c == '/') c = '.';
      char sb[32];
      snprintf(sb, sizeof(sb), "%.0f", start);
      std::string job = tx(at(h, "job"));
      double secs = oca::py::round(end - start, 2);
      char nb[64];
      snprintf(nb, sizeof(nb), "%.0f", end - start);
      ev.push_back(make("ServiceStatus", root + ":service:" + dotted + ":" + job + ":" + sb, root, when, "history.jsonl",
                        {{"service", Obj::str(name)}, {"event_time", Obj::str(oca::clock::stamp(when))}, {"job", Obj::str(job)},
                         {"state", Obj::str(ok ? "ok" : "failed")}, {"rc", rc ? *rc : Obj::none()}, {"seconds", Obj::number(secs)},
                         {"detail", Obj::str(at(h, "why") ? at(h, "why")->pystr() : "")}},
                        name + " " + job + " " + (ok ? "ok" : "failed") + " (rc " + pyval(rc) + ", " + nb + " s)"));
    }
  }
  std::vector<Obj> out;
  out.push_back(make("RealtimeDay", root, "", now, "oca_db", {{"day", Obj::str(day)}, {"events", Obj::integer((long long)ev.size())}},
                     std::to_string(ev.size()) + " realtime events on " + day + "."));
  out.insert(out.end(), ev.begin(), ev.end());
  return out;
}

}  // namespace feeds
}  // namespace ocadb

#endif  // __OCA_DB_FEEDS_MORE_H__
