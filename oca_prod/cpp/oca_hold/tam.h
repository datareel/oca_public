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
// tam.h: OCA TAM, the swing trade model (oca_public python/oca_tam/model.py's twin): the 100 most traded Coinbase USD
// coins, scored 0-100 on closed daily bars (trend 30, momentum against BTC 25, setup 25, room 20), rated BUY /
// PULLBACK / WATCH / AVOID, with the swing plan (entry, two average-down levels, a stop about 4 ATR under, three
// sell points dated by the coin's trend speed, a time stop, a max hold) and the daily-close sell warnings.
// Numbers keep Python's int / float types (they show in the CSV and the plan book). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_HOLD_TAM_H__
#define __OCA_HOLD_TAM_H__

#include <cmath>
#include <string>
#include <vector>

#include "hold.h"
#include "indicators.h"
#include "model_settings.h"
#include "pd.h"

namespace oca {
namespace hold {

// A Python number: int or float (the type decides how it is written)
struct N {
  double v = 0;
  bool i = false;
  static N I(long long x) { return {(double)x, true}; }
  static N F(double x) { return {x, false}; }
  Obj obj() const { return i ? Obj::integer((long long)v) : Obj::number(v); }
};
inline N operator+(N a, N b) { return {a.v + b.v, a.i && b.i}; }
inline N operator*(N a, N b) { return {a.v * b.v, a.i && b.i}; }
inline N pymin(N a, N b) { return b.v < a.v ? b : a; }
inline N pymax(N a, N b) { return b.v > a.v ? b : a; }
inline N clamp(N x, N lo, N hi) { return pymax(lo, pymin(hi, x)); }
inline N pysum(const std::vector<N> &v) {
  std::vector<py::Value> vals;
  for(auto &x : v) vals.push_back(x.i ? py::Value::integer((long long)x.v) : py::Value::number(x.v));
  py::Value s = py::sum(vals);
  return s.kind == py::Value::INT ? N::I(s.i) : N::F(s.f);
}
inline N pyround(N x, int d) { return x.i ? x : N::F(py::round(x.v, d)); }

inline double ret(const pd::Series &c, size_t days) { return c.size() <= days ? NAN : c.back() / c[c.size() - 1 - days] - 1; }

struct TamSettings {
  int pool = 100;
  double min_quote_volume = 2000000;
  int history_days = 500, min_bars = 200, top = 10;
  double min_score = 55.0;
  int buy_days = 3, pullback_days = 7, max_hold_days = 180;
  double max_stop_pct = 0.35;
  int cooldown_days = 3, keep_runs = 60;
};

// the keys etc/oca_tam.json may set (every TamSettings field, oca_public's order)
inline std::vector<model_settings::Field> settings_fields(TamSettings &s) {
  return {{"pool", 'i', &s.pool}, {"min_quote_volume", 'f', &s.min_quote_volume}, {"history_days", 'i', &s.history_days},
          {"min_bars", 'i', &s.min_bars}, {"top", 'i', &s.top}, {"min_score", 'f', &s.min_score}, {"buy_days", 'i', &s.buy_days},
          {"pullback_days", 'i', &s.pullback_days}, {"max_hold_days", 'i', &s.max_hold_days}, {"max_stop_pct", 'f', &s.max_stop_pct},
          {"cooldown_days", 'i', &s.cooldown_days}, {"keep_runs", 'i', &s.keep_runs}};
}

struct TamFrame {     // the daily indicators TAM reads
  Frame f;
  pd::Series ema21, dv;
};

inline TamFrame tam_indicators(const Frame &daily) {
  TamFrame t;
  t.f = daily;
  cip::calculate_indicators(t.f, false);
  t.ema21 = pd::ewm_mean(t.f.close, pd::alpha_from_span(21));
  t.dv.resize(t.f.size());
  for(size_t i = 0; i < t.f.size(); i++) t.dv[i] = t.f.close[i] * t.f.volume[i];
  return t;
}

struct TamModel : Model {
  TamSettings s;
  explicit TamModel(const TamSettings &st = TamSettings()) : s(st) {
    key = "tam"; product = "OCA TAM"; history_days = s.history_days; min_bars = s.min_bars; top = s.top; keep_runs = s.keep_runs;
    plan_ratings = {"BUY", "PULLBACK"};
    weekly_stop = false;
    product_long = "Open Crypto Analysis Technical Analysis Model";
    title = "Swing trades"; noun = "swing trades"; card_label = "swing";
    description = "OCA TAM: the best 10 crypto swing trades to buy and hold for days, weeks or months, each with "
                  "an entry, average-down levels, sell points with dates and sell warnings.";
    score_help = "TAM score 0-100: trend 30, momentum against BTC 25, setup (pullback or breakout) 25, room to "
                 "the next resistance 20.";
    watchlist_text = "Swing trade plans (days to months) for every coin of the list: an entry with a buy-by time, "
                     "average-down levels, sell points with dates, a stop and the sell warnings.";
    table_columns = {{"Product", "Coin", "ticker"}, {"Score", "Score", "score"}, {"Rating", "Rating", "badge"},
                     {"Price", "Price", "price"}, {"Change_30d", "30d", "spct"}, {"RS_30", "30d vs BTC", "spct"},
                     {"RSI_14", "RSI", "dec1"}, {"ADX_14", "ADX", "dec1"}, {"ATR_Pct", "ATR / day", "pct"},
                     {"Ext_ATR", "ATRs over EMA 21", "dec1"}, {"Quote_Volume", "24h volume", "big"}};
  }

