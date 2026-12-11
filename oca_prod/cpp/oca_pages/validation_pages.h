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
// validation_pages.h: the CIP validation day pages and the confidence model (oca_public python/oca_cip/validate.py
// summary / block_summary, confidence.py and report_validation.py's twins, byte for byte):
//
//   validation/cip_validation_<day>.inc.html (+ _public), cip_validation_latest.inc.html / .html (+ _public)
//   validation/cip_confidence.json, cip_confidence.inc.html, cip_confidence.html
//
// The confidence model: win rate, average win / loss and expectancy of the validated picks, a 0-100 level, score
// calibration, win rates by condition and by block of the day, and the plans they suggest. Rules based; not a
// prediction. Means are exact (statistics.mean: the exact sum, correctly rounded). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PAGES_VALIDATION_PAGES_H__
#define __OCA_PAGES_VALIDATION_PAGES_H__

#include <gmp.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "htmlkit.h"

namespace oca {
namespace pages {
namespace val {

static const double WIN = 0.002;
static const int MIN_SAMPLE = 20;
struct BlockDef { const char *name; int a, b; };
static const BlockDef BLOCKS[5] = {{"Asia", 0, 4}, {"Europe", 4, 9}, {"US", 9, 16}, {"US evening", 16, 20}, {"Asia evening", 20, 24}};

// float(Fraction(n, d)) for positive integers: the correctly rounded quotient (round half to even)
inline double ratio_to_double(const mpz_t n_in, const mpz_t d_in) {
  int sign = mpz_sgn(n_in) * mpz_sgn(d_in);
  if(sign == 0) return 0.0;
  mpz_t n, d, q, r;
  mpz_inits(n, d, q, r, NULL);
  mpz_abs(n, n_in); mpz_abs(d, d_in);
  long shift = 55 - ((long)mpz_sizeinbase(n, 2) - (long)mpz_sizeinbase(d, 2));   // q gets 55 or 56 bits
  if(shift > 0) mpz_mul_2exp(n, n, (mp_bitcnt_t)shift); else mpz_mul_2exp(d, d, (mp_bitcnt_t)(-shift));
  mpz_tdiv_qr(q, r, n, d);
  bool sticky = mpz_sgn(r) != 0;
  long extra = (long)mpz_sizeinbase(q, 2) - 53;
  for(long i = 0; i < extra - 1; i++) { if(mpz_tstbit(q, 0)) sticky = true; mpz_tdiv_q_2exp(q, q, 1); }
  bool half = mpz_tstbit(q, 0);
  mpz_tdiv_q_2exp(q, q, 1);
  if(half && (sticky || mpz_tstbit(q, 0))) mpz_add_ui(q, q, 1);
  double v = std::ldexp(mpz_get_d(q), (int)(extra - shift));
  mpz_clears(n, d, q, r, NULL);
  return sign < 0 ? -v : v;
}

// statistics.mean of floats: the exact sum / n, correctly rounded
inline double exact_mean(const std::vector<double> &xs) {
  mpq_t s, t;
  mpq_inits(s, t, NULL);
  for(double x : xs) { mpq_set_d(t, x); mpq_add(s, s, t); }
  mpq_set_si(t, (long)xs.size(), 1);
  mpq_div(s, s, t);
  double v = ratio_to_double(mpq_numref(s), mpq_denref(s));
  mpq_clears(s, t, NULL);
  return v;
}

inline double pysum(const std::vector<double> &v) { py::Sum s; for(double x : v) s.add(x); return s.value(); }
inline Obj O(const opt &v) { return v ? Obj::number(*v) : Obj::none(); }
inline bool truthy(const Obj *v) { return v && v->truthy() && !(v->kind == Obj::FLOAT && std::isnan(v->f)); }
inline bool truth_val(const Obj *v) {   // value in (True, 'True', 'true', 1, '1')
  if(!v) return false;
  if(v->kind == Obj::BOOL) return v->b;
  if(v->kind == Obj::INT) return v->i == 1;
  if(v->kind == Obj::FLOAT) return v->f == 1.0;
  if(v->kind == Obj::STR) return v->s == "True" || v->s == "true" || v->s == "1";
  return false;
}

// ---- validate.summary / block_summary ----
inline Obj summary(const std::vector<Obj> &rows) {
  std::vector<const Obj *> taken, wins, losses;
  for(auto &r : rows) if(truthy(r.get("Entered"))) taken.push_back(&r);
  auto np = [](const Obj *r) { opt v = num(r->get("Net_Pct")); return v ? *v : 0.0; };
  for(auto *r : taken) (np(r) > WIN ? wins : losses).push_back(r);
  std::vector<double> nets, costs, fees, wp, lp;
  for(auto *r : taken) {
    opt n = num(r->get("Net_Dollars")), c = num(r->get("Invested")), f = num(r->get("Fees"));
    nets.push_back(n ? *n : 0); costs.push_back(c ? *c : 0); fees.push_back(f ? *f : 0);
  }
  for(auto *r : wins) wp.push_back(num(r->get("Net_Pct")).value_or(0));
  for(auto *r : losses) lp.push_back(np(r));
  double net = pysum(nets), cost = pysum(costs);
  Obj o = Obj::new_dict();
  o.set("picks", Obj::integer((long long)rows.size())); o.set("taken", Obj::integer((long long)taken.size()));
  o.set("wins", Obj::integer((long long)wins.size())); o.set("fees", Obj::number(py::round(pysum(fees), 2)));
  o.set("win_rate", taken.empty() ? Obj::none() : Obj::number((double)wins.size() / (double)taken.size()));
  o.set("net_dollars", Obj::number(py::round(net, 2))); o.set("net_pct", cost ? Obj::number(py::round(net / cost, 4)) : Obj::none());
  o.set("avg_win", wins.empty() ? Obj::none() : Obj::number(py::round(pysum(wp) / (double)wp.size(), 4)));
  o.set("avg_loss", losses.empty() ? Obj::none() : Obj::number(py::round(pysum(lp) / (double)lp.size(), 4)));
  return o;
}

inline std::vector<Obj> block_summary(const std::vector<Obj> &blocks) {
  struct K { long long s, e; std::string name; bool operator<(const K &o) const { return s != o.s ? s < o.s : e != o.e ? e < o.e : name < o.name; } };
  std::map<K, std::vector<Obj>> g;
  for(auto &b : blocks) g[{b.get("Start")->i, b.get("End")->i, b.get("Block")->text()}].push_back(b);
  std::vector<Obj> out;
  for(auto &kv : g) {
    Obj o = Obj::new_dict();
    o.set("Block", Obj::str(kv.first.name)); o.set("Start", Obj::integer(kv.first.s)); o.set("End", Obj::integer(kv.first.e));
    for(auto &x : summary(kv.second).dict) o.set(x.first, x.second);
    out.push_back(o);
  }
  return out;
}

inline std::string hours_text(long long s, long long e) {
  auto h = [](long long x) { return x % 24 == 0 ? std::string("12a") : x == 12 ? std::string("12p") : std::to_string(x % 12) + (x < 12 ? "a" : "p"); };
  return h(s) + "-" + h(e);
}

inline const std::vector<Col> &RESULT_TABLE() {
  static const std::vector<Col> c = {
      {"DT_Rank", "#", "int"}, {"Product", "Coin", "ticker"}, {"Day_Trade_Score", "Score", "int"}, {"Collapse_Risk", "Risk", "badge"}, {"Outcome", "Outcome", "badge"},
      {"Net_Pct", "Net %", "spct"}, {"Net_Dollars", "Net $", "money"}, {"Fees", "Fees $", "money"}, {"Invested", "Invested $", "money"},
      {"Average_Entry", "Avg entry", "price"}, {"Entry_Mode", "Entry", "text"}, {"Exit_Mode", "Exit mode", "text"}, {"Targets_Hit", "Targets", "int"},
      {"Max_Up_Pct", "Max up", "spct"}, {"Max_Down_Pct", "Max down", "spct"}, {"Exit_Reason", "Exit", "text"}};
  return c;
}
inline const std::vector<Col> &BLOCK_DAY_TABLE() {
  static const std::vector<Col> c = {{"Block", "Block (ET)", "text"}, {"taken", "Trades", "int"}, {"wins", "Wins", "int"}, {"win_rate", "Win rate", "pct"},
                                     {"net_pct", "Net %", "spct"}, {"net_dollars", "Net $", "money"}};
  return c;
}
inline const std::vector<Col> &BLOCK_ROWS_TABLE() {
  static const std::vector<Col> c = {{"Product", "Coin", "ticker"}, {"Block", "Block", "text"}, {"Peak", "Peak hours", "text"}, {"Buy", "Buy", "price"},
                                     {"Sell_1", "Sell 1", "price"}, {"Sell_2", "Sell 2", "price"}, {"Stop", "Stop", "price"}, {"Outcome", "Outcome", "badge"},
                                     {"Net_Pct", "Net %", "spct"}, {"Exit_Reason", "Exit", "text"}};
  return c;
}
inline std::vector<Col> public_cols(const std::vector<Col> &cols, bool pub) {
  static const std::set<std::string> drop = {"Net_Dollars", "Fees", "Invested", "Average_Entry", "net_dollars", "Buy", "Sell_1", "Sell_2", "Stop"};
  std::vector<Col> out;
  for(auto &c : cols) if(!(pub && drop.count(c.key))) out.push_back(c);
  return out;
}

static const char *VALIDATION_TITLE = "CIP validation";
static const char *VALIDATION_DESCRIPTION = "What the day trade top 10 and its 24 hour levels would have returned on the day's real bars";
static const char *CONFIDENCE_TITLE = "CIP confidence";
static const char *CONFIDENCE_DESCRIPTION = "Confidence in the CIP day trade model from its validated results, patterns learned and plans";

inline std::string made_text(long long stamp) {   // f"{list_time:%a %b %d %H:%M} ET" from YYYYMMDDHHMMSS (naive ET)
  if(!stamp) return "unknown";
  static const char *MON[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  static const char *DAYS[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
  std::string s = std::to_string(stamp);
  int y = std::stoi(s.substr(0, 4)), m = std::stoi(s.substr(4, 2)), d = std::stoi(s.substr(6, 2));
  int64_t days = clock::days_from_civil(y, (unsigned)m, (unsigned)d);
  return std::string(DAYS[clock::weekday_of_days(days)]) + " " + MON[m - 1] + " " + s.substr(6, 2) + " " + s.substr(8, 2) + ":" + s.substr(10, 2) + " ET";
}

inline std::string render_validation(const std::string &day, const std::vector<Obj> &rows, const Obj &total, const std::vector<Obj> &blocks,
                                     const std::vector<Obj> &block_totals_in, double notional, long long list_stamp, const std::string &generated,
                                     const std::vector<std::string> &missing, bool pub) {
  opt netv = num(total.get("net_dollars"));
  double net = netv && *netv ? *netv : 0;
  std::string cls = net > 0 ? "oca-up" : net < 0 ? "oca-down" : "";
  const Obj *wrp = total.get("win_rate");
  std::string wr = wrp && wrp->kind != Obj::NONE ? pct(wrp, 0) : NDASH;
  std::string stats = badge(str(total.get("taken")) + " of " + str(total.get("picks")) + " traded", "") + badge(str(total.get("wins")) + " wins", "oca-buy") +
                      badge("win rate " + wr, "");
  std::string block_html;
  if(!blocks.empty()) {
    std::vector<Obj> bt, tr;
    for(auto &b : block_totals_in) { Obj x = b; x.set("Block", Obj::str(b.get("Block")->text() + " " + hours_text(b.get("Start")->i, b.get("End")->i))); bt.push_back(x); }
    for(auto &b : blocks) { Obj x = b; x.set("Peak", Obj::str(truthy(b.get("In_Peak")) ? "yes" : "")); tr.push_back(x); }
    block_html = "<h2 style=\"margin-top:22px\">The 24 hour levels, block by block</h2>\n<p class=\"oca-sub\">Each pick's levels for every block of the day, replayed in that block: buy at the block's buy, sell half\n"
                 "at sell 1 and half at sell 2, exit at the stop, close at the block's end. Levels are shifted by the block's opening\n"
                 "price when the block started after the list was made. Coinbase fees included.</p>\n" +
                 sortable_table("oca-val-blocks-sum", public_cols(BLOCK_DAY_TABLE(), pub), bt, "Block", false, false, "No block trades.") +
                 "\n<details class=\"oca-note\" style=\"margin-top:10px\"><summary>Every block trade</summary>\n" +
                 sortable_table("oca-val-blocks", public_cols(BLOCK_ROWS_TABLE(), pub), tr, "Product", false, true, "No block trades.") + "\n</details>";
  }
  const Obj *fees = total.get("fees");
  std::string fees_s = money(num(fees) ? fees : nullptr);
  if(!num(fees)) fees_s = money(opt(0.0));
  const Obj *np = total.get("net_pct");
  std::pair<std::string, std::string> why{"Why", "Why"};
  std::string miss;
  for(size_t i = 0; i < missing.size(); i++) miss += (i ? ", " : "") + missing[i];
  std::string body = crumbs({{"Coins in play", "../reports/cip_report.inc.html"}, {VALIDATION_TITLE, ""}}) + "\n<h1>" + esc_s(VALIDATION_TITLE) + " &mdash; " + esc_s(day) +
                     "</h1>\n<p class=\"oca-sub\">What the day trade top 10 for " + esc_s(day) + " (the list made " + esc_s(made_text(list_stamp)) + ") would have returned on the\n"
                     "day's real bars, trading " + (pub ? std::string("a fixed size") : "$" + py::comma(notional, 0)) +
                     " per pick (half size on weekends) the way the Coinbase trader trades it:\n"
                     "enter only in the coin's peak hours on dips, in its entry mode (one buy, or thirds at the start position, the add price\n"
                     "and a flush level), sell in its exit mode (a quarter at each target, half at Targets 1 and 2, or all at Target 1) with\n"
                     "the stop moved to cost after the first or second target, exit at the stop, and flatten the rest at 23:55 ET. After\nCoinbase fees" +
                     (pub ? std::string("") : " (" + fees_s + " on this day)") + " and slippage. Updated " + esc_s(generated) +
                     "</p>\n<p class=\"oca-small\"><a href=\"cip_confidence.inc.html\">CIP confidence</a>: what every validated day so far says about\nthe model.</p>\n<div class=\"oca-stats\">" + stats +
                     "\n<span class=\"oca-dt-total " + cls + "\">Net: " + (pub ? std::string("") : money(opt(net))) + " " +
                     (np && np->kind != Obj::NONE ? pct(np, 1, true) : "") + "</span></div>\n" +
                     sortable_table("oca-val", public_cols(RESULT_TABLE(), pub), rows, "DT_Rank", false, false, "No validated trades for this day.", pub ? nullptr : &why) +
                     "\n" + (missing.empty() ? "" : "<p class=\"oca-note\">No bars for: " + esc_s(miss) + ".</p>") + "\n" + block_html +
                     "\n<p class=\"oca-note\">Net % is on the money actually invested; a pick trades only if the price dipped to the start\n"
                     "position inside its entry window (\"No entry\" means it never did). A bar that touches both the stop and a target\n"
                     "counts as the stop (pessimistic). An estimate from past 5 minute bars, not financial advice.</p>\n" + TABLE_SCRIPT;
  return fragment("validation", body);
}

// ---- confidence.py ----
inline std::vector<Obj> load_records(const std::string &path, int lookback_days) {
  std::vector<Obj> rec;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) { try { Obj o = py::loads(line); if(o.kind == Obj::DICT) rec.push_back(o); } catch(...) {} }
  if(lookback_days && !rec.empty()) {
    std::set<std::string> days;
    for(auto &r : rec) if(truthy(r.get("trading_day"))) days.insert(str(r.get("trading_day")));
    std::set<std::string> keep;
    int n = 0;
    for(auto it = days.rbegin(); it != days.rend() && n < lookback_days; ++it, ++n) keep.insert(*it);
    std::vector<Obj> k;
    for(auto &r : rec) { const Obj *t = r.get("trading_day"); if(t && t->kind != Obj::NONE && keep.count(str(t))) k.push_back(r); }
    rec = k;
  }
  return rec;
}

inline Obj rate(const std::vector<const Obj *> &rows) {
  std::vector<const Obj *> taken;
  for(auto *r : rows) if(truthy(r->get("entered"))) taken.push_back(r);
  std::vector<double> nets, wins, losses, dollars;
  for(auto *r : taken) {
    const Obj *n = r->get("net_pct"), *d = r->get("net_dollars");
    if(n && n->kind != Obj::NONE) nets.push_back(n->num());
    if(d && d->kind != Obj::NONE) dollars.push_back(d->num());
  }
  for(double n : nets) (n > WIN ? wins : losses).push_back(n);
  Obj o = Obj::new_dict();
  o.set("picks", Obj::integer((long long)rows.size())); o.set("taken", Obj::integer((long long)taken.size())); o.set("wins", Obj::integer((long long)wins.size()));
  o.set("win_rate", nets.empty() ? Obj::none() : Obj::number(py::round((double)wins.size() / (double)nets.size(), 4)));
  o.set("avg_win", wins.empty() ? Obj::none() : Obj::number(py::round(exact_mean(wins), 4)));
  o.set("avg_loss", losses.empty() ? Obj::none() : Obj::number(py::round(exact_mean(losses), 4)));
  o.set("expectancy", nets.empty() ? Obj::none() : Obj::number(py::round(exact_mean(nets), 4)));
  o.set("avg_dollars", dollars.empty() ? Obj::none() : Obj::number(py::round(exact_mean(dollars), 2)));
  o.set("net_dollars", dollars.empty() ? Obj::number(0.0) : Obj::number(py::round(pysum(dollars), 2)));
  return o;
}

inline std::vector<Obj> by_group(const std::vector<Obj> &records, const std::function<Obj(const Obj &)> &key) {
  std::vector<std::pair<Obj, std::vector<const Obj *>>> groups;
  for(auto &r : records) {
    Obj k = key(r);
    auto it = std::find_if(groups.begin(), groups.end(), [&](const std::pair<Obj, std::vector<const Obj *>> &g) { return g.first == k && g.first.kind == k.kind; });
    if(it == groups.end()) groups.push_back({k, {&r}}); else it->second.push_back(&r);
  }
  std::vector<Obj> out;
  for(auto &g : groups) {
    if(g.first.kind == Obj::NONE || (g.first.kind == Obj::STR && g.first.s.empty())) continue;
    Obj o = Obj::new_dict();
    o.set("group", g.first);
    for(auto &x : rate(g.second).dict) o.set(x.first, x.second);
    out.push_back(o);
  }
  std::stable_sort(out.begin(), out.end(), [](const Obj &a, const Obj &b) {
    long long x = a.get("taken")->i, y = b.get("taken")->i;
    if(x != y) return x > y;
    return str(a.get("group")) < str(b.get("group"));
  });
  return out;
}

inline const Obj *feature(const Obj &r, const char *k) { const Obj *f = r.get("features"); return f && f->kind == Obj::DICT ? f->get(k) : nullptr; }
inline Obj fval(const Obj *v) { return v ? *v : Obj::none(); }

inline std::vector<Obj> calibration(const std::vector<Obj> &records) {
  struct B { double lo, hi; const char *label; };
  std::vector<Obj> out;
  for(auto b : std::vector<B>{{0, 40, "0-40"}, {40, 55, "40-55"}, {55, 70, "55-70"}, {70, 101, "70+"}}) {
    std::vector<const Obj *> band;
    for(auto &r : records) { const Obj *p = r.get("predicted_score"); if(p && p->kind != Obj::NONE && b.lo <= p->num() && p->num() < b.hi) band.push_back(&r); }
    if(band.empty()) continue;
    Obj o = Obj::new_dict();
    o.set("band", Obj::str(b.label));
    for(auto &x : rate(band).dict) o.set(x.first, x.second);
    out.push_back(o);
  }
  return out;
}

inline Obj list_of(const std::vector<Obj> &v) { Obj l = Obj::new_list(); for(auto &x : v) l.push(x); return l; }

inline Obj patterns(const std::vector<Obj> &records) {
  Obj o = Obj::new_dict();
  o.set("collapse_risk", list_of(by_group(records, [](const Obj &r) { return fval(feature(r, "Collapse_Risk")); })));
  o.set("warning", list_of(by_group(records, [](const Obj &r) { const Obj *w = feature(r, "Warning_Count"); return Obj::str(w && w->truthy() ? "had a warning" : "no warning"); })));
  o.set("peak", list_of(by_group(records, [](const Obj &r) {
    std::string s = str(feature(r, "Peak_State"));
    return Obj::str(s == "in" ? "in peak hours" : s == "next" ? "peak hours ahead" : "no peak window");
  })));
  o.set("weekend", list_of(by_group(records, [](const Obj &r) { return Obj::str(truth_val(feature(r, "Weekend")) ? "weekend" : "weekday"); })));
  o.set("entry_style", list_of(by_group(records, [](const Obj &r) { return fval(feature(r, "Entry_Style")); })));
  return o;
}

inline std::vector<Obj> blocks(const std::vector<Obj> &recs) {
  std::vector<Obj> out;
  for(auto &bl : BLOCKS) {
    std::vector<const Obj *> rows, peak, off;
    for(auto &r : recs) if(str(r.get("block")) == bl.name) rows.push_back(&r);
    if(rows.empty()) continue;
    for(auto *r : rows) (truth_val(r->get("in_peak")) ? peak : off).push_back(r);
    Obj o = Obj::new_dict();
    o.set("group", Obj::str(bl.name)); o.set("start", Obj::integer(bl.a)); o.set("end", Obj::integer(bl.b));
    for(auto &x : rate(rows).dict) o.set(x.first, x.second);
    Obj pr = rate(peak), orr = rate(off);
    o.set("peak_win_rate", *pr.get("win_rate")); o.set("peak_taken", *pr.get("taken"));
    o.set("off_win_rate", *orr.get("win_rate")); o.set("off_taken", *orr.get("taken"));
    out.push_back(o);
  }
  return out;
}

inline double nz(const Obj *v) { return v && v->kind != Obj::NONE && v->truthy() ? v->num() : 0.0; }
inline bool none(const Obj *v) { return !v || v->kind == Obj::NONE; }

inline Obj confidence_level(const Obj &overall, const std::vector<Obj> &calib) {
  long long taken = overall.get("taken")->i;
  Obj o = Obj::new_dict();
  if(!taken) {
    o.set("score", Obj::number(0.0)); o.set("label", Obj::str("No data")); o.set("basis", Obj::str("No validated trades yet"));
    o.set("sample", Obj::integer(0)); o.set("provisional", Obj::boolean(true));
    return o;
  }
  double win = nz(overall.get("win_rate")), exp = nz(overall.get("expectancy"));
  double raw = 55 * std::min(win / 0.60, 1.0) + 30 * std::max(0.0, std::min(exp / 0.015, 1.0));
  if(calib.size() >= 2 && !none(calib.back().get("win_rate")) && !none(calib.front().get("win_rate")))
    raw += calib.back().get("win_rate")->num() > calib.front().get("win_rate")->num() ? 15.0 : 5.0;
  bool prov = taken < MIN_SAMPLE;
  double sc = py::round(std::max(0.0, std::min(100.0, prov ? raw * ((double)taken / MIN_SAMPLE) : raw)), 1);
  std::string label = sc >= 70 ? "High" : sc >= 45 ? "Moderate" : sc >= 20 ? "Low" : "Very low";
  if(prov) label += " (provisional)";
  o.set("score", Obj::number(sc)); o.set("label", Obj::str(label)); o.set("sample", Obj::integer(taken)); o.set("provisional", Obj::boolean(prov));
  o.set("basis", Obj::str(str(overall.get("wins")) + " wins in " + std::to_string(taken) + " trades" +
                          (prov ? ", only " + std::to_string(taken) + " of " + std::to_string(MIN_SAMPLE) + " results needed for a firm read" : "")));
  return o;
}

inline std::string p0(const Obj *v) { return py::pct(v->num(), 0); }

inline std::vector<std::string> plans(const Obj &overall, const Obj &pats, const std::vector<Obj> &calib, const std::vector<Obj> &brates) {
  std::vector<std::string> out;
  auto T = [](const Obj &r) { return r.get("taken")->i; };
  for(auto &row : pats.get("collapse_risk")->list)
    if(str(row.get("group")) == "High" && T(row) >= 5 && nz(row.get("win_rate")) < 0.4)
      out.push_back("High collapse-risk picks won only " + p0(row.get("win_rate")) + " of the time (" + std::to_string(T(row)) + " trades): raise their day trade penalty or drop them from the list.");
  for(auto &row : pats.get("warning")->list)
    if(str(row.get("group")) == "had a warning" && T(row) >= 5 && nz(row.get("win_rate")) < 0.4)
      out.push_back("Picks with a warning won " + p0(row.get("win_rate")) + ": treat a warning as a reason to skip, not just to size down.");
  for(auto &row : pats.get("weekend")->list)
    if(str(row.get("group")) == "weekend" && T(row) >= 5 && nz(row.get("win_rate")) < 0.4)
      out.push_back("Weekend trades won " + p0(row.get("win_rate")) + " (" + std::to_string(T(row)) + " trades): keep weekend size small or skip weekends.");
  std::vector<const Obj *> usable;
  for(auto &b : brates) if(T(b) >= 5 && !none(b.get("win_rate"))) usable.push_back(&b);
  if(usable.size() >= 2) {
    const Obj *best = usable[0], *worst = usable[0];
    for(auto *b : usable) { if(b->get("win_rate")->num() > best->get("win_rate")->num()) best = b; if(b->get("win_rate")->num() < worst->get("win_rate")->num()) worst = b; }
    if(best->get("win_rate")->num() > worst->get("win_rate")->num())
      out.push_back("The " + str(best->get("group")) + " block is the strongest at " + p0(best->get("win_rate")) + " (" + std::to_string(T(*best)) + " trades) and " +
                    str(worst->get("group")) + " the weakest at " + p0(worst->get("win_rate")) + ": favor entries in " + str(best->get("group")) + " hours.");
  }
  for(auto *b : usable)
    if(nz(b->get("peak_taken")) >= 5 && nz(b->get("off_taken")) >= 5 && !none(b->get("peak_win_rate")) && !none(b->get("off_win_rate")) &&
       b->get("off_win_rate")->num() > b->get("peak_win_rate")->num() + 0.1)
      out.push_back("In the " + str(b->get("group")) + " block, trades outside peak hours won more (" + p0(b->get("off_win_rate")) + ") than inside them (" +
                    p0(b->get("peak_win_rate")) + "): the peak-hours entry rule may be too strict there.");
  if(!calib.empty() && !none(calib.back().get("win_rate")) && !none(calib.front().get("win_rate")) &&
     calib.back().get("win_rate")->num() <= calib.front().get("win_rate")->num() && overall.get("taken")->i >= MIN_SAMPLE)
    out.push_back("A higher day trade score did not win more often: the score needs re-weighting.");
  if(overall.get("taken")->i >= 5 && nz(overall.get("avg_loss")) < -0.03)
    out.push_back("The average loss is " + py::pct(overall.get("avg_loss")->num(), 1) + ": tighten the stop or lean more on Scale-in entries on the lower-conviction picks.");
  if(out.empty()) out.push_back("Keep collecting results: no pattern is strong enough yet to change the rules.");
  return out;
}

inline Obj build(const std::string &vdir, int lookback_days) {
  std::vector<Obj> records = load_records(vdir + "/learning.jsonl", lookback_days);
  std::vector<Obj> brates = blocks(load_records(vdir + "/learning_blocks.jsonl", lookback_days));
  std::vector<const Obj *> all;
  for(auto &r : records) all.push_back(&r);
  Obj overall = rate(all);
  std::vector<Obj> calib = calibration(records);
  Obj pats = patterns(records);
  std::set<std::string> days;
  for(auto &r : records) if(truthy(r.get("trading_day"))) days.insert(str(r.get("trading_day")));
  Obj m = Obj::new_dict();
  m.set("overall", overall); m.set("confidence", confidence_level(overall, calib)); m.set("calibration", list_of(calib)); m.set("patterns", pats);
  m.set("blocks", list_of(brates));
  Obj pl = Obj::new_list();
  for(auto &p : plans(overall, pats, calib, brates)) pl.push(Obj::str(p));
  m.set("plans", pl);
  m.set("days", Obj::integer((long long)days.size())); m.set("first_day", days.empty() ? Obj::none() : Obj::str(*days.begin()));
  m.set("last_day", days.empty() ? Obj::none() : Obj::str(*days.rbegin())); m.set("records", Obj::integer((long long)records.size()));
  m.set("lookback_days", Obj::integer(lookback_days));
  return m;
}

inline std::vector<Obj> rate_rows(const Obj &rows, const std::string &label) {
  std::vector<Obj> out;
  for(auto &r : rows.list) {
    Obj o = Obj::new_dict();
    o.set(label, *r.get("group")); o.set("Trades", *r.get("taken")); o.set("Win rate", *r.get("win_rate")); o.set("Avg win", *r.get("avg_win")); o.set("Avg loss", *r.get("avg_loss"));
    out.push_back(o);
  }
  return out;
}
inline std::string rate_table(const std::string &id, const std::string &label, const Obj &rows) {
  std::vector<Col> cols = {{label, label, "text"}, {"Trades", "Trades", "int"}, {"Win rate", "Win rate", "pct"}, {"Avg win", "Avg win", "spct"}, {"Avg loss", "Avg loss", "spct"}};
  return sortable_table(id, cols, rate_rows(rows, label), "Trades", true, false, "No data yet.");
}

inline std::string render_confidence(const Obj &model, const std::string &generated) {
  const Obj &c = *model.get("confidence"), &o = *model.get("overall");
  opt sv = num(c.get("score"));
  double score = sv && *sv ? *sv : 0;
  std::vector<Obj> calib, blk;
  for(auto &r : model.get("calibration")->list) {
    Obj x = Obj::new_dict();
    x.set("Score band", *r.get("band")); x.set("Trades", *r.get("taken")); x.set("Win rate", *r.get("win_rate")); x.set("Avg result", *r.get("expectancy"));
    calib.push_back(x);
  }
  for(auto &b : model.get("blocks")->list) {
    Obj x = Obj::new_dict();
    x.set("Block", Obj::str(str(b.get("group")) + " " + hours_text(b.get("start")->i, b.get("end")->i))); x.set("Trades", *b.get("taken"));
    x.set("Win rate", *b.get("win_rate")); x.set("Avg result", *b.get("expectancy")); x.set("In peak", *b.get("peak_win_rate")); x.set("Outside peak", *b.get("off_win_rate"));
    blk.push_back(x);
  }
  std::vector<Col> calib_cols = {{"Score band", "Score band", "text"}, {"Trades", "Trades", "int"}, {"Win rate", "Win rate", "pct"}, {"Avg result", "Avg result", "spct"}};
  std::vector<Col> block_cols = {{"Block", "Block (ET)", "text"}, {"Trades", "Trades", "int"}, {"Win rate", "Win rate", "pct"}, {"Avg result", "Avg result", "spct"},
                                 {"In peak", "Win rate in peak hours", "pct"}, {"Outside peak", "Outside peak hours", "pct"}};
  std::string pl;
  for(auto &p : model.get("plans")->list) pl += "<li>" + esc(p) + "</li>";
  std::string span = truthy(model.get("first_day")) ? " (" + esc_s(str(model.get("first_day"))) + " to " + esc_s(str(model.get("last_day"))) + ")" : "";
  const Obj &pats = *model.get("patterns");
  auto P = [&](const char *k, int d, bool s) { const Obj *v = o.get(k); return none(v) ? NDASH : pct(v, d, s); };
  std::string bcls = score >= 45 ? "oca-buy" : score >= 20 ? "oca-warn" : "oca-sell";
  long long lb = model.get("lookback_days") ? model.get("lookback_days")->i : 0;
  std::string body = crumbs({{"Coins in play", "../reports/cip_report.inc.html"}, {CONFIDENCE_TITLE, ""}}) + "\n<section class=\"oca-hero\">\n<div>\n<h1>" + esc_s(CONFIDENCE_TITLE) +
                     "</h1>\n<div class=\"oca-badges\">" + badge(c.get("label"), &bcls, true) + "</div>\n<p class=\"oca-why\">" + esc(c.get("basis")) + ". Over " +
                     str(model.get("days")) + " trading day(s)" + span + ", " + str(o.get("taken")) + " trades taken, win rate\n" + P("win_rate", 0, false) +
                     ", average result\n" + P("expectancy", 1, true) + " per trade.</p>\n</div>\n<div class=\"oca-hero-side\">\n<div class=\"oca-ring\" style=\"--p:" + py::f(score, 0) +
                     "\" title=\"Confidence 0-100\"><div><b>" + py::f(score, 0) + "</b><span>confidence</span></div></div>\n<span class=\"oca-muted\">Updated " + esc_s(generated) +
                     "</span>\n</div></section>\n<div class=\"oca-grid\" style=\"margin-top:16px\">\n<section class=\"oca-card\"><h2>Overall</h2><dl class=\"oca-kv\">\n<dt>Trades taken</dt><dd>" +
                     str(o.get("taken")) + " of " + str(o.get("picks")) + "</dd>\n<dt>Win rate</dt><dd>" + P("win_rate", 0, false) + "</dd>\n<dt>Average win</dt><dd>" +
                     P("avg_win", 1, true) + "</dd>\n<dt>Average loss</dt><dd>" + P("avg_loss", 1, true) + "</dd>\n<dt>Expectancy / trade</dt><dd>" + P("expectancy", 2, true) +
                     "</dd>\n<dt>Average $ / trade</dt><dd>" + money(o.get("avg_dollars")) + "</dd>\n<dt>Net $</dt><dd>" + money(o.get("net_dollars")) +
                     "</dd>\n</dl></section>\n<section class=\"oca-card\"><h2>Score calibration</h2>\n<p class=\"oca-small\">Does a higher day trade score really win more often?</p>\n" +
                     sortable_table("oca-calib", calib_cols, calib, "Score band", false, false, "No data yet.") +
                     "\n</section>\n</div>\n<h2 style=\"margin-top:22px\">The 24 hour day, block by block</h2>\n<p class=\"oca-sub\">How each pick's levels for each block of the day did, and whether entering inside the coin's peak\nhours helped.</p>\n" +
                     sortable_table("oca-conf-blocks", block_cols, blk, "Block", false, false, "No block results yet.") +
                     "\n<h2 style=\"margin-top:22px\">Patterns learned</h2>\n<div class=\"oca-grid\">\n<section class=\"oca-card\"><h2>By collapse risk</h2>" +
                     rate_table("oca-pat-risk", "Collapse risk", *pats.get("collapse_risk")) + "</section>\n<section class=\"oca-card\"><h2>Warning vs none</h2>" +
                     rate_table("oca-pat-warn", "Group", *pats.get("warning")) + "</section>\n<section class=\"oca-card\"><h2>Peak hours when listed</h2>" +
                     rate_table("oca-pat-peak", "Group", *pats.get("peak")) + "</section>\n<section class=\"oca-card\"><h2>Weekend vs weekday</h2>" +
                     rate_table("oca-pat-wknd", "Group", *pats.get("weekend")) + "</section>\n<section class=\"oca-card\"><h2>By entry style</h2>" +
                     rate_table("oca-pat-style", "Entry style", *pats.get("entry_style")) +
                     "</section>\n</div>\n<p class=\"oca-small\" style=\"margin-top:12px\"><a href=\"cip_validation_latest.inc.html\">The latest validated day</a>,\npick by pick.</p>\n"
                     "<section class=\"oca-card oca-wide\" style=\"margin-top:16px\"><h2>Plan to maximize gains and minimize losses</h2>\n<ul class=\"oca-dt-rules\">" + pl +
                     "</ul></section>\n<p class=\"oca-note\">Rules based and explainable: every number comes from the recorded results of past day trade lists\n" +
                     (lb ? "(the last " + std::to_string(lb) + " trading days)" : "") +
                     ". A higher day trade score\nshould win more often and the stop should cap the losses; the plans above say what the results suggest changing. Not\nfinancial advice.</p>\n" + TABLE_SCRIPT;
  return fragment("confidence", body);
}

}  // namespace val
}  // namespace pages
}  // namespace oca

#endif  // __OCA_PAGES_VALIDATION_PAGES_H__
