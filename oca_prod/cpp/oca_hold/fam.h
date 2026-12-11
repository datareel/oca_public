// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/18/2026
// Date Last Modified: 11/20/2026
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
// fam.h: OCA FAM, the long hold model (oca_public python/oca_fam/model.py's twin): the 100 largest coins by market cap
// (CoinGecko) trading on Coinbase, scored 0-100 (quality 45, value 25, health 30), rated BUY / ACCUMULATE / WATCH /
// AVOID, with the long hold plan (accumulation zone, two average-down levels, a weekly-close stop, three sell points
// dated by the coin's long-term trend pace, reviews, a 4 year max hold) and its sell warnings. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_HOLD_FAM_H__
#define __OCA_HOLD_FAM_H__

#include <cmath>
#include <string>
#include <vector>

#include "tam.h"

namespace oca {
namespace hold {

struct FamSettings {
  int pool = 100;
  double min_quote_volume = 250000, min_market_cap = 100000000;
  int history_days = 1500, min_bars = 365, top = 10;
  double min_score = 60.0;
  int buy_days = 14, accumulate_days = 60, max_hold_days = 1460, review_days = 90, cooldown_days = 14, keep_runs = 60;
  int strict_downtrend = 0;        // 12/08: 1 = any close under the 50 week average is a downtrend (a lagging, still rising
                                   // average let KITE, PUMP, MORPHO rate BUY on the first day of the winter); 0 = as before
  int max_new_per_week = 0;        // hold.h issue: new plans in any 7 days; 0 = no limit
};

// the keys etc/oca_fam.json may set (every FamSettings field, oca_public's order)
inline std::vector<model_settings::Field> settings_fields(FamSettings &s) {
  return {{"pool", 'i', &s.pool}, {"min_quote_volume", 'f', &s.min_quote_volume}, {"min_market_cap", 'f', &s.min_market_cap},
          {"history_days", 'i', &s.history_days}, {"min_bars", 'i', &s.min_bars}, {"top", 'i', &s.top}, {"min_score", 'f', &s.min_score},
          {"buy_days", 'i', &s.buy_days}, {"accumulate_days", 'i', &s.accumulate_days}, {"max_hold_days", 'i', &s.max_hold_days},
          {"review_days", 'i', &s.review_days}, {"cooldown_days", 'i', &s.cooldown_days}, {"keep_runs", 'i', &s.keep_runs},
          {"strict_downtrend", 'i', &s.strict_downtrend}, {"max_new_per_week", 'i', &s.max_new_per_week}};
}

inline double fval(const py::Value *v) {      // _f(value): float(value), NaN when it is not a number
  if(!v) return NAN;
  switch(v->kind) {
    case py::Value::INT: return (double)v->i;
    case py::Value::FLOAT: return v->f;
    case py::Value::BOOL: return v->b ? 1.0 : 0.0;
    case py::Value::STR: return py::num(v->s);
    default: return NAN;
  }
}

inline pd::Series rsi_series(const pd::Series &close, int n = 14) {
  pd::Series d = pd::diff(close), g(close.size()), l(close.size());
  for(size_t i = 0; i < close.size(); i++) {
    g[i] = pd::isna(d[i]) ? NAN : (d[i] < 0 ? 0.0 : d[i]);
    l[i] = pd::isna(d[i]) ? NAN : -(d[i] > 0 ? 0.0 : d[i]);
  }
  double a = pd::alpha_from_alpha(1.0 / n);
  pd::Series ag = pd::ewm_mean(g, a), al = pd::ewm_mean(l, a), out(close.size());
  for(size_t i = 0; i < close.size(); i++) {
    double den = al[i] == 0 ? NAN : al[i];
    out[i] = al[i] != 0 ? 100 - 100 / (1 + ag[i] / den) : 100.0;
  }
  return out;
}

// trend_cagr: the yearly growth of a least-squares line through the log prices of the last `days` days
inline double trend_cagr(const pd::Series &close, size_t days = 1095) {
  std::vector<double> c;
  for(size_t i = close.size() > days ? close.size() - days : 0; i < close.size(); i++) if(close[i] > 0) c.push_back(close[i]);
  if(c.size() < 120) return NAN;
  size_t n = c.size();
  std::vector<double> x(n), y(n);
  for(size_t i = 0; i < n; i++) { x[i] = (double)i; y[i] = std::log(c[i]); }
  double xm = pd::pairwise(x.data(), n) / (double)n, ym = pd::pairwise(y.data(), n) / (double)n;
  std::vector<double> num(n), den(n);
  for(size_t i = 0; i < n; i++) { double xc = x[i] - xm; num[i] = xc * (y[i] - ym); den[i] = xc * xc; }
  double slope = pd::pairwise(num.data(), n) / pd::pairwise(den.data(), n);
  return std::exp(slope * 365) - 1;
}

struct FamModel : Model {
  FamSettings s;
  explicit FamModel(const FamSettings &st = FamSettings()) : s(st) {
    key = "fam"; product = "OCA FAM"; history_days = s.history_days; min_bars = s.min_bars; top = s.top; keep_runs = s.keep_runs;
    plan_ratings = {"BUY", "ACCUMULATE"};
    weekly_stop = true;
    max_new_per_week = s.max_new_per_week;
    product_long = "Open Crypto Analysis Fundamental Analysis Model";
    title = "Long holds"; noun = "long holds"; card_label = "long hold";
    description = "OCA FAM: the best 10 crypto long holds to buy and hold for months or years, each with an "
                  "accumulation zone, average-down levels, sell points with dates and sell warnings.";
    score_help = "FAM score 0-100: quality 45 (market cap rank, liquidity, supply, history), value 25 (under the "
                 "all-time high, Mayer multiple), health 30 (200 day and 50 week averages, weekly RSI, a year vs "
                 "BTC, trend line).";
    watchlist_text = "Long hold plans (months to years) for every coin of the list: an accumulation zone with a "
                     "buy-by time, average-down levels, sell points with dates, a weekly-close stop and the sell "
                     "warnings.";
    table_columns = {{"Product", "Coin", "ticker"}, {"Score", "Score", "score"}, {"Rating", "Rating", "badge"},
                     {"Price", "Price", "price"}, {"Rank", "Cap rank", "int"}, {"Market_Cap", "Market cap", "big"},
                     {"From_ATH", "From high", "spct"}, {"Mayer", "Mayer", "dec2"}, {"Supply_Ratio", "Supply out", "pct"},
                     {"RS_1y", "1y vs BTC", "spct"}, {"Weekly_RSI", "Weekly RSI", "dec1"}, {"Trend_CAGR", "Trend / yr", "spct"}};
  }

