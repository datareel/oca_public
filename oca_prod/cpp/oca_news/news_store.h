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
// news_store.h: OCA crypto news (oca_public python/oca_news + oca_db/feeds/news.py's twin): headline ratings (the
// words a headline uses -> a tone and a weight, with the words that set it), the headline -> Coinbase coin match, the
// store $OCA_DATA/var/oca_news/<day>.jsonl (each headline once, by id), the 24 hour hot list, the news learning cases
// (coins that moved 15% in 24 hours and the news before them) and the News / News learning DB feeds. Rule based: it
// measures past cases, it does not predict. Headlines and links only. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_NEWS_NEWS_STORE_H__
#define __OCA_NEWS_NEWS_STORE_H__

#include <dirent.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "feeds.h"
#include "news.h"
#include "oca_clock.h"
#include "py_fmt.h"
#include "pyobj.h"

namespace oca {
namespace newsdb {

namespace nfs = std::filesystem;
using py::Obj;

inline std::string lower(std::string s) { for(auto &c : s) c = (char)tolower((unsigned char)c); return s; }
inline std::string upper(std::string s) { for(auto &c : s) c = (char)toupper((unsigned char)c); return s; }

// ---- rating.py ----
struct Rule { const char *tone; int weight; const char *tag; std::regex re; };
inline const std::vector<Rule> &RULES() {
  static const std::vector<Rule> r = [] {
    std::vector<std::tuple<const char *, int, const char *, const char *>> d = {
        {"bearish", 3, "hack", R"(\b(hack(ed|er|ers)?|exploit(ed)?|drain(ed)?|stolen|breach)\b)"},
        {"bearish", 3, "delisting", R"(\b(delist(s|ed|ing)?|suspend(s|ed)? trading|halts? trading)\b)"},
        {"bearish", 3, "insolvency", R"(\b(insolven\w*|bankrupt\w*|liquidat(ion|ed) of the firm|collapse[sd]?)\b)"},
        {"bearish", 2, "legal", R"(\b(sec (sues|charges|lawsuit)|lawsuit|indict\w*|fraud|probe|subpoena|fine[sd])\b)"},
        // a withdrawal / deposit halt is a solvency signal (weight 3); slide / drop / sink / dive are sell-off words (sim 12/23)
        {"bearish", 3, "outage", R"(\b(halt(s|ed|ing)?|paus(e|es|ed|ing)|suspend(s|ed|ing)?|freez(e|es|ing)|froze|frozen) (all |customer |user )?(withdrawals?|deposits?)\b)"},
        {"bearish", 2, "outage", R"(\b(outage|degraded|delayed (withdrawals|deposits)|down for|investigating)\b)"},
        {"bearish", 2, "selloff", R"(\b(plunge[sd]?|crash(es|ed)?|tumble[sd]?|slump\w*|sell-?off|liquidations?|slide[sd]?|slid|drop(s|ped)?(?! (support|plans?|bids?|lawsuits?|suits?|cases?|charges|its|the))|sinks?|sank|dive[sd]?|dove)\b)"},
        {"bearish", 1, "unlock", R"(\b(token unlock|unlocks?)\b)"},
        {"bullish", 3, "listing", R"(\b(lists?|listed|listing|adds?) (on|to) coinbase\b|\bcoinbase (lists|adds)\b)"},
        {"bullish", 3, "etf", R"(\b(etf (approv\w*|launch\w*|inflows?)|approves? .*etf)\b)"},
        {"bullish", 2, "adoption", R"(\b(partnership|partners with|integrat\w*|adopt\w*|treasury (buy|purchase)\w*)\b)"},
        {"bullish", 2, "rally", R"(\b(surge[sd]?|soar(s|ed)?|rall(y|ies|ied)|jump(s|ed)?|record high|all-time high)\b)"},
        {"bullish", 1, "upgrade", R"(\b(upgrade|mainnet|launch(es|ed)?)\b)"}};
    std::vector<Rule> out;
    for(auto &x : d) out.push_back({std::get<0>(x), std::get<1>(x), std::get<2>(x), std::regex(std::get<3>(x))});
    return out;
  }();
  return r;
}

struct Rating { std::string tone; int weight; std::vector<std::string> tags; };

inline Rating rate(const std::string &title, const std::string &kind = "news") {
  std::string t = lower(title);
  std::vector<std::tuple<std::string, int, std::string>> hits;
  for(auto &r : RULES()) if(std::regex_search(t, r.re)) hits.push_back({r.tone, r.weight, r.tag});
  if(kind == "status") {
    static const std::regex resolved(R"(:\s*(resolved|completed|postmortem)$)", std::regex::icase);
    if(std::regex_search(title, resolved)) return {"neutral", 1, {"outage_resolved"}};
    hits.push_back({"bearish", 2, "outage"});
  }
  if(hits.empty()) return {"neutral", 0, {}};
  int bear = 0, bull = 0;
  std::set<std::string> tags;
  for(auto &h : hits) {
    if(std::get<0>(h) == "bearish") bear = std::max(bear, std::get<1>(h)); else bull = std::max(bull, std::get<1>(h));
    tags.insert(std::get<2>(h));
  }
  return {bear >= bull ? "bearish" : "bullish", std::max(bear, bull), std::vector<std::string>(tags.begin(), tags.end())};
}

// ---- match.py ----
inline const std::set<std::string> &COMMON_WORDS() {
  static const std::set<std::string> s = {
      "near", "flow", "gas", "graph", "one", "cash", "band", "mask", "fun", "rare", "super", "blur", "core", "safe", "just", "ankr",
      "ocean", "sand", "gala", "ape", "pepe", "bonk", "move", "sei", "sui", "ondo", "pump", "trump", "hype", "zora", "light", "ice",
      "act", "ai", "arb", "op", "link", "dot", "atom", "ray", "well", "pro", "amp", "vvv", "mon", "xpl", "zro", "ena", "eigen",
      "aero", "wif", "popcat", "access", "stacks", "render", "story", "kite", "wild", "echo", "aria", "swell", "spell", "magic",
      "maple", "harvest", "origin", "power", "radiant", "shadow", "spark", "storm", "synapse", "velo", "zero", "alpha", "degen",
      "meme", "turbo", "moca", "trust", "coin", "token", "chain", "protocol", "network", "finance", "dollar", "fight", "fed",
      "gold", "world", "open", "base", "bank"};
  return s;
}

struct Index {
  std::map<std::string, std::string> symbol;                 // SYM -> pid
  std::vector<std::pair<std::string, std::string>> names;    // lower name -> pid, in dict order
  std::map<std::string, std::string> name;
  void add_name(const std::string &n, const std::string &pid) {
    if(name.count(n)) return;
    name[n] = pid;
    names.push_back({n, pid});
  }
};

inline Index index(const std::vector<py::Row> &products) {
  Index idx;
  static const std::vector<std::pair<std::string, std::string>> aliases = {
      {"bitcoin", "BTC-USD"}, {"ether", "ETH-USD"}, {"ethereum", "ETH-USD"}, {"solana", "SOL-USD"}, {"ripple", "XRP-USD"},
      {"dogecoin", "DOGE-USD"}, {"cardano", "ADA-USD"}, {"avalanche", "AVAX-USD"}, {"chainlink", "LINK-USD"},
      {"polkadot", "DOT-USD"}, {"litecoin", "LTC-USD"}, {"polygon", "POL-USD"}, {"tether", "USDT-USD"}};
  for(auto &a : aliases) idx.add_name(a.first, a.second);
  for(auto &p : products) {
    std::string pid = p.s("product_id"), s = upper(p.s("symbol")), n = news::strip(p.s("name"));
    if(pid.empty() || s.empty()) continue;
    if(!idx.symbol.count(s)) idx.symbol[s] = pid;
    if(!n.empty() && n.size() > 3 && !COMMON_WORDS().count(lower(n))) idx.add_name(lower(n), pid);
  }
  return idx;
}

inline bool py_isupper(const std::string &w) {
  bool cased = false;
  for(char c : w) { if(islower((unsigned char)c)) return false; if(isupper((unsigned char)c)) cased = true; }
  return cased;
}
inline std::string strip_chars(const std::string &s, const std::string &chars) {
  size_t a = s.find_first_not_of(chars);
  if(a == std::string::npos) return "";
  size_t b = s.find_last_not_of(chars);
  return s.substr(a, b - a + 1);
}
inline std::string regex_escape(const std::string &s) {
  std::string o;
  for(char c : s) { if(!isalnum((unsigned char)c) && c != '_' && (unsigned char)c < 128) o += '\\'; o += c; }
  return o;
}

// The product ids a headline names, in the order they appear (each once)
inline std::vector<std::string> coins(const std::string &title, const Index &idx) {
  std::vector<std::string> found;
  static const std::regex tokre(R"(\$?\(?\b[A-Za-z][A-Za-z0-9]{1,14}\b\)?)");
  for(auto it = std::sregex_iterator(title.begin(), title.end(), tokre); it != std::sregex_iterator(); ++it) {
    std::string tok = it->str(0), word = strip_chars(tok, "$()");
    bool marked = tok[0] == '$' || (tok[0] == '(' && tok.back() == ')');
    std::string pid;
    if(py_isupper(word) && idx.symbol.count(word)) {
      if((word.size() > 2 && !COMMON_WORDS().count(lower(word))) || marked) pid = idx.symbol.at(word);
    }
    if(pid.empty()) { auto n = idx.name.find(lower(word)); if(n != idx.name.end()) pid = n->second; }
    if(!pid.empty() && std::find(found.begin(), found.end(), pid) == found.end()) found.push_back(pid);
  }
  for(auto &ph : idx.names) {
    if(ph.first.find(' ') == std::string::npos || COMMON_WORDS().count(ph.first)) continue;
    std::regex re("\\b" + regex_escape(ph.first) + "\\b", std::regex::icase);
    if(std::regex_search(title, re) && std::find(found.begin(), found.end(), ph.second) == found.end()) found.push_back(ph.second);
  }
  return found;
}

// ---- store.py ----
struct Store {
  std::string root;                      // $OCA_DATA/var/oca_news
  explicit Store(const std::string &var) : root(var + "/oca_news") {}
  std::string day_file(const std::string &day) const { return root + "/" + day + ".jsonl"; }
  std::vector<Obj> read_day(const std::string &day) const {
    std::vector<Obj> out;
    std::ifstream in(day_file(day));
    std::string line;
    while(std::getline(in, line)) if(line.find_first_not_of(" \t\r") != std::string::npos) out.push_back(py::loads(line));
    return out;
  }
};

inline int64_t parse_z(const std::string &ts) { return records::parse_utc(ts); }   // YYYY-MM-DDTHH:MM:SSZ

inline Obj strings(const std::vector<std::string> &v) { Obj o = Obj::new_list(); for(auto &x : v) o.push(Obj::str(x)); return o; }

inline Obj enrich(const Obj &it, const Index &idx) {
  std::string kind = it.get("kind") ? it.get("kind")->text() : "news";
  Rating r = rate(it.get("title")->text(), kind.empty() ? "news" : kind);
  std::vector<std::string> names = coins(it.get("title")->text(), idx);
  auto add = [&](const std::string &sym) {
    auto p = idx.symbol.find(upper(sym));
    if(p != idx.symbol.end() && std::find(names.begin(), names.end(), p->second) == names.end()) names.push_back(p->second);
  };
  if(const Obj *c = it.get("coins")) for(auto &x : c->list) add(x.pystr());
  if(const Obj *e = it.get("extra")) if(const Obj *comps = e->get("components")) for(auto &x : comps->list) add(news::strip(x.pystr()));
  Obj out = Obj::new_dict();
  for(const char *k : {"id", "source", "kind", "time", "title", "url"}) { const Obj *v = it.get(k); out.set(k, v ? *v : Obj::none()); }
  out.set("products", strings(names)); out.set("tone", Obj::str(r.tone)); out.set("weight", Obj::integer(r.weight)); out.set("tags", strings(r.tags));
  return out;
}

// Rate, match and store new headlines; returns the rows written
inline std::vector<Obj> add(const Store &st, std::vector<Obj> items, const Index &idx, int64_t now) {
  std::vector<std::pair<std::string, std::vector<Obj>>> by_day;   // first-seen day order
  for(auto &it : items) {
    const Obj *t = it.get("time");
    int64_t when = t && !t->text().empty() ? parse_z(t->text()) : now;
    if(!t || t->text().empty()) it.set("time", Obj::str(news::iso_utc(when)));
    std::string day = clock::day_string(clock::oca_day(when));
    auto f = std::find_if(by_day.begin(), by_day.end(), [&](const std::pair<std::string, std::vector<Obj>> &x) { return x.first == day; });
    if(f == by_day.end()) by_day.push_back({day, {it}}); else f->second.push_back(it);
  }
  std::vector<Obj> written;
  for(auto &d : by_day) {
    std::set<std::string> seen;
    for(auto &r : st.read_day(d.first)) seen.insert(r.get("id")->text());
    std::vector<Obj> fresh;
    for(auto &it : d.second) {
      std::string id = it.get("id")->text();
      if(seen.count(id)) continue;
      seen.insert(id);
      fresh.push_back(enrich(it, idx));
    }
    if(!fresh.empty()) {
      nfs::create_directories(st.root);
      std::ofstream f(st.day_file(d.first), std::ios::app | std::ios::binary);
      for(auto &r : fresh) f << r.dumps() << "\n";
      written.insert(written.end(), fresh.begin(), fresh.end());
    }
  }
  return written;
}

inline std::vector<Obj> recent(const Store &st, int64_t now, int hours = 24) {
  int64_t lo = now - (int64_t)hours * 3600;
  std::vector<Obj> out;
  for(int64_t d = clock::oca_day(lo); d <= clock::oca_day(now); d++)
    for(auto &r : st.read_day(clock::day_string(d))) {
      const Obj *t = r.get("time");
      if(!t || t->text().empty()) continue;
      int64_t x = parse_z(t->text());
      if(lo <= x && x <= now) out.push_back(r);
    }
  std::stable_sort(out.begin(), out.end(), [](const Obj &a, const Obj &b) { return a.get("time")->text() < b.get("time")->text(); });
  return out;
}

// breaking(st, now, minutes, alerted): the strong headlines (weight 2+) of the last `minutes`, newest last, each with
// market_wide (BTC matched, a Coinbase status notice, or a sell-off headline with no coin); `fresh_alerts` = the
// bearish ones not in `alerted` that name a coin with weight 3 (hack, delisting, insolvency), come from Coinbase status,
// or name no coin with weight 3 outage / insolvency words (an exchange halting withdrawals, sim 12/23) (owner 11/23: "The news should be reviewed at all times looking for breaking stories")
inline Obj breaking(const Store &st, int64_t now, long long minutes, const std::vector<std::string> &alerted, std::vector<Obj> &fresh_alerts) {
  Obj items = Obj::new_list();
  int64_t lo = now - minutes * 60;
  for(auto &r : recent(st, now, 24)) {
    if(parse_z(r.get("time")->text()) < lo) continue;
    const Obj *w = r.get("weight");
    if(!w || w->num() < 2) continue;
    const Obj *pr = r.get("products"), *tg = r.get("tags");
    bool coins = pr && pr->kind == Obj::LIST && !pr->list.empty(), btc = false, selloff = false, venue_tag = false;
    if(coins) for(auto &p : pr->list) if(p.text() == "BTC-USD") btc = true;
    if(tg && tg->kind == Obj::LIST) for(auto &t : tg->list) {
      if(t.text() == "selloff") selloff = true;
      if(t.text() == "outage" || t.text() == "insolvency") venue_tag = true;
    }
    bool cb = r.get("source") && r.get("source")->text() == "coinbase_status";
    bool bearish = r.get("tone") && r.get("tone")->text() == "bearish";
    // an exchange halting withdrawals or going under names no coin and moves them all (sim 12/23)
    bool venue = !coins && w->num() >= 3 && bearish && venue_tag;
    bool wide = btc || cb || (!coins && selloff) || venue;
    Obj o = Obj::new_dict();
    for(const char *k : {"id", "time", "source", "title", "url", "tone", "weight", "tags", "products"}) o.set(k, r.get(k) ? *r.get(k) : Obj::none());
    o.set("market_wide", Obj::boolean(wide));
    items.push(o);
    std::string id = r.get("id") ? r.get("id")->text() : "";
    if(bearish && ((coins && w->num() >= 3) || cb || venue) && std::find(alerted.begin(), alerted.end(), id) == alerted.end())
      fresh_alerts.push_back(o);
  }
  return items;
}

struct Hot { long long items = 0, bearish = 0, bullish = 0, net = 0; std::set<std::string> tags; std::string last_title, last_time; };

inline std::vector<std::pair<std::string, Hot>> hot(const Store &st, int64_t now, int hours = 24) {
  std::map<std::string, Hot> m;
  for(auto &r : recent(st, now, hours)) {
    const Obj *ps = r.get("products");
    if(!ps) continue;
    for(auto &p : ps->list) {
      Hot &h = m[p.text()];
      h.items++;
      std::string tone = r.get("tone")->text();
      int sign = tone == "bearish" ? -1 : tone == "bullish" ? 1 : 0;
      if(sign < 0) h.bearish++; else if(sign > 0) h.bullish++;
      const Obj *w = r.get("weight");
      h.net += sign * (w && w->kind == Obj::INT ? w->i : 0);
      if(const Obj *tg = r.get("tags")) for(auto &t : tg->list) h.tags.insert(t.text());
      h.last_title = r.get("title")->text(); h.last_time = r.get("time")->text();
    }
  }
  std::vector<std::pair<std::string, Hot>> out(m.begin(), m.end());
  std::stable_sort(out.begin(), out.end(), [](const std::pair<std::string, Hot> &a, const std::pair<std::string, Hot> &b) {
    return a.second.items != b.second.items ? a.second.items > b.second.items : a.first < b.first;
  });
  return out;
}

// ---- learn.py ----
static const double MOVE = 15.0;

inline std::vector<Obj> cases(const Store &st, const std::vector<py::Row> &products, int64_t now, double move = MOVE) {
  std::vector<Obj> news = recent(st, now, 24), out;
  for(auto &p : products) {
    const py::Value *v = p.get("change_24h_pct");
    if(!v || v->kind == py::Value::NUL) continue;
    double ch = v->as_float();
    if(ch != ch || std::fabs(ch) < move) continue;
    std::string pid = p.s("product_id");
    std::vector<const Obj *> before;
    for(auto &r : news) if(const Obj *ps = r.get("products")) for(auto &x : ps->list) if(x.text() == pid) { before.push_back(&r); break; }
    Obj c = Obj::new_dict();
    c.set("product_id", Obj::str(pid)); c.set("day", Obj::str(clock::day_string(clock::oca_day(now))));
    c.set("move_pct", Obj::number(py::round(ch, 2))); c.set("direction", Obj::str(ch > 0 ? "runner" : "dump"));
    c.set("items_before", Obj::integer((long long)before.size()));
    Obj tones = Obj::new_list(), titles = Obj::new_list();
    std::set<std::string> tags;
    for(auto *r : before) { tones.push(*r->get("tone")); if(const Obj *tg = r->get("tags")) for(auto &t : tg->list) tags.insert(t.text()); }
    for(size_t i = before.size() > 5 ? before.size() - 5 : 0; i < before.size(); i++) titles.push(*before[i]->get("title"));
    c.set("tones", tones); c.set("tags", strings(std::vector<std::string>(tags.begin(), tags.end()))); c.set("titles", titles);
    c.set("first_item_time", before.empty() ? Obj::str("") : *before[0]->get("time"));
    out.push_back(c);
  }
  return out;
}

inline std::vector<Obj> read_lines(const std::string &path) {
  std::vector<Obj> out;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) if(line.find_first_not_of(" \t\r") != std::string::npos) out.push_back(py::loads(line));
  return out;
}

// Append the new cases (one per coin per day) to var/oca_news/learn/<day>.jsonl
inline std::vector<Obj> save_cases(const Store &st, const std::vector<Obj> &found, int64_t now, std::string &path) {
  path = st.root + "/learn/" + clock::day_string(clock::oca_day(now)) + ".jsonl";
  std::set<std::string> have;
  for(auto &r : read_lines(path)) have.insert(r.get("product_id")->text());
  std::vector<Obj> fresh;
  for(auto &c : found) if(!have.count(c.get("product_id")->text())) fresh.push_back(c);
  if(!fresh.empty()) {
    nfs::create_directories(nfs::path(path).parent_path());
    std::ofstream f(path, std::ios::app | std::ios::binary);
    for(auto &c : fresh) f << c.dumps() << "\n";
  }
  return fresh;
}

inline Obj summary(const Store &st, int days = 30) {
  std::string root = st.root + "/learn";
  std::vector<std::string> names;
  if(DIR *d = opendir(root.c_str())) { while(dirent *e = readdir(d)) { std::string n = e->d_name; if(n != "." && n != "..") names.push_back(n); } closedir(d); }
  std::sort(names.begin(), names.end());
  if(names.size() > (size_t)days) names.erase(names.begin(), names.end() - days);
  std::vector<Obj> rows;
  for(auto &n : names) { auto r = read_lines(root + "/" + n); rows.insert(rows.end(), r.begin(), r.end()); }
  Obj out = Obj::new_dict();
  long long with = 0;
  Obj by = Obj::new_dict();
  for(auto &r : rows) {
    if(r.get("items_before")->truthy()) with++;
    std::vector<std::string> tags;
    for(auto &t : r.get("tags")->list) tags.push_back(t.text());
    if(tags.empty()) tags.push_back("no_news");
    for(auto &t : tags) {
      if(!by.has(t)) { Obj d = Obj::new_dict(); d.set("runner", Obj::integer(0)); d.set("dump", Obj::integer(0)); by.set(t, d); }
      Obj *d = by.getp(t);
      Obj *k = d->getp(r.get("direction")->text());
      k->i++;
    }
  }
  out.set("cases", Obj::integer((long long)rows.size())); out.set("with_news", Obj::integer(with)); out.set("by_tag", by);
  return out;
}

// ---- oca_db/feeds/news.py ----
inline std::vector<Obj> news_objects(const std::string &day, const std::vector<Obj> &items, const std::vector<std::pair<std::string, Hot>> *hotlist,
                                     int64_t now) {
  using ocadb::feeds::make;
  std::string root = "news:" + day;
  std::set<std::string> srcs;
  for(auto &i : items) srcs.insert(i.get("source")->text());
  std::string sj;
  for(auto &s : srcs) sj += (sj.empty() ? "" : ", ") + s;
  std::vector<Obj> out;
  out.push_back(make("NewsDay", root, "", now, "oca_news",
                     {{"day", Obj::str(day)}, {"items", Obj::integer((long long)items.size())}, {"sources", strings(std::vector<std::string>(srcs.begin(), srcs.end()))}},
                     std::to_string(items.size()) + " headlines on " + day + " from " + sj + "."));
  for(auto &i : items) {
    const Obj *ps = i.get("products");
    std::string pj;
    if(ps && ps->truthy()) { for(auto &p : ps->list) pj += (pj.empty() ? "" : " ") + p.text(); pj = ", " + pj; }
    const Obj *w = i.get("weight"), *tg = i.get("tags");
    out.push_back(make("NewsItem", root + ":item:" + i.get("id")->text(), root, now, "oca_news",
                       {{"item_id", *i.get("id")}, {"source", *i.get("source")}, {"kind", *i.get("kind")}, {"item_time", *i.get("time")},
                        {"title", *i.get("title")}, {"url", *i.get("url")}, {"products", ps && ps->truthy() ? *ps : Obj::new_list()},
                        {"tone", *i.get("tone")}, {"weight", w && w->truthy() ? *w : Obj::integer(0)}, {"tags", tg && tg->truthy() ? *tg : Obj::new_list()}},
                       i.get("source")->text() + " (" + i.get("tone")->text() + ", " + i.get("kind")->text() + pj + "): " + i.get("title")->text()));
  }
  if(hotlist) {
    clock::Local l = clock::to_et(now);
    char hm[8];
    snprintf(hm, sizeof(hm), "%02d%02d", l.hour, l.minute);
    for(auto &kv : *hotlist) {
      const Hot &h = kv.second;
      out.push_back(make("HotEntry", root + ":hot:" + hm + ":" + kv.first, root, now, "oca_news",
                         {{"product_id", Obj::str(kv.first)}, {"as_of", Obj::str(clock::stamp(now))}, {"items", Obj::integer(h.items)},
                          {"bearish", Obj::integer(h.bearish)}, {"bullish", Obj::integer(h.bullish)}, {"net", Obj::integer(h.net)},
                          {"tags", strings(std::vector<std::string>(h.tags.begin(), h.tags.end()))}, {"last_title", Obj::str(h.last_title)},
                          {"last_time", Obj::str(h.last_time)}},
                         kv.first + ": " + std::to_string(h.items) + " headlines in 24 hours (" + std::to_string(h.bearish) + " bearish, " +
                             std::to_string(h.bullish) + " bullish); latest: " + h.last_title));
    }
  }
  return out;
}

inline std::vector<Obj> learn_objects(const std::string &day, const std::vector<Obj> &cs, int64_t now) {
  using ocadb::feeds::make;
  std::string root = "news_learn:" + day;
  std::vector<Obj> out;
  out.push_back(make("NewsLearnDay", root, "", now, "oca_news", {{"day", Obj::str(day)}, {"cases", Obj::integer((long long)cs.size())}},
                     std::to_string(cs.size()) + " coins moved 15% or more on " + day + "."));
  for(auto &c : cs) {
    std::string tags;
    for(auto &t : c.get("tags")->list) tags += (tags.empty() ? "" : ", ") + t.text();
    long long ib = c.get("items_before")->i;
    out.push_back(make("RunnerCase", root + ":case:" + c.get("product_id")->text(), root, now, "oca_news",
                       {{"product_id", *c.get("product_id")}, {"direction", *c.get("direction")}, {"move_pct", *c.get("move_pct")},
                        {"items_before", *c.get("items_before")}, {"tones", *c.get("tones")}, {"tags", *c.get("tags")}, {"titles", *c.get("titles")},
                        {"first_item_time", *c.get("first_item_time")}},
                       c.get("product_id")->text() + " " + (c.get("direction")->text() == "runner" ? "rose" : "fell") + " " +
                           py::f(c.get("move_pct")->num(), 1, true) + "% in 24 hours with " + (ib ? std::to_string(ib) + " headlines" : std::string("no headlines")) +
                           " before it" + (tags.empty() ? "" : " (" + tags + ")") + "."));
  }
  return out;
}

}  // namespace newsdb
}  // namespace oca

#endif  // __OCA_NEWS_NEWS_STORE_H__