  // ---- page text ----
  std::vector<std::string> facts(const Obj &row) const override {
    using namespace pages;
    opt rsi = num(row.get("RSI_14")), vr = num(row.get("Volume_Rank"));
    return {"30d " + pct(row.get("Change_30d"), 1, true), "vs BTC " + pct(row.get("RS_30"), 1, true),
            "RSI " + py::f(rsi && *rsi ? *rsi : 0.0, 0), "ATR " + pct(row.get("ATR_Pct"), 1) + " a day",
            vr && *vr ? "volume rank " + std::to_string((long long)row.get("Volume_Rank")->num()) : "watch list coin"};
  }
  std::string market_html(const Ctx &ctx) const override {
    using namespace pages;
    std::string parts;
    if(ctx.have_btc) {
      std::string trend = ctx.btc_close > ctx.btc_sma50 && ctx.btc_close > ctx.btc_sma200 ? "above its 50 and 200 day averages"
                          : ctx.btc_close < ctx.btc_sma200 ? "under its 200 day average" : "under its 50 day average";
      parts += "<span class=\"oca-session\">BTC " + esc_s(trend) + "</span>";
      parts += "<span class=\"oca-session\">BTC 30d " + pct(std::isnan(ctx.btc_ret30) ? opt() : opt(ctx.btc_ret30), 1, true) + "</span>";
    }
    const Obj &fg = ctx.fear_greed;
    if(fg.truthy()) {
      const Obj *c = fg.get("classification"), *l = fg.get("label");
      std::string label = c && c->truthy() ? esc(c) : l && l->truthy() ? esc(l) : "";
      parts += "<span class=\"oca-session\">Fear &amp; Greed <b>" + esc(fg.get("value")) + "</b> " + label + "</span>";
    }
    return parts.empty() ? "" : "<div class=\"oca-stats\">" + parts + "</div>";
  }
  std::string intro_html() const override {
    return "<p class=\"oca-sub\">The best 10 swing trades among the 100 most traded Coinbase coins: buy and hold "
           "for days, weeks, possibly months. Each coin has a <b>plan</b> that keeps its levels and dates until it "
           "closes: buy half of the full size in the <b>entry zone</b> by the buy-by time, <b>average down</b> a "
           "quarter at each lower level (only before Sell 1), <b>sell</b> a third at Sell 1, half the rest at Sell "
           "2 and the rest at Sell 3, each with the date it is expected around, and sell everything at the "
           "<b>stop</b>, the <b>time stop</b> or a <b>SELL warning</b>. Plans are followed hour by hour, so every "
           "buy, sell and warning shows the time it happened. Daily signals use the daily close, 00:00 UTC "
           "(20:00 ET in summer, 19:00 ET in winter). The full size is what you would put into the trade in total. "
           "After Sell 1 the stop moves to break-even. Expected dates follow each coin's own trend speed.</p>";
  }
  std::string notes_html() const override {
    return "<p class=\"oca-note\">" + pages::esc_s(score_help) + " Rating: BUY (in an uptrend and near the 21 day EMA: "
           "buy now), PULLBACK (in an uptrend but stretched: the entry waits at the EMA), WATCH (overheated or "
           "a low score), AVOID (no uptrend). Warnings: SELL sells what is left now, TRIM takes some profit, "
           "WATCH is a heads up. After a stop or a sell signal a coin sits out for " + std::to_string(s.cooldown_days) + " days. Not financial advice.</p>";
  }