  // ---- page text ----
  std::vector<std::string> facts(const Obj &row) const override {
    using namespace pages;
    opt rank = num(row.get("Rank")), ath = num(row.get("From_ATH")), mayer = num(row.get("Mayer"));
    return {rank && *rank ? "cap #" + py::f(*rank, 0) + " (" + big(num(row.get("Market_Cap"))) + ")" : std::string("no CoinGecko data"),
            pct(ath ? opt(-*ath) : opt(), 0) + " under its high", "Mayer " + py::f(mayer && *mayer ? *mayer : 0.0, 2),
            "1y vs BTC " + pct(row.get("RS_1y"), 0, true), "supply out " + pct(row.get("Supply_Ratio"), 0)};
  }
  std::string market_html(const Ctx &ctx) const override {
    using namespace pages;
    std::string parts;
    if(ctx.btc_mayer.truthy()) parts += "<span class=\"oca-session\">BTC Mayer multiple <b>" + py::f(ctx.btc_mayer.num(), 2) + "</b></span>";
    if(!ctx.btc_ret1y.is_none()) parts += "<span class=\"oca-session\">BTC 1y " + pct(&ctx.btc_ret1y, 0, true) + "</span>";
    const Obj &fg = ctx.fear_greed;
    if(fg.truthy()) {
      const Obj *l = fg.get("label");
      parts += "<span class=\"oca-session\">Fear &amp; Greed <b>" + esc(fg.get("value")) + "</b> " + (l && l->truthy() ? esc(l) : "") + "</span>";
    }
    if(ctx.info_error) parts += "<span class=\"oca-session\">CoinGecko fundamentals unavailable this run: scored neutral</span>";
    return parts.empty() ? "" : "<div class=\"oca-stats\">" + parts + "</div>";
  }
  std::string intro_html() const override {
    return "<p class=\"oca-sub\">The best 10 long holds among the largest coins on Coinbase: buy and hold for months "
           "or years. Each coin has a <b>plan</b> that keeps its levels and dates until it closes: buy half of the "
           "full size in the <b>accumulation zone</b> by the buy-by time, <b>average down</b> a quarter at each "
           "lower level (only before Sell 1), <b>sell</b> a quarter at Sell 1, a third of the rest at Sell 2 and "
           "half of the rest at Sell 3, each with the date it is expected around, and let the last quarter ride "
           "until a <b>SELL warning</b>. The <b>stop</b> is a weekly close (Sunday's daily close, 20:00 ET in "
           "summer, 19:00 ET in winter), so a wick does not shake you out; when it closes under it, the thesis is "
           "broken. Review the coin on each review date. Plans are followed hour by hour, so every buy, sell and "
           "warning shows the time it happened. Expected dates follow each coin's long-term trend pace.</p>";
  }
  std::string notes_html() const override {
    return "<p class=\"oca-note\">" + pages::esc_s(score_help) + " Fundamentals come from CoinGecko. Rating: BUY (accumulate "
           "now), ACCUMULATE (a good coin, but stretched: the zone waits near the 200 day average), WATCH, "
           "AVOID. The Mayer multiple is the price over its 200 day average. Warnings: SELL sells what is left "
           "now, TRIM takes some profit, WATCH is a heads up. After a stop or a sell signal a coin sits out for " +
           std::to_string(s.cooldown_days) + " days. Not financial advice.</p>";
  }

