// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/25/2026
// Date Last Modified: 11/25/2026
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
// records_model.h: the records behind the OCA journal, picks and news learning windows, read from the files OCA
// already writes (oca_public python/oca_monitor/records.py's twin; both windows' --dump text is equal):
//
//   journal   <root>/var/oca_db/learn/<day>.jsonl (TradeBook > Trade > Fill / Lesson) and var/oca_db/journal/<day>.jsonl
//             (JournalDay > Refusal / Missed / Scorecard / LossReview)
//   picks     <root>/screeners/cip/reports/cip_daytrade_top10.csv and cip_candidates.csv, today's ledger of the
//             trader's mode (what the trader did with each pick) and var/oca_news/<day>.jsonl (the coin's news)
//   learning  <root>/var/oca_news/learn/<day>.jsonl (each coin that moved 15% or more in a day) and
//             var/oca_news/<day>.jsonl (the news by source)
// Read only. Days are ET days; a missing day file is skipped. Money() is view_common's.
// ----------------------------------------------------------- //
#ifndef __OCAMON_RECORDS_MODEL_H__
#define __OCAMON_RECORDS_MODEL_H__

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "cockpit_model.h"

namespace ocamon {

std::string Money(double v, bool sign);

namespace records {

namespace ck = ocamon::cockpit;
using json = nlohmann::json;
using Rows = std::vector<std::vector<std::string>>;

inline std::string g10(double v) { char b[48]; snprintf(b, sizeof(b), "%.10g", v); return b; }

// a JSON value as table text: strings as they are, floats %.10g, lists joined with ", ", objects as JSON
inline std::string cell(const json &v) {
  if(v.is_null()) return "";
  if(v.is_boolean()) return v.get<bool>() ? "true" : "false";
  if(v.is_string()) return v.get<std::string>();
  if(v.is_number_float()) return g10(v.get<double>());
  if(v.is_number_unsigned()) return std::to_string(v.get<uint64_t>());
  if(v.is_number_integer()) return std::to_string(v.get<int64_t>());
  if(v.is_array()) {
    std::string s;
    for(size_t i = 0; i < v.size(); i++) s += (i ? ", " : "") + cell(v[i]);
    return s;
  }
  return v.dump();
}
inline std::string field(const json &j, const char *k) { return j.is_object() && j.contains(k) ? cell(j[k]) : ""; }
inline std::string pct(double f) { char b[48]; snprintf(b, sizeof(b), "%.2f%%", 100 * f); return b; }
inline std::string fmt2pct(double v) { char b[48]; snprintf(b, sizeof(b), "%.2f%%", v); return b; }

inline std::vector<json> lines_of(const std::string &path) {
  std::vector<json> out;
  std::stringstream ss(ck::read_text(path));
  std::string l;
  while(std::getline(ss, l)) {
    json j;
    try { j = ck::parse_line(l); } catch(...) { continue; }
    if(j.is_object()) out.push_back(j);
  }
  return out;
}

// the ET days from last_day back, oldest first
inline std::vector<std::string> day_list(const std::string &last_day, int days) {
  std::vector<std::string> out;
  int64_t d0 = oca::clock::days_from_civil(std::stoi(last_day.substr(0, 4)), (unsigned)std::stoi(last_day.substr(5, 2)),
                                           (unsigned)std::stoi(last_day.substr(8, 2)));
  for(int i = std::max(1, days) - 1; i >= 0; i--) {
    int y; unsigned m, d;
    oca::clock::civil_from_days(d0 - i, y, m, d);
    char b[16];
    snprintf(b, sizeof(b), "%04d-%02u-%02u", y, m, d);
    out.push_back(b);
  }
  return out;
}

inline std::string cls(const json &j) { return ck::str(j, "class"); }
inline std::string parent(const json &j) { return ck::str(j, "parent"); }
inline std::string eid(const json &j) { return ck::str(j, "event_id"); }

// ---- journal ----
struct Journal {
  Rows days, trades, fills, refusals, missed, losses;
  int n = 0, wins = 0;
  double net = 0, fees = 0;
};

inline Journal journal(const std::string &root, const std::string &mode, const std::string &last_day, int ndays = 7) {
  Journal J;
  for(auto &day : day_list(last_day, ndays)) {
    auto learn = lines_of(root + "/var/oca_db/learn/" + day + ".jsonl");
    auto jr = lines_of(root + "/var/oca_db/journal/" + day + ".jsonl");
    if(learn.empty() && jr.empty()) continue;
    std::set<std::string> books, tids, roots;
    for(auto &r : learn) if(cls(r) == "TradeBook" && ck::str(r, "mode") == mode) books.insert(eid(r));
    std::vector<json> trades;
    for(auto &r : learn) if(cls(r) == "Trade" && books.count(parent(r))) { trades.push_back(r); tids.insert(eid(r)); }
    std::map<std::string, json> lessons;
    for(auto &r : learn) if(cls(r) == "Lesson" && tids.count(parent(r))) lessons[parent(r)] = r;
    for(auto &r : jr) if(cls(r) == "JournalDay" && ck::str(r, "mode") == mode) roots.insert(eid(r));
    json score;
    for(auto &r : jr) if(cls(r) == "Scorecard" && roots.count(parent(r))) { score = r; break; }
    double day_net = 0, day_fees = 0;
    int day_wins = 0;
    for(auto &t : trades) {
      double net = ck::num(t, "net");
      day_net += net;
      day_fees += ck::num(t, "fees");
      day_wins += field(t, "result") == "Win";
      auto it = lessons.find(eid(t));
      J.trades.push_back({day, field(t, "product_id"), field(t, "entry"), field(t, "exit_mode"), field(t, "result"), Money(net, true),
                          pct(ck::num(t, "net_pct")), Money(ck::num(t, "fees"), false), Money(ck::num(t, "cost"), false), field(t, "avg_buy"),
                          field(t, "avg_sell"), field(t, "exits"), it == lessons.end() ? "" : field(it->second, "tags")});
    }
    for(auto &r : learn)
      if(cls(r) == "Fill" && tids.count(parent(r)))
        J.fills.push_back({day, field(r, "fill_time"), field(r, "product_id"), field(r, "side"), field(r, "leg"), field(r, "purpose"),
                           field(r, "filled_qty"), field(r, "filled_price"), field(r, "fee")});
    std::vector<json> refs;
    for(auto &r : jr) if(cls(r) == "Refusal" && roots.count(parent(r))) refs.push_back(r);
    std::stable_sort(refs.begin(), refs.end(), [](const json &a, const json &b) {
      return std::make_tuple(-ck::num(a, "count"), field(a, "reason"), field(a, "product_id")) <
             std::make_tuple(-ck::num(b, "count"), field(b, "reason"), field(b, "product_id"));
    });
    for(auto &r : refs) J.refusals.push_back({day, field(r, "product_id"), std::to_string((int)ck::num(r, "count")), field(r, "first_time"), field(r, "reason")});
    for(auto &r : jr) {
      if(!roots.count(parent(r))) continue;
      if(cls(r) == "Missed") {
        bool isnum = r.contains("net_pct") && r["net_pct"].is_number();
        J.missed.push_back({day, field(r, "product_id"), field(r, "outcome"), isnum ? pct(r["net_pct"].get<double>()) : "", field(r, "why_not")});
      } else if(cls(r) == "LossReview")
        J.losses.push_back({day, field(r, "product_id"), field(r, "side"), field(r, "entry_style"), field(r, "entry_time") + "-" + field(r, "exit_time"),
                            Money(ck::num(r, "net"), true), pct(ck::num(r, "net_pct")), field(r, "regime"), field(r, "causes")});
    }
    bool sc = !score.is_null();
    J.days.push_back({day, std::to_string(trades.size()), std::to_string(day_wins), Money(day_net, true), Money(day_fees, false),
                      sc ? field(score, "refused") : "", sc ? field(score, "missed_wins") : "",
                      sc ? field(score, "picks") + " / " + field(score, "picks_won") : ""});
    J.n += (int)trades.size();
    J.wins += day_wins;
    J.net += day_net;
    J.fees += day_fees;
  }
  return J;
}

struct Spec { std::string name; std::vector<std::pair<std::string, int>> cols; Rows Journal::*j = nullptr; };

inline std::string journal_head(const std::string &root, const std::string &mode, const std::vector<std::string> &days, const Journal &J) {
  char b[160];
  snprintf(b, sizeof(b), ": %d trades (%d won), net ", J.n, J.wins);
  char c[200];
  snprintf(c, sizeof(c), "; %zu refusals, %zu missed wins, %zu loss reviews", J.refusals.size(), J.missed.size(), J.losses.size());
  return "OCA journal " + root + " " + mode + " " + days.front() + ".." + days.back() + b + Money(J.net, true) + ", fees " + Money(J.fees, false) + c;
}

// ---- picks ----
struct Picks {
  Rows picks, news;
  std::string list_day;
  size_t candidates = 0;
};

inline std::map<std::string, std::string> verdicts(const std::string &root, const std::string &mode, const std::string &day) {
  std::map<std::string, std::string> out;
  for(auto &e : lines_of(root + "/trading/coinbase/" + mode + "/" + day + ".jsonl")) {
    std::string ev = ck::str(e, "event");
    if(ev == "placed" || ev == "previewed") {
      const json &it = e.contains("intent") && e["intent"].is_object() ? e["intent"] : e;
      if(ck::str(it, "side") == "BUY") out[ck::str(it, "product")] = "placed";
    } else if(ev == "refused") {
      std::string p = ck::str(e, "product");
      if(out[p] != "placed") out[p] = "refused: " + ck::str(e, "reason");
    }
  }
  json acct = ck::read_json(root + "/trading/coinbase/" + mode + "/account.json");
  if(acct.is_object() && acct.contains("positions") && acct["positions"].is_object())
    for(auto &kv : acct["positions"].items()) {
      double q = kv.value().is_number() ? kv.value().get<double>() : ck::num(kv.value(), "qty");
      if(q > 0) out[kv.key()] = "held";
    }
  return out;
}

inline bool has_product(const json &n, const std::string &c) {
  if(!n.contains("products") || !n["products"].is_array()) return false;
  for(auto &p : n["products"]) if(p.is_string() && p.get<std::string>() == c) return true;
  return false;
}

inline Picks picks(const std::string &root, const std::string &mode, const std::string &day) {
  Picks P;
  auto rows = ck::read_csv(root + "/screeners/cip/reports/cip_daytrade_top10.csv");
  P.candidates = ck::read_csv(root + "/screeners/cip/reports/cip_candidates.csv").size();
  auto verdict = verdicts(root, mode, day);
  auto news = lines_of(root + "/var/oca_news/" + day + ".jsonl");
  std::reverse(news.begin(), news.end());
  std::vector<std::string> coins;
  for(auto &r : rows) {
    auto g = [&](const char *k) { auto it = r.find(k); return it == r.end() ? std::string() : it->second; };
    std::string c = g("Product");
    coins.push_back(c);
    std::map<std::string, int> tones;
    int mine = 0;
    for(auto &n : news) if(has_product(n, c)) { mine++; std::string t = field(n, "tone"); tones[t.empty() ? "-" : t]++; }
    if(P.list_day.empty()) P.list_day = g("Trading_Day");
    std::string nt = "0";
    if(mine) {
      nt = std::to_string(mine) + " (";
      bool first = true;
      for(auto &kv : tones) { nt += (first ? "" : ", ") + kv.first + " " + std::to_string(kv.second); first = false; }
      nt += ")";
    }
    auto v = verdict.find(c);
    P.picks.push_back({g("DT_Rank"), c, g("Day_Trade_Score"), g("Entry_Style"), g("Buy_Start"), g("Stop_Exit"), g("Sell_Target_1"),
                       g("Reward_Risk"), g("Peak_State"), g("Warnings"), v == verdict.end() || v->second.empty() ? "-" : v->second, nt});
  }
  for(auto &n : news)
    for(auto &c : coins)
      if(has_product(n, c))
        P.news.push_back({c, field(n, "time"), field(n, "source"), field(n, "tone"), field(n, "weight"), field(n, "title")});
  return P;
}

inline std::string picks_head(const std::string &root, const std::string &mode, const std::string &day, const Picks &P) {
  char b[160];
  snprintf(b, sizeof(b), ", %zu picks of %zu candidates, %zu headlines on the picks", P.picks.size(), P.candidates, P.news.size());
  return "OCA picks " + root + " " + mode + " " + day + ": list of " + (P.list_day.empty() ? "-" : P.list_day) + b;
}

// ---- news learning ----
inline const std::set<std::string> &stop_words() {
  static const std::set<std::string> s = {
      "about", "above", "after", "again", "against", "amid", "among", "from", "have", "into", "more", "most", "over", "than", "that", "their",
      "them", "then", "there", "these", "they", "this", "those", "through", "under", "until", "very", "what", "when", "where", "which", "while",
      "with", "would", "will", "your", "just", "also", "been", "being", "both", "each", "here", "like", "only", "other", "same", "some", "such",
      "were", "said", "says", "could", "should", "price", "prices", "crypto", "token", "tokens", "coin", "coins", "market", "markets", "today",
      "week", "news"};
  return s;
}

// the words of a title: lower case runs of [a-z0-9] from their first letter, 4 characters or more (records.py WORD_RE)
inline std::set<std::string> words_of(const std::string &title) {
  std::set<std::string> out;
  std::string t = title;
  for(auto &ch : t) if(ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
  size_t i = 0;
  while(i < t.size()) {
    auto alnum = [&](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    if(!alnum(t[i])) { i++; continue; }
    size_t j = i;
    while(j < t.size() && alnum(t[j])) j++;
    size_t p = i;
    while(p < j && !(t[p] >= 'a' && t[p] <= 'z')) p++;
    if(p < j && j - p >= 4) {
      std::string w = t.substr(p, j - p);
      if(!stop_words().count(w)) out.insert(w);
    }
    i = j;
  }
  return out;
}

struct Learning {
  Rows days, cases, catalysts, phrases, sources;
  int n = 0, runners = 0, dumps = 0, caught = 0;
};

inline std::vector<std::string> strings_of(const json &c, const char *k) {
  std::vector<std::string> out;
  if(c.contains(k) && c[k].is_array()) for(auto &x : c[k]) if(x.is_string()) out.push_back(x.get<std::string>());
  return out;
}

// why the news stack did not see a move coming ("" when it did)
inline std::string miss(const json &c) {
  if(ck::num(c, "items_before") <= 0) return "no news before";
  std::string want = field(c, "direction") == "runner" ? "bullish" : "bearish";
  bool any = c.contains("tones") && c["tones"].is_array() && !c["tones"].empty();
  for(auto &t : strings_of(c, "tones")) if(t == want) return "";
  return any ? "news, wrong tone" : "news, no tone";
}

inline Learning learning(const std::string &root, const std::string &last_day, int ndays = 7) {
  Learning L;
  struct Acc { int n = 0, run = 0, dump = 0; double move = 0; };
  std::map<std::pair<std::string, std::string>, Acc> cat;
  std::map<std::string, Acc> words;
  std::map<std::string, std::pair<int, int>> src;
  for(auto &day : day_list(last_day, ndays)) {
    auto cases = lines_of(root + "/var/oca_news/learn/" + day + ".jsonl");
    auto items = lines_of(root + "/var/oca_news/" + day + ".jsonl");
    std::set<std::string> movers;
    for(auto &c : cases) movers.insert(field(c, "product_id"));
    for(auto &n : items) {
      std::string s = field(n, "source");
      auto &v = src[s.empty() ? "-" : s];
      v.first++;
      bool on = false;
      if(n.contains("products") && n["products"].is_array())
        for(auto &p : n["products"]) if(p.is_string() && movers.count(p.get<std::string>())) on = true;
      v.second += on;
    }
    if(cases.empty() && items.empty()) continue;
    std::stable_sort(cases.begin(), cases.end(), [](const json &a, const json &b) {
      double x = -std::fabs(ck::num(a, "move_pct")), y = -std::fabs(ck::num(b, "move_pct"));
      return x != y ? x < y : field(a, "product_id") < field(b, "product_id");
    });
    int r = 0, caught = 0;
    for(auto &c : cases) { r += field(c, "direction") == "runner"; caught += miss(c).empty(); }
    L.days.push_back({day, std::to_string(cases.size()), std::to_string(r), std::to_string(cases.size() - r), std::to_string(caught), std::to_string(items.size())});
    L.n += (int)cases.size();
    L.runners += r;
    L.dumps += (int)cases.size() - r;
    L.caught += caught;
    for(auto &c : cases) {
      std::string why = miss(c);
      double mv = ck::num(c, "move_pct");
      L.cases.push_back({day, field(c, "product_id"), field(c, "direction"), fmt2pct(mv), field(c, "items_before"), field(c, "tones"),
                         field(c, "tags"), field(c, "first_item_time"), why.empty() ? "yes" : "no", why});
      bool runner = field(c, "direction") == "runner";
      std::set<std::pair<std::string, std::string>> keys;
      for(auto &t : strings_of(c, "tags")) keys.insert({"tag", t});
      for(auto &t : strings_of(c, "tones")) keys.insert({"tone", t});
      keys.insert({"news before", ck::num(c, "items_before") > 0 ? "yes" : "no"});
      for(auto &k : keys) { auto &v = cat[k]; v.n++; (runner ? v.run : v.dump)++; v.move += mv; }
      std::set<std::string> seen;
      for(auto &t : strings_of(c, "titles")) for(auto &w : words_of(t)) seen.insert(w);
      for(auto &w : seen) { auto &v = words[w]; v.n++; (runner ? v.run : v.dump)++; v.move += mv; }
    }
  }
  for(auto &kv : cat)
    L.catalysts.push_back({kv.first.first, kv.first.second, std::to_string(kv.second.n), std::to_string(kv.second.run), std::to_string(kv.second.dump),
                           fmt2pct(kv.second.move / kv.second.n)});
  std::vector<std::string> ws;
  for(auto &kv : words) ws.push_back(kv.first);
  std::stable_sort(ws.begin(), ws.end(), [&](const std::string &a, const std::string &b) {
    return words[a].n != words[b].n ? words[a].n > words[b].n : a < b;
  });
  for(size_t i = 0; i < ws.size() && i < 40; i++) {
    auto &v = words[ws[i]];
    L.phrases.push_back({ws[i], std::to_string(v.n), std::to_string(v.run), std::to_string(v.dump), fmt2pct(v.move / v.n)});
  }
  std::vector<std::string> ss;
  for(auto &kv : src) ss.push_back(kv.first);
  std::stable_sort(ss.begin(), ss.end(), [&](const std::string &a, const std::string &b) {
    return src[a].first != src[b].first ? src[a].first > src[b].first : a < b;
  });
  for(auto &s : ss) {
    char b[32];
    snprintf(b, sizeof(b), "%.1f%%", src[s].first ? 100.0 * src[s].second / src[s].first : 0.0);
    L.sources.push_back({s, std::to_string(src[s].first), std::to_string(src[s].second), b});
  }
  return L;
}

inline std::string learning_head(const std::string &root, const std::vector<std::string> &days, const Learning &L) {
  char b[200];
  snprintf(b, sizeof(b), ": %d moves of 15%% or more (%d runners, %d dumps), %d caught by the news", L.n, L.runners, L.dumps, L.caught);
  return "OCA news learning " + root + " " + days.front() + ".." + days.back() + b;
}

// ---- the tables of each window (the --dump and the tabs) ----
struct Table { std::string name; std::vector<std::pair<std::string, int>> cols; const Rows *rows; };

inline std::vector<Table> journal_tables(const Journal &J) {
  return {{"Days", {{"Day", 95}, {"Trades", 60}, {"Wins", 50}, {"Net", 100}, {"Fees", 90}, {"Refused", 70}, {"Missed wins", 90}, {"Picks / won", 90}}, &J.days},
          {"Trades", {{"Day", 95}, {"Coin", 110}, {"Entry", 90}, {"Exit mode", 90}, {"Result", 60}, {"Net", 90}, {"Net %", 70}, {"Fees", 80}, {"Cost", 100},
                      {"Avg buy", 100}, {"Avg sell", 100}, {"Exits", 160}, {"Lesson", 240}}, &J.trades},
          {"Fills", {{"Day", 95}, {"Time", 150}, {"Coin", 110}, {"Side", 60}, {"Leg", 60}, {"Purpose", 80}, {"Qty", 110}, {"Price", 100}, {"Fee", 80}}, &J.fills},
          {"Refusals", {{"Day", 95}, {"Coin", 110}, {"Times", 60}, {"First", 150}, {"Reason", 600}}, &J.refusals},
          {"Missed wins", {{"Day", 95}, {"Coin", 110}, {"Outcome", 90}, {"Net %", 70}, {"Why not traded", 600}}, &J.missed},
          {"Loss reviews", {{"Day", 95}, {"Coin", 110}, {"Side", 60}, {"Entry", 90}, {"Held", 140}, {"Net", 90}, {"Net %", 70}, {"Regime", 70},
                            {"Likely causes", 700}}, &J.losses}};
}
inline std::vector<Table> picks_tables(const Picks &P) {
  return {{"Picks", {{"Rank", 50}, {"Coin", 110}, {"Score", 60}, {"Entry style", 90}, {"Buy start", 100}, {"Stop", 100}, {"Target 1", 100}, {"R:R", 60},
                     {"Peak", 90}, {"Warnings", 260}, {"Trader", 300}, {"News", 160}}, &P.picks},
          {"Headlines", {{"Coin", 110}, {"Time", 170}, {"Source", 120}, {"Tone", 70}, {"Weight", 60}, {"Title", 800}}, &P.news}};
}
inline std::vector<Table> learning_tables(const Learning &L) {
  return {{"Days", {{"Day", 95}, {"Moves", 60}, {"Runners", 70}, {"Dumps", 60}, {"Caught", 60}, {"News items", 80}}, &L.days},
          {"Moves", {{"Day", 95}, {"Coin", 120}, {"Direction", 70}, {"Move", 70}, {"Items before", 90}, {"Tones", 140}, {"Tags", 200},
                     {"First item", 170}, {"Caught", 60}, {"Why missed", 160}}, &L.cases},
          {"Catalysts", {{"By", 90}, {"Which", 160}, {"Moves", 60}, {"Runners", 70}, {"Dumps", 60}, {"Mean move", 80}}, &L.catalysts},
          {"Phrases", {{"Word", 160}, {"Moves", 60}, {"Runners", 70}, {"Dumps", 60}, {"Mean move", 80}}, &L.phrases},
          {"Sources", {{"Source", 160}, {"Items", 70}, {"On movers", 80}, {"Rate", 70}}, &L.sources}};
}

inline std::string tables_text(const std::string &head, const std::vector<Table> &ts, size_t most = 60) {
  std::string out = head + "\n";
  for(auto &t : ts) {
    out += "\n== " + t.name + " (" + std::to_string(t.rows->size()) + ")\n";
    for(auto &c : t.cols) out += c.first + " | ";
    out += "\n";
    for(size_t i = 0; i < t.rows->size() && i < most; i++) {
      for(auto &f : (*t.rows)[i]) out += f + " | ";
      out += "\n";
    }
  }
  return out;
}

}  // namespace records
}  // namespace ocamon

#endif  // __OCAMON_RECORDS_MODEL_H__