  void context(HoldData &d, const std::vector<py::Row> &, Ctx &ctx) override {
    if(!d.src.fear_greed(ctx.fear_greed)) ctx.fear_greed = Obj::none();
    try {
      Daily btc = d.daily("BTC-USD", history_days);
      TamFrame b = tam_indicators(btc.bars);
      size_t L = b.f.size() - 1;
      ctx.have_btc = true;
      ctx.btc_close = b.f.close[L]; ctx.btc_sma50 = b.f.sma50[L]; ctx.btc_sma200 = b.f.sma200[L];
      ctx.btc_ret30 = ret(b.f.close, 30); ctx.btc_ret90 = ret(b.f.close, 90); ctx.btc_price = btc.price;
    } catch(const DataError &) { ctx.have_btc = false; }
  }

  std::vector<std::pair<std::string, py::Row>> universe(HoldData &, const std::vector<py::Row> &snapshot, Ctx &) override {
    std::vector<std::pair<std::string, py::Row>> out;
    for(auto &r : volume_pool(snapshot, s.pool, s.min_quote_volume)) {
      py::Row x;
      x["Volume_Rank"] = *r.get("Volume_Rank");
      x["Quote_Volume"] = *r.get("quote_volume_24h");
      const py::Value *nm = r.get("name");
      bool t = nm && ((nm->kind == py::Value::STR && !nm->s.empty()) || (nm->kind == py::Value::FLOAT && nm->f != 0));
      x["Name"] = t ? *nm : py::Value::str("");
      out.push_back({r.s("product_id"), x});
    }
    return out;
  }