  void context(HoldData &d, const std::vector<py::Row> &, Ctx &ctx) override {
    if(!d.src.fear_greed(ctx.fear_greed)) ctx.fear_greed = Obj::none();
    try {
      for(auto &r : d.src.coin_info(250)) {
        py::Row x = py::ordered(r, providers::CoinGecko::MARKET());
        // a market_cap_rank column with a missing value is a float column in pandas
        ctx.info[r.s("symbol")] = x;
      }
      bool any_null = false;
      for(auto &kv : ctx.info) { const py::Value *v = kv.second.get("market_cap_rank"); if(!v || v->kind == py::Value::NUL) any_null = true; }
      for(auto &kv : ctx.info) {
        py::Value *v = &kv.second["market_cap_rank"];
        if(v->kind == py::Value::NUL) *v = py::Value::number(NAN);
        else if(any_null && v->kind == py::Value::INT) *v = py::Value::number((double)v->i);
      }
    } catch(const std::exception &) { ctx.info.clear(); ctx.info_error = true; }
    try {
      Daily btc = d.daily("BTC-USD", history_days);
      const pd::Series &c = btc.bars.close;
      size_t n = c.size();
      ctx.btc_ret1y = n > 366 ? Obj::number(c[n - 1] / c[n - 366] - 1) : Obj::none();
      pd::Series sma = pd::rolling_mean(c, 200);
      ctx.btc_mayer = n >= 200 ? Obj::number(c[n - 1] / sma[n - 1]) : Obj::none();
    } catch(const DataError &) { ctx.btc_ret1y = Obj::none(); }
  }

