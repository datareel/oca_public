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
// cip_public.h: the public (derived-only) CIP pages for the open website (oca_public python/oca_cip/public.py's twin;
// personal 2026-11-04 vendor data review: "same look, scrubbed"): no Coinbase price, change or volume, no CoinGecko
// number, no Fear & Greed, no vendor named; the plan as % from the start position. Written from the published CSVs:
//
//   reports/cip_report_public.inc.html, cip_gainers_<1h|4h|24h>_public.inc.html, cip_market_public.json
//
// A copy whose html would show a price from its rows is not written (logged). OCA_PUBLIC_FRAGMENTS=off skips them.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PAGES_CIP_PUBLIC_H__
#define __OCA_PAGES_CIP_PUBLIC_H__

#include <sys/stat.h>

#include <algorithm>
#include <functional>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "cip_pages.h"
#include "trader.h"

namespace oca {
namespace pages {
namespace pub {

inline bool enabled() {
  const char *e = getenv("OCA_PUBLIC_FRAGMENTS");
  std::string s = e ? e : "on";
  size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
  s = a == std::string::npos ? "" : s.substr(a, b - a + 1);
  for(auto &c : s) c = (char)tolower((unsigned char)c);
  return !(s == "off" || s == "0" || s == "no" || s == "false");
}

inline const std::vector<std::string> &PRICE_KEYS() {
  static const std::vector<std::string> v{"Reference_Price", "Buy_Start", "Add_Price", "Stop_Exit", "Average_Entry", "Sell_Target_1", "Sell_Target_2",
                                          "Sell_Target_3", "Sell_Target_4", "Resistance", "Close", "Price", "Entry", "Stop", "Target_1", "Target_2",
                                          "Prev_Close", "High_24h", "Low_24h", "EMA_9", "EMA_20", "VWAP_Day", "High_7d", "Low_7d", "High_30d",
                                          "Low_30d", "PSAR", "Buy", "Sell_1", "Sell_2", "ATR_14"};
  return v;
}
inline const std::vector<Col> &ANALYZED_COLUMNS() {
  static const std::vector<Col> c = {{"Rank", "#", "int"}, {"Product", "Coin", "ticker"}, {"CIP_Score", "CIP score", "score"}, {"Direction", "Direction", "badge"},
                                     {"Action", "Action", "badge"}, {"Activity_Score", "Activity", "int"}, {"Setup_Score", "Setup", "int"},
                                     {"Peak_Text", "Peak hours", "text"}, {"Daily_Trend", "Daily trend", "badge"}, {"Name", "Name", "text"}};
  return c;
}
inline const std::vector<Col> &GAINER_COLUMNS() {
  static const std::vector<Col> c = {{"Rank", "#", "int"}, {"Product", "Coin", "ticker"}, {"Name", "Name", "wrap"}, {"OCA_Score", "OCA score", "score"},
                                     {"Collapse_Risk", "Collapse risk", "text"}, {"Top10", "In the top 10", "text"}};
  return c;
}

inline std::string pstrip(const std::string &s) {
  size_t a = s.find_first_not_of(" \t\n\r\f\v"), b = s.find_last_not_of(" \t\n\r\f\v");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
inline double pymod(double a, double b) { double m = std::fmod(a, b); if(m != 0 && ((m < 0) != (b < 0))) m += b; return m; }

inline opt rel(const Obj *value, const Obj *base) {
  opt v = num(value), b = num(base);
  return !v || !b || !*b ? std::nullopt : opt(*v / *b - 1);
}
inline std::string P(const opt &x, bool signed_ = true) { return !x ? NDASH : py::pct(*x, 1, signed_); }
inline bool has_digit(const std::string &s) { for(char c : s) if(isdigit((unsigned char)c)) return true; return false; }

// rows_from_csv: the CSV records, NaN -> None, Warnings / Exit_Rules split on ';'
inline std::vector<Obj> rows_from_csv(const std::string &path) {
  std::vector<Obj> rows;
  struct stat st;
  if(stat(path.c_str(), &st) != 0) return rows;
  for(auto &r : trader::read_csv_records(path)) {
    Obj o = Obj::new_dict();
    for(auto &kv : r.dict) o.set(kv.first, kv.second.kind == Obj::FLOAT && std::isnan(kv.second.f) ? Obj::none() : kv.second);
    for(const char *k : {"Warnings", "Exit_Rules"}) {
      const Obj *v = o.get(k);
      if(v && v->kind == Obj::STR) {
        Obj l = Obj::new_list();
        std::string s = v->s, part;
        size_t p0 = 0;
        while(true) {
          size_t q = s.find(';', p0);
          part = s.substr(p0, q == std::string::npos ? std::string::npos : q - p0);
          std::string t = pstrip(part);
          if(!t.empty()) l.push(Obj::str(t));
          if(q == std::string::npos) break;
          p0 = q + 1;
        }
        o.set(k, l);
      }
    }
    rows.push_back(o);
  }
  return rows;
}

// The ways a price can be printed (htmlkit.price and plain formats)
inline std::vector<std::string> fmts(double v) {
  std::set<std::string> out;
  if(v >= 1) { out.insert(py::comma(v, 2)); out.insert(py::f(v, 2)); }
  else {
    out.insert(py::g(v, 6));
    std::string s = py::f(v, 4);
    while(!s.empty() && s.back() == '0') s.pop_back();
    out.insert(s);
  }
  std::vector<std::string> keep;
  for(auto &s : out) {
    std::string t;
    for(char c : s) if(c != '.' && c != ',') t += c;
    size_t a = t.find_first_not_of('0'), b = t.find_last_not_of('0');
    std::string core = a == std::string::npos ? "" : t.substr(a, b - a + 1);
    if(core.size() >= 3) keep.push_back(s);
  }
  return keep;
}

inline std::vector<std::string> price_leaks(const std::vector<Obj> &rows, const std::string &html) {
  static const std::regex script("<script[\\s\\S]*?</script>");
  std::string text = std::regex_replace(html, script, "");
  std::vector<std::string> out;
  for(auto &r : rows)
    for(auto &k : PRICE_KEYS()) {
      const Obj *v = r.get(k);
      if(!v || !(v->kind == Obj::INT || v->kind == Obj::FLOAT || v->kind == Obj::BOOL)) continue;
      double x = v->num();
      if(!(x > 0)) continue;
      for(auto &f : fmts(x)) if(text.find(f) != std::string::npos) { out.push_back(str(r.get("Product")) + " " + k); break; }
    }
  return out;
}

inline std::string plan_svg(const Obj &r) {
  opt buy = num(r.get("Buy_Start"));
  if(!buy || !*buy) return "";
  struct L { const char *k, *label, *cls; };
  std::vector<L> levels;
  for(auto l : std::vector<L>{{"Sell_Target_4", "peak", "oca-pc-sell"}, {"Sell_Target_1", "T1", "oca-pc-sell"}, {"Buy_Start", "start", "oca-pc-buy"},
                              {"Add_Price", "add", "oca-pc-buy oca-pc-add"}, {"Stop_Exit", "stop", "oca-pc-stop"}})
    if(num(r.get(l.k))) levels.push_back(l);
  std::vector<double> values;
  for(auto &l : levels) { opt x = rel(r.get(l.k), r.get("Buy_Start")); values.push_back(100 * (x && *x ? *x : 0)); }
  double lo = *std::min_element(values.begin(), values.end()), hi = *std::max_element(values.begin(), values.end());
  if(hi <= lo) return "";
  const double h = 150, top = 8, bottom = 142;
  auto y = [&](double v) { return bottom - (bottom - top) * (v - lo) / (hi - lo); };
  std::string lines;
  bool first = true;
  double last = 0;
  for(size_t i = 0; i < levels.size(); i++) {
    double v = values[i], ly = y(v), ty = first ? ly + 3.5 : std::max(ly + 3.5, last + 11);
    first = false;
    last = ty;
    lines += "<line class=\"" + std::string(levels[i].cls) + "\" x1=\"4\" y1=\"" + py::f(ly, 1) + "\" x2=\"286\" y2=\"" + py::f(ly, 1) + "\"/><text class=\"oca-pc-label " +
             levels[i].cls + "\" x=\"290\" y=\"" + py::f(std::min(ty, h - 1), 1) + "\">" + levels[i].label + " " + py::f(v, 1, true) + "%</text>";
  }
  return "<svg class=\"oca-pc\" viewBox=\"0 0 400 150\" role=\"img\" aria-label=\"" + esc(r.get("Product")) + " plan levels in % from the start position\">" + lines +
         "</svg><p class=\"oca-small\">The plan in % from your own start price.</p>";
}

inline bool truth_word(const Obj *v) { return v && ((v->kind == Obj::BOOL && v->b) || lower(str(v)) == "true"); }

inline std::string card(const Obj &r) {
  std::string name = truthy(r.get("Product")) ? esc(r.get("Product")) : "";
  const Obj *buy = r.get("Buy_Start");
  std::string targets;
  for(int i = 1; i <= 4; i++)
    targets += "<li><b>" + (i == 4 ? std::string("Peak") : "Target " + std::to_string(i)) + "</b> " + P(rel(r.get("Sell_Target_" + std::to_string(i)), buy)) + "</li>";
  std::string warn_html;
  std::vector<std::string> warns;
  if(const Obj *w = r.get("Warnings")) if(w->kind == Obj::LIST) for(auto &x : w->list) if(!has_digit(str(&x))) warns.push_back(esc(x));
  if(!warns.empty()) {
    warn_html = "<div class=\"oca-dt-warn\" role=\"alert\"><b>Warning</b><ul>";
    for(auto &x : warns) warn_html += "<li>" + x + "</li>";
    warn_html += "</ul></div>";
  }
  opt stop = rel(r.get("Stop_Exit"), buy);
  std::vector<std::string> rules = {"EXIT the whole position if it trades " + P(stop ? opt(-*stop) : std::nullopt, false) + " below the start price; never add below the stop.",
                                    "It is a day trade: be flat by 23:55 ET, win or lose."};
  const Obj *window = r.get("Entry_Window");
  std::string window_html;
  if(truthy(window)) {
    window_html = "<div class=\"oca-dt-timing\"><div><span>Entry window (peak hours)</span><b>" + esc(window) + "</b></div>";
    if(truth_word(r.get("Weekend"))) { opt sf = num(r.get("Size_Factor")); window_html += "<div><span>Size</span><b>" + py::pct(sf && *sf ? *sf : 1, 0) + " (weekend)</b></div>"; }
    window_html += "</div>";
  }
  std::string style = truthy(r.get("Entry_Style")) ? str(r.get("Entry_Style")) : "";
  std::string style_cls = style == "Full size" ? "oca-buy" : style == "Scale in" ? "oca-warn" : style == "Hold off" ? "oca-sell" : "";
  std::string note = truthy(r.get("Entry_Style_Note")) ? str(r.get("Entry_Style_Note")) : "";
  std::string style_html = style.empty() ? "" : "<p class=\"oca-dt-style\">" + badge("Entry: " + style, style_cls) + " <span class=\"oca-small\">" +
                                                    esc_s(has_digit(note) ? "" : note) + "</span></p>";
  std::string state = truthy(r.get("Peak_State")) ? str(r.get("Peak_State")) : "";
  opt until = num(r.get("Peak_Hours_Until"));
  std::string pb = state == "in" ? "In peak hours" : (state == "next" && until && *until <= 2) ? "Peak hours soon" : "";
  opt rr = num(r.get("Reward_Risk")), peak = num(r.get("Gain_To_Peak_Pct")), dts = num(r.get("Day_Trade_Score"));
  const Obj *cr = r.get("Collapse_Risk");
  const Obj *rk = r.get("DT_Rank");
  std::string rules_s;
  for(auto &x : rules) rules_s += "<li>" + x + "</li>";
  return "<div class=\"oca-card oca-dt\" id=\"oca-dt-" + name + "\">\n<div class=\"oca-dt-head\"><span class=\"oca-dt-rank\">" + (rk ? esc(rk) : "") + "</span><h3>" + name +
         "</h3>\n<span class=\"oca-muted oca-dt-company\">" + (truthy(r.get("Name")) ? esc(r.get("Name")) : "") +
         "</span>\n<span class=\"oca-dt-score\" title=\"Day trade score 0-100: the move, volume, momentum, peak hours, setup, liquidity and catalysts for today's trade.\">\n<small>day trade</small> " +
         py::f(dts && *dts ? *dts : 0, 0) + "</span></div>\n<div class=\"oca-badges\">" + badge(pb, "oca-buy") +
         badge("Collapse risk " + lower(truthy(cr) ? str(cr) : ""), risk_badge(cr)) + "</div>\n<div class=\"oca-dt-plan\">\n<div class=\"oca-dt-buy\"><span>Start position</span><b>your start price</b>\n"
         "<span title=\"A deeper dip to add a chunk into, lowering your cost per coin - not averaging down a full position\">Add (cost remediation)</span><b>" +
         P(rel(r.get("Add_Price"), buy)) + "</b></div>\n<div class=\"oca-dt-stop\"><span>Stop / exit</span><b>" + P(stop) + "</b>\n<span>Risk from blended cost " +
         P(num(r.get("Risk_From_Average_Pct")), false) + "</span></div>\n<div class=\"oca-dt-sell\"><span>Sell 25% at each</span><ol>" + targets + "</ol></div>\n</div>\n" +
         plan_svg(r) + "\n" + style_html + "\n" + window_html + "\n" + warn_html + "\n<ul class=\"oca-dt-rules\">" + rules_s + "</ul>\n<p class=\"oca-small\">Up to the peak " +
         (peak ? P(peak, false) : NDASH) + " from the start position" + (rr ? " &middot; reward / risk " + py::f(*rr, 1) : "") + "</p>\n</div>";
}

inline Obj scrub(const Obj &r) {
  Obj out = r;
  std::vector<std::string> keys = PRICE_KEYS();
  for(const char *k : {"Change_1h", "Change_4h", "Change_24h"}) keys.push_back(k);
  for(auto &k : keys) out.set(k, Obj::none());
  opt s = num(r.get("Peak_Start_How")), e = num(r.get("Peak_End_How"));
  Obj w = Obj::new_list();
  if(s && e) {
    long long hours = (long long)pymod(*e - *s, 168);
    if(!hours) hours = 168;
    Obj p = Obj::new_list();
    p.push(Obj::integer((long long)*s)); p.push(Obj::integer(hours));
    w.push(p);
  }
  out.set("_windows", w);
  return out;
}

inline std::string timeline(const std::vector<Obj> &keep, int64_t day, int64_t now) {
  std::vector<Obj> sc;
  for(auto &r : keep) sc.push_back(scrub(r));
  std::string svg = timeline_svg(sc, day, now, "23:55");
  svg = std::regex_replace(svg, std::regex("<title>[^<]* now [^<]*</title>"), "");
  svg = std::regex_replace(svg, std::regex("<circle class=\"oca-tl-(up|down)\""), "<circle class=\"oca-tl-flatdot\"");
  auto rep = [&](const std::string &a, const std::string &b) { size_t p; while((p = svg.find(a)) != std::string::npos) svg.replace(p, a.size(), b); };
  rep("now, up / down 4h", "now");
  rep("entry and exit prices", "entry and exit levels");
  return svg;
}

inline std::string levels_grid(const std::vector<Obj> &keep, const std::vector<Obj> &blocks, int64_t day, int64_t now) {
  std::map<std::string, std::map<std::string, const Obj *>> by;
  for(auto &b : blocks) by[str(b.get("Product"))][str(b.get("Block"))] = &b;
  if(by.empty()) return "";
  clock::Local local = clock::to_et(now);
  int done_before = local.days == day ? local.hour : 0;
  std::string head = "<th scope=\"col\">Whole day<span>card plan</span></th>";
  for(auto &bl : CIP_BLOCKS) head += "<th scope=\"col\">" + esc_s(bl.name) + "<span>" + hour_label(bl.a) + "&ndash;" + hour_label(bl.b) + "</span></th>";
  std::string rows;
  for(auto &r : keep) {
    const Obj *buy = r.get("Buy_Start");
    std::string cells = "<td class=\"oca-lv-day\"><b class=\"oca-lv-buy\">start 0%</b><span class=\"oca-lv-buy\">add " + P(rel(r.get("Add_Price"), buy)) +
                        "</span><span class=\"oca-lv-sell\">sell " + P(rel(r.get("Sell_Target_1"), buy)) + " &rarr; " + P(rel(r.get("Sell_Target_4"), buy)) +
                        "</span><span class=\"oca-lv-stop\">stop " + P(rel(r.get("Stop_Exit"), buy)) + "</span></td>";
    auto mit = by.find(str(r.get("Product")));
    for(auto &bl : CIP_BLOCKS) {
      Obj empty = Obj::new_dict();
      const Obj *bp = nullptr;
      if(mit != by.end()) { auto b = mit->second.find(bl.name); if(b != mit->second.end()) bp = b->second; }
      const Obj &blk = bp ? *bp : empty;
      std::string cls;
      if(truth_word(blk.get("In_Peak"))) cls = "oca-lv-peak";
      if(bl.b <= done_before) cls += (cls.empty() ? "" : " ") + std::string("oca-lv-past");
      if(!num(blk.get("Buy"))) { cells += "<td class=\"" + cls + "\"><span class=\"oca-muted\">not enough history</span></td>"; continue; }
      cells += "<td class=\"" + cls + "\"><b class=\"oca-lv-buy\">buy " + P(rel(blk.get("Buy"), buy)) + "</b><span class=\"oca-lv-sell\">sell " + P(rel(blk.get("Sell_1"), buy)) +
               " / " + P(rel(blk.get("Sell_2"), buy)) + "</span><span class=\"oca-lv-stop\">stop " + P(rel(blk.get("Stop"), buy)) + "</span></td>";
    }
    std::string product = truthy(r.get("Product")) ? esc(r.get("Product")) : "";
    rows += "<tr><th scope=\"row\" class=\"oca-tick\"><a href=\"#oca-dt-" + product + "\">" + product + "</a></th>" + cells + "</tr>";
  }
  return "<div class=\"oca-table-wrap\"><table class=\"oca-sum oca-lv\"><thead><tr><th scope=\"col\">Coin</th>" + head + "</tr></thead><tbody>" + rows + "</tbody></table></div>";
}

inline std::string heatmap_from(const std::string &full) {
  static const std::regex re("<h2[^>]*>Market peak hours \\(US Eastern\\)</h2>([\\s\\S]*?)<h2[^>]*>Every analyzed coin");
  std::smatch m;
  if(!std::regex_search(full, m, re)) return "";
  std::string s = m[1].str();
  size_t a = s.find_first_not_of(" \t\n\r\f\v"), b = s.find_last_not_of(" \t\n\r\f\v");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

inline std::string regime_pub(const Obj &market) {
  std::string parts;
  if(truthy(market.get("Session"))) parts += "<span class=\"oca-session\">Session <b>" + esc(market.get("Session")) + "</b></span>";
  if(truthy(market.get("Market_Peak"))) parts += "<span class=\"oca-session\">Market peak hours <b>" + esc(market.get("Market_Peak")) + "</b></span>";
  return "<div class=\"oca-stats\">" + parts + "</div>";
}

inline std::string render_report(const std::vector<Obj> &keep, const std::vector<Obj> &candidates, const std::vector<Obj> &blocks, const Obj &market,
                                 const std::string &heatmap, int64_t day, int64_t now, const std::string &generated) {
  std::vector<const Obj *> ranked;
  for(auto &r : candidates) ranked.push_back(&r);
  std::stable_sort(ranked.begin(), ranked.end(), [](const Obj *a, const Obj *b) {
    opt x = num(a->get("CIP_Score")), y = num(b->get("CIP_Score"));
    double p = -(x && *x ? *x : 0), q = -(y && *y ? *y : 0);
    if(p != q) return p < q;
    return str(a->get("Product")) < str(b->get("Product"));
  });
  std::vector<Obj> analyzed;
  long i = 1;
  for(auto *r : ranked) {
    Obj o = Obj::new_dict();
    o.set("Rank", Obj::integer(i++));
    for(auto &c : ANALYZED_COLUMNS()) if(c.key != "Rank") { const Obj *v = r->get(c.key); o.set(c.key, v ? *v : Obj::none()); }
    analyzed.push_back(o);
  }
  long n_long = 0, n_short = 0;
  for(auto &r : candidates) { std::string a = r.get("Action") ? str(r.get("Action")) : ""; if(a == "LONG WATCH") n_long++; else if(a == "SHORT WATCH") n_short++; }
  std::string heading = "Day trade top " + std::to_string(keep.empty() ? 10 : keep.size()) + " for " + day_label(day);
  std::string cards;
  for(auto &r : keep) cards += card(r);
  std::string summary;
  if(!keep.empty()) {
    clock::Local l = clock::to_et(now);
    summary = "<section class=\"oca-dt-summary\" aria-label=\"Day trade summary\">\n<h3>Summary: entry and exit levels</h3>\n<p class=\"oca-small\">" + day_label(day) +
              ", all 24 hours US Eastern, as of " + two(l.hour) + ":" + two(l.minute) + " ET. Teal bars are each coin's\npeak hours, the best time to enter. Be flat by 23:55 ET.</p>\n"
              "<div class=\"oca-tl-wrap\">" + timeline(keep, day, now) + "</div>\n<h3 style=\"margin-top:14px\">Entry and exit levels, every block of the day</h3>\n"
              "<p class=\"oca-small\">Each block's levels in % from the coin's start position, from how it usually dips and rises in\nthose hours. Highlighted blocks are the coin's peak hours; dimmed ones are over for today.</p>\n" +
              levels_grid(keep, blocks, day, now) + "\n</section>";
  }
  std::string body = crumbs({{"Coins in play", ""}}) + "\n<h1>Coins in play</h1>\n<p class=\"oca-sub\">Coins traders are watching now, scored by OCA: activity, setup and direction, and their busiest hours\n"
                     "starting. Crypto trades 24/7; the day trade top 10 below is the list to trade. Levels are percentages from your own\n"
                     "start price. Prices and charts of prices are not shown here. Education and research only, not financial advice.\nUpdated " + esc_s(generated) + " ET</p>\n" +
                     regime_pub(market) + "\n<div class=\"oca-stats\">" + badge(std::to_string(n_long) + " long watch", "oca-buy") + badge(std::to_string(n_short) + " short watch", "oca-short") +
                     "\n" + badge(std::to_string(candidates.size()) + " analyzed", "") + "</div>\n<h2 style=\"margin-top:22px\">" + esc_s(heading) + "</h2>\n"
                     "<p class=\"oca-sub\">The coins most likely to run in this trading day, best first. Each coin's <b>entry window</b> is its\n"
                     "own peak-activity hours, learned from the last 30 days: enter inside it. Buy the start position, add a chunk at the add\n"
                     "level only on an uncertain bounce, sell a quarter at each target up to the peak, and get out at the stop, no\nexceptions.</p>\n" + summary +
                     "\n<div class=\"oca-dt-grid\">" + (cards.empty() ? "<p class=\"oca-muted\">No day trade setups scored high enough.</p>" : cards) +
                     "</div>\n<h2 style=\"margin-top:22px\">Market peak hours (US Eastern)</h2>\n" + heatmap +
                     "\n<h2 style=\"margin-top:22px\">Every analyzed coin</h2>\n<p class=\"oca-small\">Ranked by CIP score: how much a coin is in play. The day trade list above uses its own day trade\nscore.</p>\n" +
                     sortable_table("oca-cip-all", ANALYZED_COLUMNS(), analyzed, "CIP_Score", true, true, "No coins.") + "\n" + TABLE_SCRIPT;
  return fragment("cip", body);
}

inline std::vector<Obj> gainer_rows(const std::vector<Obj> &gainers, const std::vector<Obj> &keep, const std::vector<Obj> &candidates) {
  std::map<std::string, const Obj *> top, cand;
  for(auto &r : keep) top[str(r.get("Product"))] = &r;
  for(auto &r : candidates) cand[str(r.get("Product"))] = &r;
  std::vector<Obj> rows;
  for(auto &g : gainers) {
    std::string p = str(g.get("Product"));
    opt score;
    std::string risk, in_top;
    if(top.count(p)) { score = num(top[p]->get("Day_Trade_Score")); const Obj *c = top[p]->get("Collapse_Risk"); risk = truthy(c) ? str(c) : ""; in_top = "yes"; }
    else if(cand.count(p)) { score = num(cand[p]->get("CIP_Score")); in_top = "no"; }
    else continue;
    Obj o = Obj::new_dict();
    o.set("Product", g.get("Product") ? *g.get("Product") : Obj::none());
    o.set("Name", truthy(g.get("Name")) ? *g.get("Name") : Obj::str(""));
    o.set("OCA_Score", score ? Obj::number(*score) : Obj::none()); o.set("Collapse_Risk", Obj::str(risk)); o.set("Top10", Obj::str(in_top));
    rows.push_back(o);
  }
  std::stable_sort(rows.begin(), rows.end(), [](const Obj &a, const Obj &b) {
    opt x = num(a.get("OCA_Score")), y = num(b.get("OCA_Score"));
    return -(x && *x ? *x : 0) < -(y && *y ? *y : 0);
  });
  long i = 1;
  for(auto &r : rows) r.set("Rank", Obj::integer(i++));
  return rows;
}

inline std::string render_gainers(const std::string &window, const std::vector<Obj> &rows, const std::string &generated) {
  return fragment("gainers", "<h2>" + esc_s(window_title(window)) + "</h2>\n<p class=\"oca-sub\">The window's gainers that OCA analyzed, ranked by OCA's own score. "
                             "A screen, not a buy list. Prices, changes and volume are not shown here. Updated " + esc_s(generated) + ".</p>\n" +
                             sortable_table("oca-cip-gainers-" + window, GAINER_COLUMNS(), rows, "OCA_Score", true, false, "No analyzed gainers yet.") + "\n" + TABLE_SCRIPT);
}

inline double mtime_of(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0 ? st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9 : -1; }
inline bool newer(const std::string &out, const std::vector<std::string> &srcs) {
  double m = -1;
  bool any = false;
  for(auto &s : srcs) { double t = mtime_of(s); if(t >= 0) { any = true; m = std::max(m, t); } }
  double o = mtime_of(out);
  return any && (o < 0 || o < m);
}

// write_all: every public copy whose sources are newer than it; log(text) for a skipped copy. Returns the done list.
inline std::vector<std::string> write_all(const std::string &reports, int64_t now, const std::string &generated,
                                          const std::function<void(const std::string &, const std::string &)> &write,
                                          const std::function<void(const std::string &)> &log) {
  std::vector<std::string> done;
  std::string dt_csv = reports + "/cip_daytrade_top10.csv", cand_csv = reports + "/cip_candidates.csv", blk_csv = reports + "/cip_daytrade_levels_24h.csv";
  std::vector<Obj> keep = rows_from_csv(dt_csv), candidates = rows_from_csv(cand_csv);
  std::string mk = reports + "/cip_market.json", mk_out = reports + "/cip_market_public.json";
  Obj market = Obj::new_dict();
  if(mtime_of(mk) >= 0) {
    try { market = py::loads(read_file(mk)); } catch(...) { market = Obj::new_dict(); }
    if(newer(mk_out, {mk})) {
      Obj m = Obj::new_dict();
      for(auto &kv : market.dict) if(kv.first != "BTC_Price" && kv.first != "BTC_Change_24h" && kv.first != "Fear_Greed") m.set(kv.first, kv.second);
      write(mk_out, m.dumps(1));
      done.push_back("market");
    }
  }
  auto ok_write = [&](const std::string &path, const std::string &html, const std::vector<Obj> &rows, const std::string &what, const std::string &exempt) {
    std::string h = html;
    if(!exempt.empty()) { size_t p; while((p = h.find(exempt)) != std::string::npos) h.erase(p, exempt.size()); }
    auto leaks = price_leaks(rows, h);
    if(!leaks.empty()) {
      std::string l;
      for(size_t i = 0; i < leaks.size() && i < 5; i++) l += (i ? ", " : "") + leaks[i];
      log("public " + what + " skipped: price found (" + l + "); the open site keeps the older copy");
      return false;
    }
    write(path, html);
    return true;
  };
  std::string out = reports + "/cip_report_public.inc.html";
  if(newer(out, {dt_csv, cand_csv, blk_csv})) {
    int64_t day = clock::oca_day(now);
    if(!keep.empty() && truthy(keep[0].get("Trading_Day"))) {
      std::string d = str(keep[0].get("Trading_Day")).substr(0, 10);
      day = clock::days_from_civil(std::stoi(d.substr(0, 4)), (unsigned)std::stoi(d.substr(5, 2)), (unsigned)std::stoi(d.substr(8, 2)));
    }
    std::string full = reports + "/cip_report.inc.html";
    std::string heat = mtime_of(full) >= 0 ? heatmap_from(read_file(full)) : "";
    std::vector<Obj> blocks = rows_from_csv(blk_csv);
    std::string html = render_report(keep, candidates, blocks, market, heat, day, now, generated);
    std::vector<Obj> all = keep;
    all.insert(all.end(), candidates.begin(), candidates.end());
    all.insert(all.end(), blocks.begin(), blocks.end());
    if(ok_write(out, html, all, "coins in play", heat)) done.push_back("report");
  }
  for(const char *w : {"1h", "4h", "24h"}) {
    std::string src = reports + "/cip_gainers_" + w + ".csv", o = reports + "/cip_gainers_" + w + "_public.inc.html";
    if(!newer(o, {src})) continue;
    std::vector<Obj> g = rows_from_csv(src);
    if(ok_write(o, render_gainers(w, gainer_rows(g, keep, candidates), generated), g, std::string("gainers ") + w, "")) done.push_back(std::string("gainers-") + w);
  }
  return done;
}

}  // namespace pub
}  // namespace pages
}  // namespace oca

#endif  // __OCA_PAGES_CIP_PUBLIC_H__