  Row analyze(const std::string &product, const Daily &daily, const py::Row &snap, Ctx &ctx, int64_t) override {
    TamFrame t = tam_indicators(daily.bars);
    const Frame &f = t.f;
    size_t n = f.size(), L = n - 1, P = n - 2;
    double close = f.close[L], atr = f.atr14[L];
    if(!atr || atr != atr) throw DataError("no ATR yet");
    double ema21 = t.ema21[L], sma50 = f.sma50[L], sma200 = f.sma200[L], price = daily.price;
    double r30 = ret(f.close, 30), r90 = ret(f.close, 90);
    double rs30 = ctx.have_btc && r30 == r30 ? (1 + r30) / (1 + ctx.btc_ret30) - 1 : NAN;
    double rs90 = ctx.have_btc && r90 == r90 ? (1 + r90) / (1 + ctx.btc_ret90) - 1 : NAN;
    double sma50_slope = n > 21 ? f.sma50[L] / f.sma50[n - 21] - 1 : NAN;
    double sma200_slope = n > 231 ? f.sma200[L] / f.sma200[n - 31] - 1 : NAN;
    double ext = (close - ema21) / atr;
    double high55 = n > 60 ? pd::max(f.high, n - 60, n - 5) : NAN;
    double high180 = pd::max(f.high, n >= 181 ? n - 181 : 0, n - 1);
    bool breakout = false;
    if(high55 == high55) for(size_t i = n >= 5 ? n - 5 : 0; i < n; i++) if(f.close[i] > high55) breakout = true;
    double vol_trend = n >= 60 ? pd::mean(t.dv, n - 20, n) / pd::mean(t.dv, n - 60, n) : NAN;
    double atr_ratio = atr / pd::mean(f.atr14, n >= 50 ? n - 50 : 0, n);
    double slope_atr = n > 11 ? (t.ema21[L] - t.ema21[n - 11]) / 10 / atr : 0.0;
    bool trend_up = close > sma50 && close > sma200 && sma50 > sma200 && sma50_slope > 0;

    N trend = N::I((close > sma50 && sma50 > sma200) ? 10 : close > sma200 ? 5 : 0) + N::I(sma50_slope > 0 ? 5 : 0) +
              N::I(f.adx14[L] >= 20 && f.plus_di[L] > f.minus_di[L] ? 5 : 0) + N::I(close > ema21 ? 5 : 0) + N::I(sma200_slope > 0 ? 5 : 0);
    double rsi = f.rsi14[L];
    N m1 = rs30 == rs30 ? N::I(10) * clamp(N::F((rs30 + 0.05) / 0.25), N::I(0), N::I(1)) : N::I(5);
    N m2 = rs90 == rs90 ? N::I(5) * clamp(N::F((rs90 + 0.1) / 0.5), N::I(0), N::I(1)) : N::F(2.5);
    N momentum = m1 + m2 + N::I(f.macd[L] > f.macd_signal[L] ? 5 : 0) +
                 N::I((50 <= rsi && rsi <= 70) ? 5 : ((45 <= rsi && rsi < 50) || (70 < rsi && rsi <= 75)) ? 3 : 0);
    long long pullback = trend_up && -0.5 <= ext && ext <= 1.0 ? 15 : trend_up && 1.0 < ext && ext <= 2.0 ? 8 : 0;
    long long brk = breakout && vol_trend >= 1.2 ? 15 : 0;
    N setup = N::I(std::max(pullback, brk) + (vol_trend >= 1.2 ? 5 : vol_trend >= 1.0 ? 3 : 0) + (atr_ratio <= 0.9 ? 5 : 0));
    double room = (high180 - close) / atr;
    N roomp = N::I(close >= high180 || room >= 6 ? 20 : room >= 4 ? 14 : room >= 2 ? 8 : 3);
    N score = pyround(pysum({trend, momentum, setup, roomp}), 1);

    bool hot = rsi >= 80 || ext >= 3.5;
    std::string rating, no_plan;
    if(!trend_up) {
      rating = "AVOID";
      std::vector<std::string> bad;
      if(close <= sma50) bad.push_back("close under the 50 day average");
      if(close <= sma200) bad.push_back("close under the 200 day average");
      if(sma50 <= sma200) bad.push_back("50 day average under the 200 day (death cross)");
      if(!(sma50_slope > 0)) bad.push_back("50 day average falling");
      no_plan = "No uptrend: ";
      for(size_t i = 0; i < bad.size(); i++) no_plan += (i ? ", " : "") + bad[i];
    } else if(hot) {
      rating = "WATCH";
      no_plan = "Overheated (RSI " + py::f(rsi, 0) + ", " + py::f(ext, 1) + " ATR over the 21 day EMA): wait for a reset";
    } else if(score.v < s.min_score) {
      rating = "WATCH";
      no_plan = "Uptrend, but the score " + py::f(score.v, 0) + " is under " + py::f(s.min_score, 0);
    } else rating = (price - ema21) / atr <= 1.0 ? "BUY" : "PULLBACK";

    std::vector<std::string> reasons;
    if(close > sma50 && sma50 > sma200) reasons.push_back("above the 50 and 200 day averages");
    if(rs30 == rs30) reasons.push_back("30d " + py::pct(rs30, 0, true) + " vs BTC");
    if(breakout) reasons.push_back("broke the 55 day high");
    if(pullback == 15) reasons.push_back("pulled back to the 21 day EMA");
    if(vol_trend >= 1.2) reasons.push_back("volume up " + py::pct(vol_trend - 1, 0));
    reasons.push_back(close < high180 ? py::f(room, 1) + " ATR to the 180 day high" : "at a 180 day high");
    std::string rs;
    for(size_t i = 0; i < reasons.size(); i++) rs += (i ? "; " : "") + reasons[i];

    Obj macd_cross = Obj::none();
    for(int back = 1; back < 4; back++) {
      if((size_t)back + 1 > n) break;
      size_t a = n - back, b = n - back - 1;
      if(f.macd[a] < f.macd_signal[a] && f.macd[b] >= f.macd_signal[b]) { macd_cross = Obj::integer(back); break; }
    }
    Row row;
    Obj &r = row.r;
    r = Obj::new_dict();
    const py::Value *nm1 = snap.get("Name"), *nm2 = snap.get("name");
    auto truthy = [](const py::Value *v) { return v && ((v->kind == py::Value::STR && !v->s.empty()) || (v->kind == py::Value::FLOAT && v->f != 0)); };
    std::string name = truthy(nm1) ? nm1->s : truthy(nm2) ? nm2->s : "";
    auto V = [](const py::Value *v) -> Obj {
      if(!v) return Obj::none();
      switch(v->kind) {
        case py::Value::INT: return Obj::integer(v->i);
        case py::Value::FLOAT: return Obj::number(v->f);
        case py::Value::BOOL: return Obj::boolean(v->b);
        case py::Value::STR: return Obj::str(v->s);
        default: return Obj::none();
      }
    };
    r.set("Product", Obj::str(product)); r.set("Name", Obj::str(name)); r.set("Score", score.obj()); r.set("Rating", Obj::str(rating));
    r.set("No_Plan", Obj::str(no_plan)); r.set("Reasons", Obj::str(rs)); r.set("Price", Obj::number(price)); r.set("Close", Obj::number(close));
    r.set("Change_30d", Obj::number(r30)); r.set("Change_90d", Obj::number(r90)); r.set("RS_30", Obj::number(rs30)); r.set("RS_90", Obj::number(rs90));
    r.set("RSI_14", Obj::number(rsi)); r.set("ADX_14", Obj::number(f.adx14[L])); r.set("ATR", Obj::number(atr)); r.set("ATR_Pct", Obj::number(atr / close));
    r.set("EMA_21", Obj::number(ema21)); r.set("SMA_50", Obj::number(sma50)); r.set("SMA_200", Obj::number(sma200)); r.set("Ext_ATR", Obj::number(ext));
    r.set("High_55", Obj::number(high55)); r.set("High_180", Obj::number(high180)); r.set("Breakout", Obj::boolean(breakout));
    r.set("Volume_Trend", Obj::number(vol_trend)); r.set("ATR_Ratio", Obj::number(atr_ratio)); r.set("Trend_Speed", Obj::number(slope_atr));
    r.set("Volume_Rank", V(snap.get("Volume_Rank"))); r.set("Quote_Volume", V(snap.get("Quote_Volume")));
    r.set("Trend_Points", trend.obj()); r.set("Momentum_Points", pyround(momentum, 1).obj()); r.set("Setup_Points", setup.obj());
    r.set("Room_Points", roomp.obj()); r.set("Bars", Obj::integer((long long)n)); r.set("Data_Source", Obj::str(daily.source));
    Obj &x = row.last;
    x = Obj::new_dict();
    x.set("time", Obj::integer(close_time(f.time[L]))); x.set("close", Obj::number(close)); x.set("prev_close", Obj::number(f.close[P]));
    x.set("ema21", Obj::number(ema21)); x.set("prev_ema21", Obj::number(t.ema21[P])); x.set("sma50", Obj::number(sma50));
    x.set("sma200", Obj::number(sma200)); x.set("rsi", Obj::number(rsi)); x.set("rsi_max10", Obj::number(pd::max(f.rsi14, n >= 10 ? n - 10 : 0, n)));
    x.set("ext", Obj::number(ext)); x.set("macd_cross", macd_cross); x.set("sar", Obj::integer(f.sar_trend[L])); x.set("prev_sar", Obj::integer(f.sar_trend[P]));
    return row;
  }