  std::vector<std::pair<std::string, py::Row>> universe(HoldData &, const std::vector<py::Row> &snapshot, Ctx &ctx) override {
    std::vector<py::Row> pool = volume_pool(snapshot, 1000, s.min_quote_volume);
    std::vector<std::pair<std::string, py::Row>> out;
    if(pool.empty()) return out;
    if(!ctx.info.empty()) {
      std::vector<py::Row> keep;
      for(auto &r : pool) {
        std::string sym = r.get("symbol") && r.get("symbol")->kind == py::Value::STR ? r.s("symbol") : "None";
        for(auto &c : sym) c = (char)toupper((unsigned char)c);
        auto it = ctx.info.find(sym);
        double cap = it == ctx.info.end() ? NAN : fval(it->second.get("market_cap"));
        py::Row x = r;
        x["cap"] = py::Value::number(cap);
        if(cap >= s.min_market_cap) keep.push_back(x);
      }
      cip::sort_desc(keep, "cap");
      pool = keep;
    }
    for(size_t i = 0; i < pool.size() && (int)i < s.pool; i++) {
      py::Row &r = pool[i];
      py::Row x;
      const py::Value *nm = r.get("name");
      bool t = nm && ((nm->kind == py::Value::STR && !nm->s.empty()) || (nm->kind == py::Value::FLOAT && nm->f != 0));
      x["Name"] = t ? *nm : py::Value::str("");
      x["Volume_Rank"] = *r.get("Volume_Rank");
      x["Quote_Volume"] = *r.get("quote_volume_24h");
      out.push_back({r.s("product_id"), x});
    }
    return out;
  }

