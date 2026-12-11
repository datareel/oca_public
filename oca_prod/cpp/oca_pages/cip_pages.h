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
// cip_pages.h: the coins in play pages (oca_public python/oca_cip/report.py and summary.py's twin, byte for byte):
//
//   cip_report.inc.html        the market strip, the day trade top 10 (the summary timeline, the levels grid, the cards
//                              with their price charts) and every analyzed coin
//   cip_gainers_<w>.inc.html   gainers over the last 1h, 4h and 24h (a screen, not a buy list)
//   cip_peak_hours.inc.html    the market peak-hours heatmap and windows
//
// Inputs are py::Obj records: a pick carries its CSV columns plus Warnings / Exit_Rules (lists), Peak_Status (a dict),
// _windows (start_how, hours), _closes (the last 48 hourly closes) and _blocks (its 24 hour block levels). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PAGES_CIP_PAGES_H__
#define __OCA_PAGES_CIP_PAGES_H__

#include <algorithm>
#include <string>
#include <vector>

#include "htmlkit.h"
#include "oca_clock.h"

namespace oca {
namespace pages {

static const char *CIP_TITLE = "Coins in play";
static const char *CIP_DESCRIPTION = "Day trade top 10: coins in play with buy, stop and sell targets for the trading day, timed to peak hours";
static const char *DAY_NAMES[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
struct BlockDef { const char *name; int a, b; };
static const BlockDef CIP_BLOCKS[5] = {{"Asia", 0, 4}, {"Europe", 4, 9}, {"US", 9, 16}, {"US evening", 16, 20}, {"Asia evening", 20, 24}};

inline const std::vector<Col> &ALL_COLUMNS() {
  static const std::vector<Col> c = {
      {"Product", "Coin", "ticker"}, {"CIP_Score", "CIP score", "score"}, {"Direction", "Direction", "badge"}, {"Action", "Action", "badge"},
      {"Activity_Score", "Activity", "int"}, {"Setup_Score", "Setup", "int"}, {"Close", "Price", "price"}, {"Change_1h", "1h", "spct"},
      {"Change_4h", "4h", "spct"}, {"Change_24h", "24h", "spct"}, {"Change_7d", "7d", "spct"}, {"RVOL", "Rel. volume", "dec1"},
      {"Quote_Volume_24h", "24h $ volume", "big"}, {"ATR_Pct", "Hourly ATR %", "pct"}, {"RSI_14", "RSI (1h)", "dec1"},
      {"ADX_14", "ADX (1h)", "dec1"}, {"Peak_Text", "Peak hours", "text"}, {"Daily_Trend", "Daily trend", "badge"}, {"Name", "Name", "text"}};
  return c;
}
inline const std::vector<Col> &GAINER_TABLE() {
  static const std::vector<Col> c = {{"Rank", "#", "int"}, {"Product", "Coin", "ticker"}, {"Change", "Change", "spct"}, {"Price", "Price", "price"},
                                     {"Quote_Volume_24h", "24h $ volume", "big"}, {"RVOL", "Rel. volume", "dec1"}, {"Name", "Name", "wrap"}};
  return c;
}
inline std::string window_title(const std::string &w) {
  if(w == "1h") return "Gainers, last hour";
  if(w == "4h") return "Gainers, last 4 hours";
  if(w == "24h") return "Gainers, last 24 hours";
  return "Gainers";
}
inline std::string risk_badge(const Obj *r) {
  std::string s = r && r->kind == Obj::STR ? r->s : "";
  return s == "High" ? "oca-sell" : s == "Moderate" ? "oca-warn" : s == "Low" ? "oca-buy" : "";
}
inline const Obj *G(const Obj &r, const std::string &k) { return r.get(k); }
inline bool truthy(const Obj *v) { return v && v->truthy() && !(v->kind == Obj::FLOAT && std::isnan(v->f)); }
inline std::string day_label(int64_t day) {   // f"{day:%a %b} {day.day}"
  static const char *MON[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  int y; unsigned m, d;
  clock::civil_from_days(day, y, m, d);
  return std::string(DAY_NAMES[clock::weekday_of_days(day)]) + " " + MON[m - 1] + " " + std::to_string(d);
}

inline std::string gain(const Obj *value, const Obj *base) {
  opt v = num(value), b = num(base);
  return !v || !b || !*b ? "" : " <span class=\"oca-up\">" + py::pct(*v / *b - 1, 1, true) + "</span>";
}

// The market strip: the session now, BTC 24h, Fear & Greed, market peak hours
inline std::string regime(const Obj &market) {
  std::string parts;
  if(truthy(market.get("Session"))) parts += "<span class=\"oca-session\">Session <b>" + esc(market.get("Session")) + "</b></span>";
  opt btc = num(market.get("BTC_Change_24h"));
  if(btc) parts += "<span class=\"oca-session\">BTC 24h " + pct(btc, 1, true) + "</span>";
  const Obj *fg = market.get("Fear_Greed");
  if(truthy(fg)) {
    const Obj *lab = fg->get("label");
    parts += "<span class=\"oca-session\">Fear &amp; Greed <b>" + esc(fg->get("value")) + "</b> " + (lab ? esc(lab) : "") + "</span>";
  }
  if(truthy(market.get("Market_Peak"))) parts += "<span class=\"oca-session\">Market peak hours <b>" + esc(market.get("Market_Peak")) + "</b></span>";
  return "<div class=\"oca-stats\">" + parts + "</div>";
}

inline std::string x_of(double minute) { return py::f(112 + (980 - 112) * std::max(0.0, std::min(1440.0, minute)) / 1440, 1); }
inline double xv(double minute) { return 112 + (980 - 112) * std::max(0.0, std::min(1440.0, minute)) / 1440; }
inline std::string hour_label(int h) {
  if(h % 24 == 0) return "12a";
  if(h == 12) return "12p";
  return std::to_string(h % 12) + (h < 12 ? "a" : "p");
}
inline std::string two(int v) { char b[8]; snprintf(b, sizeof(b), "%02d", v); return b; }

inline std::vector<std::pair<int, int>> segments(const Obj &r, int64_t day) {   // daytrade.day_segments(r['_windows'], day)
  int base = clock::weekday_of_days(day) * 24;
  std::vector<bool> hot(24, false);
  if(const Obj *w = r.get("_windows"))
    for(auto &x : w->list) {
      int s = (int)x.list[0].i, n = (int)x.list[1].i;
      for(int k = 0; k < n; k++) { int how = (s + k) % 168; if(base <= how && how < base + 24) hot[how - base] = true; }
    }
  std::vector<std::pair<int, int>> runs;
  int begin = -1;
  for(int hh = 0; hh < 25; hh++) {
    bool on = hh < 24 && hot[hh];
    if(on && begin < 0) begin = hh;
    else if(!on && begin >= 0) { runs.push_back({begin, hh}); begin = -1; }
  }
  return runs;
}

inline std::string timeline_svg(const std::vector<Obj> &keep, int64_t day, int64_t now, const std::string &flatten) {
  if(keep.empty()) return "";
  const int ROW = 34, TOP = 46, LEFT = 112, PLOT_END = 980;
  size_t n = keep.size();
  long height = TOP + ROW * (long)n + 34;
  clock::Local local = clock::to_et(now);
  bool today = local.days == day;
  int now_min = local.hour * 60 + local.minute;
  std::string out = "<svg class=\"oca-tl\" viewBox=\"0 0 1000 " + std::to_string(height) + "\" role=\"img\" aria-label=\"Day trade top " + std::to_string(n) +
                    " for " + day_label(day) + ": peak windows and entry and exit prices\">";
  for(auto &bl : CIP_BLOCKS) {
    std::string nm = bl.name;
    size_t p = nm.find(" evening");
    if(p != std::string::npos) nm.replace(p, 8, " eve.");
    out += "<text class=\"oca-tl-axis\" x=\"" + py::f((xv(bl.a * 60) + xv(bl.b * 60)) / 2, 1) + "\" y=\"" + std::to_string(TOP - 28) +
           "\" text-anchor=\"middle\">" + esc_s(nm) + "</text>";
  }
  for(int h : {0, 4, 9, 16, 20, 24}) {
    std::string x = x_of(h * 60);
    out += "<line class=\"oca-tl-grid\" x1=\"" + x + "\" y1=\"" + std::to_string(TOP - 6) + "\" x2=\"" + x + "\" y2=\"" + std::to_string(TOP + ROW * (long)n) +
           "\"/><text class=\"oca-tl-axis\" x=\"" + x + "\" y=\"" + std::to_string(TOP - 11) + "\" text-anchor=\"middle\">" + hour_label(h) + "</text>";
  }
  std::string fx = x_of(clock::parse_hhmm(flatten));
  out += "<line class=\"oca-tl-flat\" x1=\"" + fx + "\" y1=\"" + std::to_string(TOP - 6) + "\" x2=\"" + fx + "\" y2=\"" + std::to_string(TOP + ROW * (long)n) + "\"/>";
  for(size_t i = 0; i < n; i++) {
    const Obj &r = keep[i];
    double y = TOP + ROW * (double)i + ROW / 2.0;
    out += "<rect class=\"oca-tl-track\" x=\"" + std::to_string(LEFT) + "\" y=\"" + py::f(y - 6, 1) + "\" width=\"" + std::to_string(PLOT_END - LEFT) +
           "\" height=\"12\" rx=\"3\"/>";
    for(auto &s : segments(r, day))
      out += "<rect class=\"oca-tl-win\" x=\"" + x_of(s.first * 60) + "\" y=\"" + py::f(y - 6, 1) + "\" width=\"" + py::f(xv(s.second * 60) - xv(s.first * 60), 1) +
             "\" height=\"12\" rx=\"3\"><title>" + esc(r.get("Product")) + " peak hours " + two(s.first) + ":00-" + two(s.second % 24) + ":00 ET</title></rect>";
    if(today) {
      opt ch = num(r.get("Change_4h"));
      double change = ch && *ch ? *ch : 0;
      std::string cls = change > 0 ? "oca-tl-up" : change < 0 ? "oca-tl-down" : "oca-tl-flatdot";
      out += "<circle class=\"" + cls + "\" cx=\"" + x_of(now_min) + "\" cy=\"" + py::f(y, 1) + "\" r=\"5.5\"><title>" + esc(r.get("Product")) + " now " +
             price(r.get("Close")) + ", 4h " + py::pct(change, 1, true) + "</title></circle>";
    }
    std::string product = r.get("Product") && r.get("Product")->truthy() ? esc(r.get("Product")) : "";
    const Obj *rk = r.get("DT_Rank");
    out += "<text class=\"oca-tl-rank\" x=\"22\" y=\"" + py::f(y + 4, 1) + "\" text-anchor=\"end\">" + (rk ? str(rk) : std::to_string(i + 1)) + ".</text>"
           "<a href=\"#oca-dt-" + product + "\"><text class=\"oca-tl-coin\" x=\"28\" y=\"" + py::f(y + 4, 1) + "\">" + product + "</text></a>";
  }
  if(today) {
    std::string nx = x_of(now_min);
    out += "<line class=\"oca-tl-now\" x1=\"" + nx + "\" y1=\"" + std::to_string(TOP - 6) + "\" x2=\"" + nx + "\" y2=\"" + std::to_string(TOP + ROW * (long)n) + "\"/>";
  }
  long ly = TOP + ROW * (long)n + 22;
  auto I = [](long v) { return std::to_string(v); };
  out += "<rect class=\"oca-tl-win\" x=\"" + I(LEFT) + "\" y=\"" + I(ly - 9) + "\" width=\"22\" height=\"10\" rx=\"2\"/>"
         "<text class=\"oca-tl-axis\" x=\"" + I(LEFT + 28) + "\" y=\"" + I(ly) + "\">peak hours: enter inside</text>"
         "<circle class=\"oca-tl-up\" cx=\"" + I(LEFT + 196) + "\" cy=\"" + I(ly - 4) + "\" r=\"5\"/>"
         "<circle class=\"oca-tl-down\" cx=\"" + I(LEFT + 210) + "\" cy=\"" + I(ly - 4) + "\" r=\"5\"/>"
         "<text class=\"oca-tl-axis\" x=\"" + I(LEFT + 222) + "\" y=\"" + I(ly) + "\">now, up / down 4h</text>"
         "<line class=\"oca-tl-flat\" x1=\"" + I(LEFT + 360) + "\" y1=\"" + I(ly - 10) + "\" x2=\"" + I(LEFT + 360) + "\" y2=\"" + I(ly + 2) + "\"/>"
         "<text class=\"oca-tl-axis\" x=\"" + I(LEFT + 368) + "\" y=\"" + I(ly) + "\">flatten " + esc_s(flatten) + " ET</text>";
  out += "</svg>";
  return out;
}

inline std::string levels_grid(const std::vector<Obj> &keep, int64_t day, int64_t now) {
  bool any = false;
  for(auto &r : keep) if(truthy(r.get("_blocks"))) any = true;
  if(!any) return "";
  clock::Local local = clock::to_et(now);
  int done_before = local.days == day ? local.hour : 0;
  std::string head = "<th scope=\"col\">Whole day<span>card plan</span></th>";
  for(auto &bl : CIP_BLOCKS) head += "<th scope=\"col\">" + esc_s(bl.name) + "<span>" + hour_label(bl.a) + "&ndash;" + hour_label(bl.b) + "</span></th>";
  std::string rows;
  for(auto &r : keep) {
    std::map<std::string, const Obj *> blocks;
    if(const Obj *bs = r.get("_blocks")) for(auto &b : bs->list) if(const Obj *nm = b.get("Block")) blocks[nm->text()] = &b;
    std::string cells = "<td class=\"oca-lv-day\"><b class=\"oca-lv-buy\">buy " + price(r.get("Buy_Start")) + "</b><span class=\"oca-lv-buy\">add " +
                        price(r.get("Add_Price")) + "</span><span class=\"oca-lv-sell\">sell " + price(r.get("Sell_Target_1")) + " &rarr; " +
                        price(r.get("Sell_Target_4")) + "</span><span class=\"oca-lv-stop\">stop " + price(r.get("Stop_Exit")) + "</span></td>";
    for(auto &bl : CIP_BLOCKS) {
      Obj empty = Obj::new_dict();
      const Obj &blk = blocks.count(bl.name) ? *blocks[bl.name] : empty;
      std::string cls;
      if(truthy(blk.get("In_Peak"))) cls = "oca-lv-peak";
      if(bl.b <= done_before) cls += (cls.empty() ? "" : " ") + std::string("oca-lv-past");
      if(!num(blk.get("Buy"))) { cells += "<td class=\"" + cls + "\"><span class=\"oca-muted\">not enough history</span></td>"; continue; }
      const Obj *dp = blk.get("Dip_P40"), *ru = blk.get("Runup_P50");
      std::string title = str(r.get("Product")) + " " + bl.name + ": usual dip " + py::pct(dp ? dp->num() : 0.0, 1) + ", usual high +" +
                          py::pct(ru ? ru->num() : 0.0, 1) + " from the block's open, " + str(blk.get("Block_Days")) + " days";
      cells += "<td class=\"" + cls + "\" title=\"" + esc_s(title) + "\"><b class=\"oca-lv-buy\">buy " + price(blk.get("Buy")) + "</b><span class=\"oca-lv-sell\">sell " +
               price(blk.get("Sell_1")) + " / " + price(blk.get("Sell_2")) + "</span><span class=\"oca-lv-stop\">stop " + price(blk.get("Stop")) + "</span></td>";
    }
    std::string product = r.get("Product") && r.get("Product")->truthy() ? esc(r.get("Product")) : "";
    rows += "<tr><th scope=\"row\" class=\"oca-tick\"><a href=\"#oca-dt-" + product + "\">" + product + "</a><span>now " + price(r.get("Close")) + "</span></th>" +
            cells + "</tr>";
  }
  return "<div class=\"oca-table-wrap\"><table class=\"oca-sum oca-lv\"><thead><tr><th scope=\"col\">Coin</th>" + head + "</tr></thead><tbody>" + rows +
         "</tbody></table></div>";
}

inline std::string render_summary(const std::vector<Obj> &keep, int64_t day, int64_t now, const std::string &flatten) {
  if(keep.empty()) return "";
  clock::Local local = clock::to_et(now);
  return "<section class=\"oca-dt-summary\" aria-label=\"Day trade summary\">\n<h3>Summary: entry and exit levels</h3>\n<p class=\"oca-small\">" + day_label(day) +
         ", all 24 hours US Eastern, data as of " + two(local.hour) + ":" + two(local.minute) +
         " ET. Teal bars are each\ncoin's peak hours, the best time to enter. Be flat by " + esc_s(flatten) + " ET.</p>\n<div class=\"oca-tl-wrap\">" +
         timeline_svg(keep, day, now, flatten) +
         "</div>\n<h3 style=\"margin-top:14px\">Entry and exit levels, every block of the day</h3>\n<p class=\"oca-small\">Each block's levels come from how the coin usually dips and rises in those hours: buy at or under\n"
         "the buy price, sell into sell 1 (the usual high) or sell 2 (a strong block), exit at the stop. Highlighted blocks are\n"
         "the coin's peak hours; dimmed ones are over for today. Levels are measured from the price now: if a block opens well\n"
         "away from it, shift them by the same percentage. Tap a coin for its full plan.</p>\n" +
         levels_grid(keep, day, now) + "\n</section>";
}

inline std::string price_svg(const Obj &r) {
  std::vector<double> closes;
  if(const Obj *cs = r.get("_closes")) for(auto &x : cs->list) { opt v = num(&x.list[1]); if(v) closes.push_back(*v); }
  if(closes.size() < 4) return "";
  struct L { const char *k, *label, *cls; };
  std::vector<L> levels;
  for(auto l : std::vector<L>{{"Sell_Target_4", "peak", "oca-pc-sell"}, {"Sell_Target_1", "T1", "oca-pc-sell"}, {"Buy_Start", "buy", "oca-pc-buy"},
                              {"Add_Price", "add", "oca-pc-buy oca-pc-add"}, {"Stop_Exit", "stop", "oca-pc-stop"}})
    if(num(r.get(l.k))) levels.push_back(l);
  std::vector<double> values = closes;
  for(auto &l : levels) values.push_back(*num(r.get(l.k)));
  double lo = *std::min_element(values.begin(), values.end()), hi = *std::max_element(values.begin(), values.end());
  if(hi <= lo) { hi = lo * 1.01; if(!hi) hi = 1.0; }
  const double h = 150, left = 4, right = 286, top = 8, bottom = 142;
  auto y = [&](double v) { return bottom - (bottom - top) * (v - lo) / (hi - lo); };
  double step = (right - left) / (double)(closes.size() - 1);
  std::string points;
  for(size_t i = 0; i < closes.size(); i++) points += (i ? " " : "") + py::f(left + (double)i * step, 1) + "," + py::f(y(closes[i]), 1);
  std::string lines;
  bool first = true;
  double last_label_y = 0;
  for(auto &l : levels) {
    double v = *num(r.get(l.k)), ly = y(v);
    double ty = first ? ly + 3.5 : std::max(ly + 3.5, last_label_y + 11);
    first = false;
    last_label_y = ty;
    lines += "<line class=\"" + std::string(l.cls) + "\" x1=\"4\" y1=\"" + py::f(ly, 1) + "\" x2=\"286\" y2=\"" + py::f(ly, 1) + "\"/><text class=\"oca-pc-label " + l.cls +
             "\" x=\"290\" y=\"" + py::f(std::min(ty, h - 1), 1) + "\">" + l.label + " " + price(opt(v)) + "</text>";
  }
  double last = closes.back();
  return "<svg class=\"oca-pc\" viewBox=\"0 0 400 150\" role=\"img\" aria-label=\"" + esc(r.get("Product")) + " last " + std::to_string(closes.size()) +
         " hours with the buy, stop and target levels\">" + lines + "<polyline class=\"oca-pc-price\" points=\"" + points + "\"/><circle class=\"oca-pc-now\" cx=\"286.0\" cy=\"" +
         py::f(y(last), 1) + "\" r=\"3.5\"/></svg><p class=\"oca-small\">Last " + std::to_string(closes.size()) + " hours, hourly closes; dot = latest " + price(opt(last)) + ".</p>";
}

inline std::string lower(std::string s) { for(auto &c : s) c = (char)tolower((unsigned char)c); return s; }

inline std::string card(const Obj &r) {
  std::string name = esc(r.get("Product"));
  opt rv = num(r.get("RVOL"));
  std::vector<std::string> facts = {"Reference " + price(r.get("Reference_Price")), "24h " + pct(r.get("Change_24h"), 1, true), "4h " + pct(r.get("Change_4h"), 1, true),
                                    "volume " + py::f(rv && *rv ? *rv : 0, 1) + "x"};
  opt spread = num(r.get("Spread_Pct"));
  if(spread) facts.push_back("spread " + py::f(*spread, 2) + "%");
  const Obj *buy1 = r.get("Buy_Start");
  std::string targets;
  for(int i = 1; i <= 4; i++) {
    const Obj *t = r.get("Sell_Target_" + std::to_string(i));
    targets += "<li><b>" + (i == 4 ? std::string("Peak") : "Target " + std::to_string(i)) + "</b> " + price(t) + gain(t, buy1) + "</li>";
  }
  std::string warn_html, rules;
  const Obj *ws = r.get("Warnings");
  if(ws && ws->kind == Obj::LIST && !ws->list.empty()) {
    warn_html = "<div class=\"oca-dt-warn\" role=\"alert\"><b>Warning</b><ul>";
    for(auto &w : ws->list) warn_html += "<li>" + esc(w) + "</li>";
    warn_html += "</ul></div>";
  }
  if(const Obj *er = r.get("Exit_Rules")) if(er->kind == Obj::LIST) for(auto &x : er->list) rules += "<li>" + esc(x) + "</li>";
  const Obj *ps = r.get("Peak_Status");
  std::string state = ps && ps->get("state") ? ps->get("state")->text() : "";
  double hu = ps && ps->get("hours_until") ? ps->get("hours_until")->num() : 99;
  std::string pb_text = state == "in" ? "In peak hours" : (state == "next" && hu <= 2) ? "Peak hours soon" : "";
  std::string peak_badge = badge(pb_text, "oca-buy");
  const Obj *window = r.get("Entry_Window");
  std::string window_html;
  if(truthy(window)) {
    window_html = "<div class=\"oca-dt-timing\"><div><span>Entry window (peak hours)</span><b>" + esc(window) + "</b></div>";
    if(truthy(r.get("Weekend"))) { opt sf = num(r.get("Size_Factor")); window_html += "<div><span>Size</span><b>" + py::pct(sf && *sf ? *sf : 1, 0) + " (weekend)</b></div>"; }
    window_html += "</div>";
  }
  std::string style = truthy(r.get("Entry_Style")) ? r.get("Entry_Style")->text() : "";
  std::string style_cls = style == "Full size" ? "oca-buy" : style == "Scale in" ? "oca-warn" : style == "Hold off" ? "oca-sell" : "";
  std::string style_html = style.empty() ? "" : "<p class=\"oca-dt-style\">" + badge("Entry: " + style, style_cls) + " <span class=\"oca-small\">" +
                                                    (truthy(r.get("Entry_Style_Note")) ? esc(r.get("Entry_Style_Note")) : "") + "</span></p>";
  opt rr = num(r.get("Reward_Risk")), dts = num(r.get("Day_Trade_Score"));
  const Obj *rk = r.get("DT_Rank"), *cr = r.get("Collapse_Risk");
  std::string facts_s;
  for(size_t i = 0; i < facts.size(); i++) facts_s += (i ? " &middot; " : "") + facts[i];
  std::string tail = (rr ? " &middot; reward / risk " + py::f(*rr, 1) : "") + (truthy(r.get("Reasons")) ? " &middot; " + esc(r.get("Reasons")) : "");
  return "<article class=\"oca-card oca-dt\" id=\"oca-dt-" + name + "\">\n<div class=\"oca-dt-head\"><span class=\"oca-dt-rank\">" + (rk ? str(rk) : "") +
         "</span><h3>" + name + "</h3>\n<span class=\"oca-muted oca-dt-company\">" + (truthy(r.get("Name")) ? esc(r.get("Name")) : "") +
         "</span>\n<span class=\"oca-dt-score\" title=\"Day trade score 0-100: the move, volume, momentum, peak hours, setup, liquidity and catalysts for today's trade. "
         "The CIP score in the table below ranks how much a coin is in play.\">\n<small>day trade</small> " + py::f(dts && *dts ? *dts : 0, 0) +
         "</span></div>\n<div class=\"oca-badges\">" + peak_badge + badge("Collapse risk " + lower(cr ? str(cr) : ""), risk_badge(cr)) +
         "</div>\n<p class=\"oca-small\">" + facts_s + "</p>\n<div class=\"oca-dt-plan\">\n<div class=\"oca-dt-buy\"><span>Start position</span><b>" + price(buy1) +
         "</b>\n<span title=\"A deeper dip to add a chunk into, lowering your cost per coin - not averaging down a full position\">Add (cost remediation)</span><b>" +
         price(r.get("Add_Price")) + "</b></div>\n<div class=\"oca-dt-stop\"><span>Stop / exit</span><b>" + price(r.get("Stop_Exit")) +
         "</b>\n<span>Risk from blended cost " + pct(r.get("Risk_From_Average_Pct"), 1) + "</span></div>\n<div class=\"oca-dt-sell\"><span>Sell 25% at each</span><ol>" + targets +
         "</ol></div>\n</div>\n" + price_svg(r) + "\n" + style_html + "\n" + window_html + "\n" + warn_html + "\n<ul class=\"oca-dt-rules\">" + rules +
         "</ul>\n<p class=\"oca-small\">Up to the peak " + pct(r.get("Gain_To_Peak_Pct"), 0) + " from the start position" + tail + "</p>\n</article>";
}

inline std::string render_daytrade(const std::vector<Obj> &keep, int64_t day, const std::string &label, bool weekend, const std::string &flatten, int64_t now) {
  std::string heading = "Day trade top " + std::to_string(keep.empty() ? 10 : keep.size()) + " for " + day_label(day) + " (" + label + (weekend ? ", weekend" : "") + ")";
  if(keep.empty()) return "<h2 style=\"margin-top:22px\">" + esc_s(heading) + "</h2><p class=\"oca-muted\">No day trade setups scored high enough.</p>";
  std::string cards;
  for(auto &r : keep) cards += card(r);
  return "<h2 style=\"margin-top:22px\">" + esc_s(heading) + "</h2>\n<p class=\"oca-sub\">The coins most likely to run in this trading day, best first. Crypto never closes, so the trading\n"
         "day is the US Eastern calendar day and every position is closed by <b>" + esc_s(flatten) + " ET</b>. Each coin's\n"
         "<b>entry window</b> is its own peak-activity hours, learned from the last 30 days of hourly volume and range: enter\n"
         "inside it, not in the quiet hours when books are thin. Buy the start position, add a chunk at the add price only on\n"
         "an uncertain bounce (never averaging down a full position), sell a quarter at each target up to the peak, and get\n"
         "out at the stop, no exceptions. Levels come from each coin's own run-ups and dips on its recent busy days, measured\n"
         "from the reference price; if it moves far before you enter, shift the levels by the same percentage.</p>\n"
         "<p class=\"oca-small\">How did earlier lists do? <a href=\"../validation/cip_validation_latest.inc.html\">Validation</a>\n"
         "replays each day's list on its real bars; <a href=\"../validation/cip_confidence.inc.html\">confidence</a> sums up every\nvalidated day.</p>\n" +
         render_summary(keep, day, now, flatten) + "\n<div class=\"oca-dt-grid\">" + cards + "</div>";
}

// The profile as rows: how, n, activity (and the other columns)
struct HeatProfile { std::vector<long long> n; std::vector<double> activity; };

inline std::string heatmap_html(const HeatProfile &p, int now_how) {
  long long total = 0;
  for(auto x : p.n) total += x;
  if(p.n.empty() || total == 0) return "<p class=\"oca-muted\">Not enough hourly history for the peak-hours map yet.</p>";
  double mx = -INFINITY;
  bool any = false;
  for(double v : p.activity) if(v == v) { any = true; if(v > mx) mx = v; }
  double hi = std::max(any ? mx : NAN, 1.5);
  if(!any) hi = 1.5;
  std::string head;
  for(int h = 0; h < 24; h++) head += "<th scope=\"col\">" + two(h) + "</th>";
  std::string rows;
  for(int d = 0; d < 7; d++) {
    std::string cells;
    for(int h = 0; h < 24; h++) {
      int how = d * 24 + h;
      double raw = p.activity[(size_t)how];
      bool has = raw == raw && std::isfinite(raw);
      double alpha = !has ? 0.05 : std::max(0.05, std::min(1.0, (raw - 0.5) / (hi - 0.5)));
      std::string cls = how == now_how ? " class=\"oca-now\"" : "";
      std::string label = std::string(DAY_NAMES[d]) + " " + two(h) + ":00 ET: " + (!has ? std::string("n/a") : py::f(raw, 2) + "x an average hour");
      cells += "<td" + cls + " style=\"background:rgba(15,139,141," + py::f(alpha, 2) + ")\" title=\"" + esc_s(label) + "\">" + (!has ? "" : py::f(raw, 1)) + "</td>";
    }
    rows += "<tr><th scope=\"row\">" + std::string(DAY_NAMES[d]) + "</th>" + cells + "</tr>";
  }
  std::string legend;
  for(const char *a : {"0.1", "0.35", "0.6", "0.85"}) legend += std::string("<i style=\"background:rgba(15,139,141,") + a + ")\"></i>";
  return "<div class=\"oca-heat-wrap\"><table class=\"oca-heat\" aria-label=\"Peak-hours heatmap, US Eastern\"><thead><tr><th></th>" + head + "</tr></thead><tbody>" + rows +
         "</tbody></table><div class=\"oca-heat-legend\">quiet " + legend + " busy &middot; outlined: this hour</div></div>";
}

struct WindowRow { std::string start, end; int hours; double activity, up_frac; };

inline std::string windows_table(const std::vector<WindowRow> &ws) {
  if(ws.empty()) return "<p class=\"oca-muted\">No peak windows above the threshold.</p>";
  std::string rows;
  for(size_t i = 0; i < ws.size() && i < 10; i++) {
    const WindowRow &w = ws[i];
    double a = w.activity == w.activity && w.activity ? w.activity : 0, u = w.up_frac == w.up_frac && w.up_frac ? w.up_frac : 0;
    rows += "<tr><td>" + esc_s(w.start) + "</td><td>" + esc_s(w.end) + "</td><td class=\"oca-num\">" + std::to_string(w.hours) + "h</td><td class=\"oca-num\">" +
            py::f(a, 2) + "x</td><td class=\"oca-num\">" + pct(opt(u), 0) + "</td></tr>";
  }
  return "<div class=\"oca-table-wrap\"><table class=\"oca-sum\"><thead><tr><th>Starts (ET)</th><th>Ends</th><th class=\"oca-num\">Length</th>"
         "<th class=\"oca-num\">Activity</th><th class=\"oca-num\">Hours up</th></tr></thead><tbody>" + rows + "</tbody></table></div>";
}

inline std::string render_peak_hours(const HeatProfile &p, const std::vector<WindowRow> &ws, int now_how, const std::string &generated, size_t coins) {
  std::string body = "<h2>Market peak hours</h2>\n<p class=\"oca-sub\">When crypto usually moves: the mean of the " + std::to_string(coins) +
                     " analyzed coins' hourly dollar volume and range for\nevery hour of the week over the last 30 days, against an average hour (1.0x). US Eastern time. Peak windows are runs\n"
                     "of hours at 1.2x or more. Updated " + esc_s(generated) + ".</p>\n" + heatmap_html(p, now_how) + "\n<h2 style=\"margin-top:18px\">Peak windows</h2>\n" +
                     windows_table(ws);
  return fragment("peak", body);
}

inline std::string render_gainers(const std::vector<Obj> &rows, const std::string &window, const std::string &generated) {
  std::string title = window_title(window);
  if(rows.empty()) return fragment("gainers", "<h2>" + esc_s(title) + "</h2>\n<p class=\"oca-muted\">No gainers on the last run (" + esc_s(generated) + ").</p>");
  std::string scope = window == "24h" ? "every Coinbase coin with $1M+ of 24 hour volume" : "the analyzed coins (the most active on Coinbase)";
  std::string table = sortable_table("oca-cip-gainers-" + window, GAINER_TABLE(), rows, "Change", true);
  return fragment("gainers", "<h2>" + esc_s(title) + "</h2>\n<p class=\"oca-sub\">The " + std::to_string(rows.size()) + " coins up the most, biggest first, from " + scope +
                                 ". A screen, not a buy list - no levels, no plan. Updated " + esc_s(generated) + ".</p>\n" + table + "\n" + TABLE_SCRIPT);
}

inline std::string render_report(const std::vector<Obj> &ranked, const std::string &generated, const std::string &note, const std::vector<Obj> &daytrades, int64_t day,
                                 const std::string &label, bool weekend, const std::string &flatten, const Obj &market, const HeatProfile &profile, int now_how, int64_t now) {
  long n_long = 0, n_short = 0;
  for(auto &r : ranked) {
    const Obj *a = r.get("Action");
    if(a && a->kind == Obj::STR) { if(a->s == "LONG WATCH") n_long++; else if(a->s == "SHORT WATCH") n_short++; }
  }
  std::pair<std::string, std::string> det{"Reasons", "Signals"};
  std::string body = crumbs({{CIP_TITLE, ""}}) + "\n<h1>" + esc_s(CIP_TITLE) + "</h1>\n<p class=\"oca-sub\">Coins traders are watching now: far more volume than an average day, big moves, a wide range,\n"
                     "fresh Parabolic SAR and MACD signals, and their busiest hours starting. Crypto trades 24/7; the day trade top 10 below\n"
                     "is the list to trade. Updated " + esc_s(generated) + " ET &middot; " + esc_s(note) + "</p>\n" + regime(market) + "\n<div class=\"oca-stats\">" +
                     badge(std::to_string(n_long) + " long watch", "oca-buy") + badge(std::to_string(n_short) + " short watch", "oca-short") + "\n" +
                     badge(std::to_string(ranked.size()) + " analyzed", "") + "</div>\n" + render_daytrade(daytrades, day, label, weekend, flatten, now) +
                     "\n<h2 style=\"margin-top:22px\">Market peak hours (US Eastern)</h2>\n" + heatmap_html(profile, now_how) +
                     "\n<h2 style=\"margin-top:22px\">Every analyzed coin</h2>\n<p class=\"oca-small\">Ranked by CIP score: how much a coin is in play. The day trade list above uses its own day trade\n"
                     "score, and leaves out coins it cannot plan safely, such as a fresh listing without enough busy days of history to\nset the buy, stop and sell levels from.</p>\n" +
                     sortable_table("oca-cip-all", ALL_COLUMNS(), ranked, "CIP_Score", true, true, "No coins.", &det) +
                     "\n<p class=\"oca-note\">CIP score (0-100): activity up to 60 (24 hour volume against an average day 25, the bigger of the\n"
                     "24 hour move and twice the 4 hour move 15, hourly ATR as a % of price 10, the coin's peak hours now 10) plus the setup\n"
                     "in the coin's direction up to 40 (Parabolic SAR 10 and MACD 10 on hourly bars, full points for a flip or cross in the\n"
                     "last few hours; ADX trend strength 8; a break of the 7 day high or low 8; 24 hour dollar volume 4). Direction comes\n"
                     "from seven votes: SAR, MACD, EMA 9 vs 20, price vs the day's VWAP, RSI vs 50, +DI vs -DI and the 24 hour change.</p>\n" + TABLE_SCRIPT;
  return fragment("cip", body);
}

}  // namespace pages
}  // namespace oca

#endif  // __OCA_PAGES_CIP_PAGES_H__