  bool levels(const Row &row, int64_t now, Obj &out) override {
    double price = row.r.get("Price")->num(), atr = row.r.get("ATR")->num(), ema = row.r.get("EMA_21")->num();
    double entry = (price - ema) / atr <= 0.75 ? price : ema + 0.75 * atr;
    double a = pymin(N::F(atr), N::F(s.max_stop_pct * entry / 4.0)).v;
    double low = pymax(N::F(ema - 0.5 * a), N::F(entry - 1.25 * a)).v;
    if(low >= entry) low = entry - 0.75 * a;
    double add1 = entry - 1.75 * a, sma50 = row.r.get("SMA_50")->num();
    if(entry - 2.5 * a <= sma50 && sma50 <= entry - 1.25 * a) add1 = sma50;
    double add2 = pymin(N::F(add1 - 1.0 * a), N::F(entry - 3.0 * a)).v;
    double stop = add2 - 1.0 * a;
    double t1 = entry + 2 * a, h55 = row.r.get("High_55")->num(), h180 = row.r.get("High_180")->num();
    if(entry + 1.5 * a <= h55 && h55 <= entry + 3 * a) t1 = h55 * 0.995;
    double t2 = entry + 4 * a;
    if(entry + 3.5 * a <= h180 && h180 <= entry + 6 * a) t2 = h180 * 0.995;
    double t3 = entry + 7 * a;
    const Obj *ts = row.r.get("Trend_Speed");
    double tsv = ts && ts->truthy() ? ts->num() : 0;
    N speed = clamp(N::F(tsv), N::F(0.15), N::F(0.6));
    if(!(ts && ts->truthy())) speed = clamp(N::I(0), N::F(0.15), N::F(0.6));
    auto ceil_i = [](double x) { return N::I((long long)std::ceil(x)); };
    long long d1 = (long long)clamp(ceil_i((t1 - entry) / a / speed.v), N::I(3), N::I(45)).v;
    long long d2 = (long long)clamp(ceil_i((t2 - entry) / a / speed.v), N::I(d1 + 2), N::I(90)).v;
    long long d3 = (long long)clamp(ceil_i((t3 - entry) / a / speed.v), N::I(d2 + 3), N::I(150)).v;
    long long time_stop = (long long)clamp(N::I(2 * d1), N::I(14), N::I(60)).v;
    int buy_days = row.r.get("Rating")->text() == "BUY" ? s.buy_days : s.pullback_days;
    out = Obj::new_dict();
    out.set("entry_low", Obj::number(low)); out.set("entry_high", Obj::number(entry));
    out.set("entry_by", Obj::integer(next_close(now, buy_days))); out.set("entry_weight", Obj::number(0.5));
    Obj adds = Obj::new_list();
    for(auto pr : std::vector<std::pair<const char *, double>>{{"Average down 1", add1}, {"Average down 2", add2}}) {
      Obj a2 = Obj::new_list(); a2.push(Obj::str(pr.first)); a2.push(Obj::number(pr.second)); a2.push(Obj::number(0.25)); adds.push(a2);
    }
    out.set("adds", adds);
    out.set("stop", Obj::number(stop)); out.set("stop_rule", Obj::str("low")); out.set("stop_text", Obj::str("a trade at or under it sells everything"));
    Obj tg = Obj::new_list();
    struct T { const char *l; double p, part; long long d; };
    for(auto &x : std::vector<T>{{"Sell 1", t1, 1.0 / 3, d1}, {"Sell 2", t2, 0.5, d2}, {"Sell 3", t3, 1.0, d3}}) {
      Obj e = Obj::new_list(); e.push(Obj::str(x.l)); e.push(Obj::number(x.p)); e.push(Obj::number(x.part)); e.push(Obj::integer(next_close(now, x.d))); tg.push(e);
    }
    out.set("targets", tg);
    out.set("time_stop", Obj::integer(next_close(now, time_stop)));
    out.set("time_stop_text", Obj::str("sell everything if Sell 1 has not been reached by then"));
    out.set("max_hold", Obj::integer(next_close(now, std::min<long long>(d3 + 30, s.max_hold_days))));
    out.set("breakeven_after", Obj::integer(1));
    out.set("cooldown_days", Obj::integer(s.cooldown_days));
    return true;
  }