  Row analyze(const std::string &product, const Daily &daily, const py::Row &snap, Ctx &ctx, int64_t) override {
    std::string symbol = product.substr(0, product.find('-'));
    auto it = ctx.info.find(symbol);
    py::Row empty;
    const py::Row &info = it == ctx.info.end() ? empty : it->second;
    Frame f = daily.bars;
    cip::calculate_indicators(f, false);
    size_t n = f.size(), L = n - 1;
    double close = f.close[L], sma200 = f.sma200[L], sma50 = f.sma50[L], price = daily.price;
    if(sma200 != sma200) throw DataError("no 200 day average yet");
    std::vector<double> wopen;
    WeekBars weekly = weekly_bars(daily.bars, &wopen);
    pd::Series wclose(weekly.close.begin(), weekly.close.end());
    pd::Series w_sma50 = pd::rolling_mean(wclose, 50);
    size_t wn = wclose.size();
    double w50 = wn ? w_sma50[wn - 1] : NAN, w50_prev = wn > 5 ? w_sma50[wn - 5] : NAN;
    pd::Series w_rsi = rsi_series(wclose);
    double weekly_rsi = w_rsi.size() > 15 ? w_rsi.back() : NAN;
    double low1y = pd::min(f.low, n > 365 ? n - 365 : 0, n), low2y = pd::min(f.low, n > 730 ? n - 730 : 0, n);
    double ia = fval(info.get("ath"));
    N ath = pymax(ia == ia ? N::F(ia) : N::F(0.0), N::F(pd::max(f.high)));
    double from_ath = price / ath.v - 1, mayer = price / sma200;
    double ret1y = n > 366 ? f.close[L] / f.close[n - 366] - 1 : NAN;
    const Obj &btc1y = ctx.btc_ret1y;
    double rs1y = !btc1y.is_none() && ret1y == ret1y ? (1 + ret1y) / (1 + btc1y.num()) - 1 : NAN;
    double cagr = trend_cagr(f.close);
    double rank = fval(info.get("market_cap_rank")), cap = fval(info.get("market_cap"));
    double vol_cap = cap == cap && cap > 0 ? fval(info.get("total_volume")) / cap : NAN;
    double circ = fval(info.get("circulating_supply")), maxs = fval(info.get("max_supply")), tot = fval(info.get("total_supply"));
    double denom = maxs == maxs && maxs > 0 ? maxs : tot;
    double supply_ratio = circ == circ && denom == denom && denom > 0 ? pymin(N::F(1.0), N::F(circ / denom)).v : NAN;
    double fdv = fval(info.get("fdv"));
    bool have_info = !info.kv.empty();

    long long p_rank = rank == rank ? (rank <= 10 ? 15 : rank <= 20 ? 13 : rank <= 50 ? 10 : rank <= 100 ? 7 : rank <= 200 ? 4 : 0) : 7;
    long long p_liq = vol_cap == vol_cap ? (vol_cap >= 0.05 ? 8 : vol_cap >= 0.02 ? 6 : vol_cap >= 0.01 ? 4 : vol_cap >= 0.003 ? 2 : 0) : 4;
    long long p_sup = supply_ratio == supply_ratio ? (supply_ratio >= 0.9 ? 12 : supply_ratio >= 0.75 ? 9 : supply_ratio >= 0.5 ? 5 : supply_ratio >= 0.3 ? 2 : 0) : 4;
    double years = (double)n / 365;
    long long p_hist = years >= 4 ? 10 : years >= 3 ? 8 : years >= 2 ? 6 : 3;
    double dd = -from_ath;
    long long p_dd = 0.4 <= dd && dd <= 0.85 ? 15 : 0.2 <= dd && dd < 0.4 ? 10 : dd < 0.2 ? 5 : dd <= 0.95 ? 6 : 0;
    long long p_mayer = mayer <= 0.8 ? 10 : mayer <= 1.0 ? 8 : mayer <= 1.3 ? 6 : mayer <= 1.8 ? 3 : mayer <= 2.4 ? 1 : 0;
    bool rising50w = w50 == w50 && w50_prev == w50_prev && w50 > w50_prev;
    long long p_health = (close > sma200 ? 8 : 0) + (rising50w ? 6 : 0) +
                         ((40 <= weekly_rsi && weekly_rsi <= 65) ? 6 : (35 <= weekly_rsi && weekly_rsi <= 75) ? 3 : 0) +
                         (rs1y == rs1y ? (rs1y >= 0 ? 6 : rs1y >= -0.2 ? 3 : 0) : 3) + (cagr == cagr && cagr > 0 ? 4 : 0);
    long long score = p_rank + p_liq + p_sup + p_hist + p_dd + p_mayer + p_health;     // round(int, 1) is the int

    bool downtrend = w50 == w50 && close < w50 && (s.strict_downtrend || !rising50w);
    std::string rating, no_plan;
    if(dd > 0.95) { rating = "AVOID"; no_plan = "Down " + py::pct(dd, 0) + " from its high: too broken for a long hold"; }
    else if(score < 45) { rating = "AVOID"; no_plan = "Score " + py::f((double)score, 0) + ": weak fundamentals, value or health"; }
    else if(mayer >= 2.4 || weekly_rsi >= 85) {
      rating = "WATCH"; no_plan = "Overheated (Mayer " + py::f(mayer, 1) + ", weekly RSI " + py::f(weekly_rsi, 0) + "): wait for it to cool off";
    } else if(downtrend) {
      rating = "WATCH"; no_plan = "Still in a downtrend (under a falling 50 week average): wait for a weekly close over it";
    } else if(score < s.min_score) {
      rating = "WATCH"; no_plan = "Score " + py::f((double)score, 0) + " is under " + py::f(s.min_score, 0);
    } else rating = mayer <= 1.5 ? "BUY" : "ACCUMULATE";

    std::vector<std::string> reasons;
    if(rank == rank) reasons.push_back("market cap #" + py::f(rank, 0));
    if(supply_ratio == supply_ratio) reasons.push_back(py::pct(supply_ratio, 0) + " of the supply out");
    reasons.push_back(dd >= 0.05 ? py::pct(dd, 0) + " under its high" : std::string("near its all-time high"));
    reasons.push_back("Mayer " + py::f(mayer, 2));
    if(rs1y == rs1y) reasons.push_back("1y " + py::pct(rs1y, 0, true) + " vs BTC");
    if(!have_info) reasons.push_back("no CoinGecko fundamentals this run (scored neutral)");
    std::string rs;
    for(size_t i = 0; i < reasons.size(); i++) rs += (i ? "; " : "") + reasons[i];

    Obj cross = Obj::none();
    for(int back = 1; back < 11; back++) {
      if((size_t)back + 1 > n) break;
      size_t a = n - back, b = n - back - 1;
      if(f.sma50[a] < f.sma200[a] && f.sma50[b] >= f.sma200[b]) { cross = Obj::integer(back); break; }
    }
    bool below_w50 = wn >= 2 && w50 == w50 && wclose[wn - 1] < w_sma50[wn - 1] && wclose[wn - 2] < w_sma50[wn - 2];
    Row row;
    Obj &r = row.r;
    r = Obj::new_dict();
    const py::Value *inm = info.get("name"), *sn1 = snap.get("Name"), *sn2 = snap.get("name");
    auto truthy = [](const py::Value *v) { return v && ((v->kind == py::Value::STR && !v->s.empty()) || (v->kind == py::Value::FLOAT && v->f != 0)); };
    std::string name = truthy(inm) ? inm->s : truthy(sn1) ? sn1->s : truthy(sn2) ? sn2->s : "";
    r.set("Product", Obj::str(product)); r.set("Name", Obj::str(name)); r.set("Score", Obj::integer(score)); r.set("Rating", Obj::str(rating));
    r.set("No_Plan", Obj::str(no_plan)); r.set("Reasons", Obj::str(rs)); r.set("Price", Obj::number(price)); r.set("Close", Obj::number(close));
    r.set("Rank", Obj::number(rank)); r.set("Market_Cap", Obj::number(cap)); r.set("FDV", Obj::number(fdv)); r.set("Volume_To_Cap", Obj::number(vol_cap));
    r.set("Supply_Ratio", Obj::number(supply_ratio)); r.set("Circulating", Obj::number(circ)); r.set("ATH", ath.obj());
    r.set("From_ATH", Obj::number(from_ath)); r.set("Mayer", Obj::number(mayer)); r.set("SMA_200", Obj::number(sma200)); r.set("SMA_50", Obj::number(sma50));
    r.set("Week_SMA_50", Obj::number(w50)); r.set("Weekly_RSI", Obj::number(weekly_rsi)); r.set("Change_1y", Obj::number(ret1y));
    r.set("RS_1y", Obj::number(rs1y)); r.set("Trend_CAGR", Obj::number(cagr)); r.set("Low_1y", Obj::number(low1y)); r.set("Low_2y", Obj::number(low2y));
    r.set("Years", Obj::number(py::round(years, 1))); r.set("Fundamentals", Obj::str(have_info ? "CoinGecko" : "none"));
    r.set("Quality_Points", Obj::integer(p_rank + p_liq + p_sup + p_hist)); r.set("Value_Points", Obj::integer(p_dd + p_mayer));
    r.set("Health_Points", Obj::integer(p_health));
    const py::Value *vr = snap.get("Volume_Rank");
    r.set("Volume_Rank", !vr ? Obj::none() : vr->kind == py::Value::INT ? Obj::integer(vr->i) : vr->kind == py::Value::FLOAT ? Obj::number(vr->f) : Obj::none());
    r.set("Bars", Obj::integer((long long)n)); r.set("Data_Source", Obj::str(daily.source));
    Obj &x = row.last;
    x = Obj::new_dict();
    x.set("time", Obj::integer(close_time(f.time[L]))); x.set("close", Obj::number(close)); x.set("mayer", Obj::number(close / sma200));
    x.set("weekly_rsi", Obj::number(weekly_rsi)); x.set("cross", cross);
    x.set("week_time", wn ? Obj::integer(close_time(weekly.label[wn - 1])) : Obj::none());
    x.set("week_close", wn ? Obj::number(wclose[wn - 1]) : Obj::none());
    x.set("below_w50", Obj::boolean(below_w50)); x.set("w50", Obj::number(w50));
    return row;
  }

  bool levels(const Row &row, int64_t now, Obj &out) override {
    double price = row.r.get("Price")->num(), sma200 = row.r.get("SMA_200")->num();
    double entry, low;
    int days;
    if(row.r.get("Rating")->text() == "BUY") { entry = price; low = price * 0.9; days = s.buy_days; }
    else {
      entry = pymin(N::F(price), N::F(sma200 * 1.2)).v;
      low = pymin(N::F(sma200 * 0.95), N::F(entry * 0.95)).v;
      days = s.accumulate_days;
    }
    double low1 = row.r.get("Low_1y")->num(), low2 = row.r.get("Low_2y")->num();
    double add1 = entry * 0.75;
    if(entry * 0.6 <= low1 * 1.02 && low1 * 1.02 <= entry * 0.85) add1 = low1 * 1.02;
    double add2 = pymin(N::F(add1 * 0.8), N::F(entry * 0.55)).v;
    if(entry * 0.4 <= low2 * 1.02 && low2 * 1.02 <= entry * 0.65 && low2 * 1.02 < add1 * 0.9) add2 = low2 * 1.02;
    double stop = add2 * 0.8, ath = row.r.get("ATH")->num();
    double s1 = clamp(N::F(ath * 0.85), N::F(entry * 1.5), N::F(entry * 2.5)).v;
    double s2 = clamp(N::F(ath * 1.3), N::F(s1 * 1.4), pymax(N::F(entry * 5), N::F(s1 * 1.4))).v;
    double s3 = pymax(N::F(s2 * 1.5), N::F(entry * 3)).v;
    double tc = row.r.get("Trend_CAGR")->num();
    N pace = clamp(tc == tc ? N::F(tc) : N::F(0.3), N::F(0.3), N::F(1.5));
    auto days_to = [&](double target) { return std::log(target / entry) / std::log(1 + pace.v) * 365; };
    long long d1 = (long long)clamp(N::F(days_to(s1)), N::I(60), N::I(730)).v;
    long long d2 = (long long)clamp(N::F(days_to(s2)), N::I(d1 + 60), N::I(1095)).v;
    long long d3 = (long long)clamp(N::F(days_to(s3)), N::I(d2 + 90), N::I(s.max_hold_days - 30)).v;
    out = Obj::new_dict();
    out.set("entry_low", Obj::number(low)); out.set("entry_high", Obj::number(entry)); out.set("entry_by", Obj::integer(next_close(now, days)));
    out.set("entry_weight", Obj::number(0.5));
    Obj adds = Obj::new_list();
    for(auto pr : std::vector<std::pair<const char *, double>>{{"Average down 1", add1}, {"Average down 2", add2}}) {
      Obj a2 = Obj::new_list(); a2.push(Obj::str(pr.first)); a2.push(Obj::number(pr.second)); a2.push(Obj::number(0.25)); adds.push(a2);
    }
    out.set("adds", adds);
    out.set("stop", Obj::number(stop)); out.set("stop_rule", Obj::str("weekly_close"));
    out.set("stop_text", Obj::str("a weekly close (Sunday evening ET) under it sells everything: the thesis is broken"));
    Obj tg = Obj::new_list();
    struct T { const char *l; double p, part; long long d; };
    for(auto &x : std::vector<T>{{"Sell 1", s1, 0.25, d1}, {"Sell 2", s2, 1.0 / 3, d2}, {"Sell 3", s3, 0.5, d3}}) {
      Obj e = Obj::new_list(); e.push(Obj::str(x.l)); e.push(Obj::number(x.p)); e.push(Obj::number(x.part)); e.push(Obj::integer(next_close(now, x.d))); tg.push(e);
    }
    out.set("targets", tg);
    out.set("runner", Obj::str("The last quarter rides until a SELL warning (Mayer multiple 3+, weekly closes under the 50 week average after Sell 1) or the max hold."));
    out.set("time_stop", Obj::none()); out.set("max_hold", Obj::integer(next_close(now, s.max_hold_days)));
    Obj rv = Obj::new_list();
    for(int i = 1; i < 5; i++) rv.push(Obj::integer(next_close(now, (long long)s.review_days * i)));
    out.set("reviews", rv);
    out.set("breakeven_after", Obj::none()); out.set("cooldown_days", Obj::integer(s.cooldown_days));
    Obj meta = Obj::new_dict();
    meta.set("rank", *row.r.get("Rank")); meta.set("circulating", *row.r.get("Circulating")); meta.set("pace", pace.obj());
    out.set("meta", meta);
    return true;
  }