  std::vector<Warning> warnings(const Row &row, const Obj *plan, Ctx &ctx, int64_t) override {
    const Obj &x = row.last;
    int64_t t = x.get("time")->i;
    double c = x.get("close")->num();
    bool sold_one = plan && hit_any(*plan);
    std::vector<Warning> out;
    auto add = [&](const char *code, const char *level, const std::string &text) {
      Warning w; w.code = code; w.level = level; w.text = text; w.time = t; w.price = Obj::number(c); out.push_back(w);
    };
    double sma50 = x.get("sma50")->num(), sma200 = x.get("sma200")->num(), rsi = x.get("rsi")->num(), ext = x.get("ext")->num();
    if(c < sma50) add("below_sma50", "SELL", "Daily close " + py::g(c, 6) + " under the 50 day average " + py::g(sma50, 6) + ": the swing trend is broken");
    if(sma50 < sma200) add("death_cross", "SELL", "50 day average under the 200 day average (death cross)");
    if(c < x.get("ema21")->num() && x.get("prev_close")->num() < x.get("prev_ema21")->num()) {
      if(sold_one) add("below_ema21", "SELL", "Two daily closes under the 21 day EMA after Sell 1: sell the rest");
      else add("below_ema21", "TRIM", "Two daily closes under the 21 day EMA: momentum is fading");
    }
    if(rsi >= 80) add("rsi_hot", "TRIM", "RSI " + py::f(rsi, 0) + ": overbought, take some profit");
    if(ext >= 4) add("blowoff", "TRIM", py::f(ext, 1) + " ATR over the 21 day EMA: a blow-off move, take some profit");
    if(x.get("macd_cross")->truthy()) {
      bool hot = x.get("rsi_max10")->num() >= 70;
      add("macd_down", hot ? "TRIM" : "WATCH", std::string("MACD crossed under its signal") + (hot ? " after RSI 70+" : ""));
    }
    if(x.get("sar")->i < 0) add("sar_down", "WATCH", "Parabolic SAR is above the price");
    if(ctx.have_btc && row.r.get("Product")->text() != "BTC-USD") {
      if(ctx.btc_close < ctx.btc_sma200) add("btc_weak", "TRIM", "BTC closed under its 200 day average: market risk");
      else if(ctx.btc_close < ctx.btc_sma50) add("btc_weak", "WATCH", "BTC closed under its 50 day average");
    }
    return out;
  }
};

}  // namespace hold
}  // namespace oca

#endif  // __OCA_HOLD_TAM_H__