  std::vector<Warning> warnings(const Row &row, const Obj *plan, Ctx &ctx, int64_t now) override {
    const Obj &x = row.last;
    int64_t t = x.get("time")->i;
    double c = x.get("close")->num();
    bool sold_one = plan && hit_any(*plan);
    std::vector<Warning> out;
    auto add = [&](const char *code, const char *level, const std::string &text, int64_t when_t = INT64_MIN, const Obj *price = nullptr) {
      Warning w; w.code = code; w.level = level; w.text = text; w.time = when_t != INT64_MIN ? when_t : t;
      w.price = price && price->truthy() ? *price : Obj::number(c);
      out.push_back(w);
    };
    double mayer = x.get("mayer")->num(), wrsi = x.get("weekly_rsi")->num();
    if(x.get("below_w50")->truthy() && !x.get("week_time")->is_none()) {
      Obj wc = *x.get("week_close");
      add("below_w50", sold_one ? "SELL" : "TRIM",
          std::string("Two weekly closes under the 50 week average") + (sold_one ? ": sell the rest" : ": the long trend is turning down"),
          x.get("week_time")->i, &wc);
    }
    if(mayer >= 3.0) add("mayer", "SELL", "Mayer multiple " + py::f(mayer, 1) + ": 3x the 200 day average, a cycle top zone");
    else if(mayer >= 2.4) add("mayer", "TRIM", "Mayer multiple " + py::f(mayer, 1) + ": overheated, take some profit");
    if(wrsi >= 85) add("weekly_rsi", "TRIM", "Weekly RSI " + py::f(wrsi, 0) + ": overbought");
    const Obj &fg = ctx.fear_greed;
    Obj price = *row.r.get("Price");
    if(fg.truthy()) {
      const Obj *v = fg.get("value");
      double fv = v ? v->num() : NAN;
      if(std::isfinite(fv) && fv >= 85) add("greed", "TRIM", "Fear & Greed " + v->pystr() + ": extreme greed in the market", now, &price);
    }
    if(x.get("cross")->truthy()) add("death_cross", "WATCH", "50 day average crossed under the 200 day average (death cross)");
    Obj meta = plan && plan->get("meta") && plan->get("meta")->truthy() ? *plan->get("meta") : Obj::new_dict();
    auto numo = [](const Obj *o) -> double { if(!o) return NAN; double v = o->kind == Obj::NONE ? NAN : o->num(); return std::isfinite(v) ? v : NAN; };
    double rank0 = numo(meta.get("rank")), rank = numo(row.r.get("Rank"));
    if(rank0 == rank0 && rank == rank && rank - rank0 >= 30)
      add("rank_drop", "SELL", "Market cap rank fell from #" + py::f(rank0, 0) + " to #" + py::f(rank, 0) + " since the plan", now, &price);
    double circ0 = numo(meta.get("circulating")), circ = numo(row.r.get("Circulating"));
    if(circ0 == circ0 && circ0 && circ == circ && circ && circ / circ0 - 1 >= 0.10) {
      double grow = circ / circ0 - 1;
      add("dilution", grow >= 0.25 ? "TRIM" : "WATCH", "Circulating supply up " + py::pct(grow, 0) + " since the plan (dilution)", now, &price);
    }
    return out;
  }
};

}  // namespace hold
}  // namespace oca

#endif  // __OCA_HOLD_FAM_H__
