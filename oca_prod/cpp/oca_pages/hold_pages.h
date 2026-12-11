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
// hold_pages.h: the TAM / FAM pages (oca_public python/oca_hold report.py and public.py twins, byte for byte):
// the top 10 cards with each plan's entry, average-down levels, sell points with their dates, stop, time limits and
// sell warnings; plans still open from earlier lists; closed plans with their results; every analyzed coin; the
// watch list pages; and the open site's copy (render_public_top: OCA's own analysis only, the plan as percentages
// from the top of the entry zone, no prices, facts, market strip, plan history or reasons). hold.h includes this
// file before its Runner (it uses hold.h's Model, Ctx, Row and plans.h). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PAGES_HOLD_PAGES_H__
#define __OCA_PAGES_HOLD_PAGES_H__

#include <algorithm>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#include "htmlkit.h"
#include "plans.h"

namespace oca {
namespace hold {
namespace hp {

using pages::Col;
using pages::badge;
using pages::esc;
using pages::esc_s;
using pages::num;
using pages::opt;
using pages::price;

typedef std::pair<const Row *, const Obj *> Item;     // (analyzed row or null, plan or null)

inline int level_rank(const std::string &lv) { return lv == "WATCH" ? 1 : lv == "TRIM" ? 2 : lv == "SELL" ? 3 : 0; }
inline std::string level_badge(const std::string &lv) { return lv == "TRIM" ? "oca-warn" : lv == "SELL" ? "oca-sell" : ""; }
inline std::string rating_badge(const std::string &r) {
  if(r == "BUY" || r == "PULLBACK" || r == "ACCUMULATE") return "oca-buy";
  if(r == "WATCH") return "oca-warn";
  if(r == "AVOID") return "oca-sell";
  return "";
}
inline std::string status_badge(const std::string &s) {
  if(s == "BUY NOW" || s == "CLOSED") return "oca-buy";
  if(s == "HOLD") return "oca-hold";
  if(s == "TRIM") return "oca-warn";
  if(s == "SELL" || s == "STOPPED") return "oca-sell";
  return "";
}
inline const std::vector<Col> &CLOSED_COLUMNS() {
  static const std::vector<Col> v = {{"product", "Coin", "ticker"}, {"issued_text", "Issued", "text"}, {"closed_text", "Closed", "text"},
                                     {"status", "Result", "badge"}, {"result_pct", "Gain", "spct"}, {"close_reason", "Why", "wrap"}};
  return v;
}
inline const std::vector<Col> &SUMMARY_COLUMNS() {
  static const std::vector<Col> v = {{"Rank", "#", "int"}, {"Product", "Coin", "ticker"}, {"Score", "Score", "score"},
                                     {"Status", "Now", "badge"}, {"Price", "Price", "price"}, {"Entry_Zone", "Entry zone", "text"},
                                     {"Entry_By", "Buy by (ET)", "text"}, {"Stop", "Stop", "price"}, {"Sell_1", "Sell 1", "price"},
                                     {"Sell_1_ETA", "Sell 1 around", "text"}, {"Warning", "Warning", "wrap"}};
  return v;
}
inline const std::vector<Col> &PUBLIC_SUMMARY() {
  static const std::vector<Col> v = {{"Rank", "#", "int"}, {"Product", "Coin", "ticker"}, {"Score", "Score", "score"},
                                     {"Status", "Now", "badge"}, {"Zone", "Entry zone", "text"}, {"Entry_By", "Buy by (ET)", "text"},
                                     {"Stop", "Stop", "text"}, {"Sell_1", "Sell 1", "text"}, {"Sell_1_ETA", "Sell 1 around", "text"},
                                     {"Warning", "Warning", "wrap"}};
  return v;
}
inline const std::vector<Col> &PUBLIC_ANALYZED() {
  static const std::vector<Col> v = {{"Product", "Coin", "ticker"}, {"Score", "Score", "score"}, {"Rating", "Rating", "badge"},
                                     {"Top10", "In the top 10", "text"}};
  return v;
}

// ---- small helpers: Python's (row or {}).get(k) and `a or b` ----
inline const Obj *rget(const Item &it, const char *k) { return it.first ? it.first->r.get(k) : nullptr; }
inline const Obj *pget(const Item &it, const char *k) { return it.second ? it.second->get(k) : nullptr; }
inline bool tr(const Obj *o) { return o && o->truthy(); }
inline Obj val(const Obj *o) { return o ? *o : Obj::none(); }
inline std::string sv(const Obj *o) { return o && o->kind == Obj::STR ? o->s : ""; }
inline std::string from4(const std::string &s) { return s.size() > 4 ? s.substr(4) : ""; }
inline std::string ftime(const Obj *o, bool date_only = false) { return o && o->kind == Obj::STR ? fmt_time(o->s, date_only) : ""; }
inline Obj product_of(const Item &it) {
  const Obj *p = rget(it, "Product");
  if(tr(p)) return *p;
  return val(pget(it, "product"));
}
// P.action(plan, price): the price is None (no row, no Price) or the float
inline std::pair<std::string, std::string> act(const Obj &plan, const Obj *price_obj) {
  if(!price_obj || price_obj->is_none()) return action(plan, nullptr);
  double p = price_obj->num();
  return action(plan, &p);
}
inline std::string gain(const Obj *target, double base) {
  opt t = num(target);
  if(!t || !base || std::isnan(base)) return "";
  std::string cls = *t >= base ? "oca-up" : "oca-down";
  return " <span class=\"" + cls + "\">" + py::pct(*t / base - 1, 1, true) + "</span>";
}
inline std::vector<Obj> plan_warnings(const Obj &plan) {
  std::vector<Obj> v;
  const Obj *ws = plan.get("warnings");
  if(ws) for(auto &kv : ws->dict) v.push_back(kv.second);
  return v;
}
inline void sort_by_level(std::vector<Obj> &items) {
  std::stable_sort(items.begin(), items.end(), [](const Obj &a, const Obj &b) {
    return level_rank(sv(a.get("level"))) > level_rank(sv(b.get("level")));
  });
}
inline const Obj *worst_of(const std::vector<Obj> &items) {       // max(..., key=rank): the first of the highest
  const Obj *w = nullptr;
  int wr = 0;
  for(auto &x : items) { int r = level_rank(sv(x.get("level"))); if(!w || r > wr) { w = &x; wr = r; } }
  return w;
}

// ---- report.py ----
inline std::string warn_html(std::vector<Obj> items, const std::string &heading) {
  if(items.empty()) return "";
  sort_by_level(items);
  std::string lis;
  bool calm = true;
  for(auto &w : items) {
    std::string lv = sv(w.get("level"));
    std::string since = tr(w.get("since")) ? " <span class=\"oca-muted\">since " + esc_s(ftime(w.get("since"))) + "</span>" : "";
    lis += "<li>" + badge(lv, level_badge(lv)) + " " + esc(w.get("text")) + since + "</li>";
    if(lv != "WATCH") calm = false;
  }
  std::string cls = calm ? "oca-hp-warn oca-hp-calm" : "oca-dt-warn oca-hp-warn";
  std::string role = calm ? "" : " role=\"alert\"";
  return "<div class=\"" + cls + "\"" + role + "><b>" + esc_s(heading) + "</b><ul>" + lis + "</ul></div>";
}

inline std::string stop_note(const Obj &plan) { return sv(plan.get("stop_rule")) == "weekly_close" ? "weekly close" : "any trade"; }
inline std::string raised(const Obj &plan) { return fnum(plan, "current_stop") > fnum(plan, "stop") + 1e-12 ? " (raised to break-even)" : ""; }

inline std::string plan_grid(const Obj &plan) {
  double entry = fnum(plan, "entry_high");
  const Obj *filled = nullptr;
  for(auto &e : plan.get("events")->list)
    if(sv(e.get("kind")) == "buy" && sv(e.get("text")).rfind("Entry", 0) == 0) { filled = &e; break; }
  std::string entry_note = filled ? "<span>Bought " + esc_s(ftime(filled->get("time"))) + "</span>"
                                  : "<span>Buy by</span><em>" + esc_s(ftime(plan.get("entry_by"))) + "</em>";
  std::string adds;
  for(auto &a : plan.get("adds")->list) {
    std::string hit = tr(a.get("filled")) ? "<span class=\"oca-hp-hit\">bought " + esc_s(ftime(a.get("filled"))) + "</span>" : "";
    adds += "<li><b>" + esc(a.get("label")) + ": buy " + py::pct(fnum(a, "weight"), 0) + "</b> " + price(a.get("price")) + gain(a.get("price"), entry) + hit + "</li>";
  }
  std::string sells;
  for(auto &t : plan.get("targets")->list) {
    std::string when_text = tr(t.get("hit")) ? "reached " + ftime(t.get("hit")) : "around " + ftime(t.get("eta"));
    sells += "<li><b>" + esc(t.get("label")) + ": sell " + py::pct(fnum(t, "part"), 0) + " of the holding</b> " + price(t.get("price")) +
             gain(t.get("price"), entry) + "<span class=\"oca-hp-eta\">" + esc_s(when_text) + "</span></li>";
  }
  std::string runner = tr(plan.get("runner")) ? "<p class=\"oca-small oca-hp-runner\">" + esc(plan.get("runner")) + "</p>" : "";
  const Obj *st = plan.get("stop_text");
  return "<div class=\"oca-dt-plan oca-hp-plan\">\n"
         "<div class=\"oca-dt-buy\"><span>Entry: buy " + py::pct(fnum(plan, "entry_weight"), 0) + "</span><b>" + price(plan.get("entry_low")) +
         " &ndash; " + price(plan.get("entry_high")) + "</b>\n" + entry_note + "</div>\n"
         "<div class=\"oca-dt-stop\"><span>Stop (" + stop_note(plan) + ")" + raised(plan) + "</span><b>" + price(plan.get("current_stop")) + "</b>\n"
         "<span>" + (tr(st) ? esc(st) : "") + "</span></div>\n"
         "<div class=\"oca-hp-adds\"><span>Average down (only before " + esc(plan.get("targets")->list[0].get("label")) + ")</span><ol>" + adds + "</ol></div>\n"
         "<div class=\"oca-dt-sell\"><span>Sell points</span><ol>" + sells + "</ol>" + runner + "</div>\n"
         "</div>";
}

inline std::string reviews_li(const Obj &plan) {
  const Obj *rv = plan.get("reviews");
  if(!tr(rv)) return "";
  std::string o = "<li><span>Reviews</span> ";
  for(size_t i = 0; i < rv->list.size(); i++) { if(i) o += ", "; o += esc_s(ftime(&rv->list[i], true)); }
  return o + "</li>";
}

inline std::string times_html(const Obj &plan) {
  std::string items = "<li><span>Issued</span> " + esc_s(ftime(plan.get("issued"))) + " at " + price(plan.get("issued_price")) + "</li>";
  if(tr(plan.get("time_stop"))) {
    const Obj *t = plan.get("time_stop_text");
    items += "<li><span>Time stop</span> " + esc_s(ftime(plan.get("time_stop"))) + ": " + (tr(t) ? esc(t) : "") + "</li>";
  }
  items += "<li><span>Max hold</span> sell what is left by " + esc_s(ftime(plan.get("max_hold"))) + "</li>";
  items += reviews_li(plan);
  const Obj *notes = plan.get("notes");
  if(tr(notes)) for(auto &n : notes->list) items += "<li>" + esc(n) + "</li>";
  return "<ul class=\"oca-hp-times\">" + items + "</ul>";
}

inline std::string history_html(const Obj &plan) {
  const auto &ev = plan.get("events")->list;
  std::string lis;
  for(auto it = ev.rbegin(); it != ev.rend(); ++it) lis += "<li><span>" + esc_s(ftime(it->get("time"))) + "</span> " + esc(it->get("text")) + "</li>";
  return "<details class=\"oca-hp-log\"><summary>Plan history (" + std::to_string(ev.size()) + ")</summary><ol>" + lis + "</ol></details>";
}

inline std::string score_html(const Model &m, const opt &score) {
  if(!score) return "";
  return "<span class=\"oca-dt-score\" title=\"" + esc_s(m.score_help) + "\"><small>" + esc_s(m.card_label) + "</small> " + py::f(*score, 0) + "</span>";
}
inline std::string badges_of(const std::string &status, bool have_status, const Obj *rating) {
  return (have_status && !status.empty() ? badge(status, status_badge(status)) : "") +
         (tr(rating) ? badge(rating->pystr(), rating_badge(rating->pystr())) : "");
}

inline std::string card(const std::string &rank, const Item &it, const Model &m, const std::vector<Obj> &warnings_now) {
  Obj product = product_of(it);
  const Obj *nm = rget(it, "Name");
  Obj name = tr(nm) ? *nm : tr(pget(it, "name")) ? *pget(it, "name") : Obj::str("");
  const Obj *price_now = rget(it, "Price");
  opt score = num(rget(it, "Score"));
  const Obj *rating = rget(it, "Rating");
  std::pair<std::string, std::string> st;
  if(it.second) st = act(*it.second, price_now);
  std::vector<std::string> facts = {"Price " + price(price_now)};
  if(it.first) { auto f = m.facts(it.first->r); facts.insert(facts.end(), f.begin(), f.end()); }
  else facts.push_back("not analyzed this run");
  std::string fj;
  for(size_t i = 0; i < facts.size(); i++) { if(i) fj += " &middot; "; fj += facts[i]; }
  std::string head_rank = !rank.empty() ? "<span class=\"oca-dt-rank\">" + esc_s(rank) + "</span>" : "";
  std::string badges = badges_of(st.first, it.second != nullptr, rating);
  std::string body;
  if(it.second) {
    body = "<p class=\"oca-hp-now\"><b>Now:</b> " + esc_s(st.second) + "</p>" + plan_grid(*it.second) + times_html(*it.second) +
           warn_html(plan_warnings(*it.second), "Sell warnings") + history_html(*it.second);
  } else {
    const Obj *np = rget(it, "No_Plan");
    std::string why = tr(np) ? np->pystr() : "rated " + pages::str(rating) + ": no entry plan";
    body = "<p class=\"oca-hp-now\"><b>No entry plan:</b> " + esc_s(why) + "</p>" + warn_html(warnings_now, "If you hold it");
  }
  const Obj *rs = rget(it, "Reasons");
  Obj reasons = tr(rs) ? *rs : tr(pget(it, "reasons")) ? *pget(it, "reasons") : Obj::str("");
  return "<article class=\"oca-card oca-dt oca-hp\" id=\"oca-hp-" + esc(product) + "\">\n"
         "<div class=\"oca-dt-head\">" + head_rank + "<h3>" + esc(product) + "</h3><span class=\"oca-muted oca-dt-company\">" + esc(name) + "</span>\n" +
         score_html(m, score) + "</div>\n"
         "<div class=\"oca-badges\">" + badges + "</div>\n"
         "<p class=\"oca-small\">" + fj + "</p>\n" + body + "\n" +
         (reasons.truthy() ? "<p class=\"oca-small oca-why\">" + esc(reasons) + "</p>" : "") + "\n</article>";
}

inline std::vector<Obj> summary_rows(const std::vector<Item> &items) {
  std::vector<Obj> out;
  long long i = 1;
  for(auto &it : items) {
    Obj product = product_of(it);
    Obj rec = Obj::new_dict();
    rec.set("Rank", Obj::integer(i++)); rec.set("Product", product); rec.set("href", Obj::str("#oca-hp-" + product.pystr()));
    rec.set("Score", val(rget(it, "Score"))); rec.set("Price", val(rget(it, "Price")));
    if(it.second) {
      const Obj &plan = *it.second;
      auto st = act(plan, rec.get("Price"));
      const Obj &first = plan.get("targets")->list[0];
      auto ws = plan_warnings(plan);
      const Obj *worst = worst_of(ws);
      rec.set("Status", Obj::str(st.first));
      rec.set("Entry_Zone", Obj::str(py::g(fnum(plan, "entry_low"), 6) + " - " + py::g(fnum(plan, "entry_high"), 6)));
      rec.set("Entry_By", Obj::str(sv(plan.get("status")) == "WAITING" ? from4(ftime(plan.get("entry_by"))) : "bought"));
      rec.set("Stop", val(plan.get("current_stop"))); rec.set("Sell_1", val(first.get("price")));
      rec.set("Sell_1_ETA", Obj::str(tr(first.get("hit")) ? "reached" : from4(ftime(first.get("eta"), true))));
      rec.set("Warning", Obj::str(worst ? worst->get("level")->pystr() + ": " + worst->get("text")->pystr() : ""));
    } else {
      rec.set("Status", val(rget(it, "Rating")));
      const Obj *np = rget(it, "No_Plan");
      rec.set("Warning", tr(np) ? *np : Obj::str(""));
    }
    out.push_back(rec);
  }
  return out;
}

inline std::string closed_table(const Obj &closed, const std::string &table_id, size_t limit = 60) {
  std::vector<Obj> rows;
  for(size_t i = 0; i < closed.list.size() && i < limit; i++) {
    Obj r = closed.list[i];
    r.set("issued_text", Obj::str(from4(ftime(r.get("issued")))));
    r.set("closed_text", Obj::str(from4(ftime(r.get("closed")))));
    rows.push_back(r);
  }
  return pages::sortable_table(table_id, CLOSED_COLUMNS(), rows, "closed_text", true, true, "No closed plans yet.");
}

inline std::string scoreboard(const Obj &closed) {
  std::vector<double> done;
  for(auto &p : closed.list) { const Obj *r = p.get("result_pct"); if(r && !r->is_none()) done.push_back(r->num()); }
  if(done.empty()) return "";
  long long wins = 0;
  py::Sum sum;
  for(double r : done) { if(r > 0) wins++; sum.add(r); }
  double avg = sum.value() / (double)done.size();
  long long n = (long long)done.size();
  return "<div class=\"oca-stats\">" + badge(std::to_string(n) + " bought and closed", "") + badge(std::to_string(wins) + " wins", "oca-buy") +
         badge(std::to_string(n - wins) + " losses", "oca-sell") + badge("average " + py::pct(avg, 1, true), avg > 0 ? "oca-buy" : "oca-sell") + "</div>";
}

// the analyzed rows sorted by (-Score, Product)
inline std::vector<const Row *> analyzed_sorted(const std::vector<std::pair<std::string, Row>> &rows, bool public_or0) {
  std::vector<const Row *> v;
  for(auto &x : rows) v.push_back(&x.second);
  auto score = [&](const Row *r) {
    if(public_or0) { opt s = num(r->r.get("Score")); return s && *s ? *s : 0.0; }
    const Obj *s = r->r.get("Score");
    return s ? s->num() : NAN;
  };
  std::stable_sort(v.begin(), v.end(), [&](const Row *a, const Row *b) {
    double sa = -score(a), sb = -score(b);
    if(sa != sb) return sa < sb;
    return a->r.get("Product")->pystr() < b->r.get("Product")->pystr();
  });
  return v;
}

inline std::string still_section(const std::string &still_cards) {
  return "<h2 style=\"margin-top:22px\">Still open from earlier lists</h2><p class=\"oca-sub\">Plans that were "
         "bought while the coin was in the top 10. They stay here, with their sell points and warnings, "
         "until they close.</p><div class=\"oca-dt-grid oca-hp-grid\">" + still_cards + "</div>";
}

inline std::string render_top(const Model &m, const std::vector<Item> &picks, const std::vector<Item> &still, const Obj &closed,
                              const std::vector<std::pair<std::string, Row>> &rows, const std::vector<std::pair<std::string, std::string>> &failed,
                              const std::string &generated, const Ctx &ctx) {
  std::string cards, still_cards;
  for(size_t i = 0; i < picks.size(); i++) cards += card(std::to_string(i + 1), picks[i], m, {});
  for(auto &it : still) still_cards += card("", it, m, {});
  std::set<std::string> top;
  for(auto &it : picks) top.insert(it.first->r.get("Product")->pystr());
  std::vector<Obj> all_rows;
  for(const Row *r : analyzed_sorted(rows, false)) {
    Obj x = Obj::new_dict();
    for(auto &kv : r->r.dict) if(kv.first.empty() || kv.first[0] != '_') x.set(kv.first, kv.second);
    std::string p = r->r.get("Product")->pystr();
    x.set("href", top.count(p) ? Obj::str("#oca-hp-" + p) : Obj::none());
    all_rows.push_back(x);
  }
  std::string failed_note;
  if(!failed.empty()) {
    std::string listed;
    for(size_t i = 0; i < failed.size() && i < 30; i++) { if(i) listed += ", "; listed += failed[i].first + " (" + failed[i].second + ")"; }
    failed_note = "<p class=\"oca-small\">Not analyzed: " + esc_s(listed) + (failed.size() > 30 ? " ..." : "") + "</p>";
  }
  std::string still_html = still.empty() ? "" : still_section(still_cards);
  std::pair<std::string, std::string> detail("Reasons", "Why");
  std::string body = pages::crumbs({{m.title, ""}}) + "\n"
      "<h1>" + esc_s(m.title) + "</h1>\n" + m.intro_html() + "\n"
      "<p class=\"oca-runinfo\">Updated " + esc_s(generated) + " ET &middot; " + std::to_string(rows.size()) + " coins analyzed &middot; times are US Eastern</p>\n" +
      m.market_html(ctx) + "\n"
      "<h2 style=\"margin-top:22px\">Top " + std::to_string(picks.empty() ? 10 : picks.size()) + " " + esc_s(m.noun) + "</h2>\n" +
      pages::sortable_table("oca-" + m.key + "-top", SUMMARY_COLUMNS(), summary_rows(picks), "Rank", false, false,
                            "No coin scored high enough for a plan this run.") + "\n"
      "<div class=\"oca-dt-grid oca-hp-grid\">" + cards + "</div>\n" + still_html + "\n"
      "<h2 style=\"margin-top:22px\">Closed plans</h2>\n" + scoreboard(closed) + "\n" + closed_table(closed, "oca-" + m.key + "-closed") + "\n"
      "<h2 style=\"margin-top:22px\">Every analyzed coin</h2>\n" +
      pages::sortable_table("oca-" + m.key + "-all", m.table_columns, all_rows, "Score", true, true, "No coins.", &detail) + "\n" +
      failed_note + "\n" + m.notes_html() + "\n" + pages::TABLE_SCRIPT;
  return pages::fragment(m.key, body, m.product, m.product_long);
}

inline std::string render_watchlist(const Model &m, const WatchList &wl, Result &res, const Obj &book, const std::string &generated,
                                    Ctx &ctx, int64_t now) {
  std::vector<Item> items;
  for(auto &p : wl.products) items.push_back({res.row(p), book.get("active")->get(p)});
  auto key_score = [](const Item &it) { opt s = num(rget(it, "Score")); return -(s && *s ? *s : -1.0); };
  auto key_name = [](const Item &it) {
    const Obj *p = rget(it, "Product");
    if(tr(p)) return p->pystr();
    const Obj *q = pget(it, "product");
    return tr(q) ? q->pystr() : std::string();
  };
  std::stable_sort(items.begin(), items.end(), [&](const Item &a, const Item &b) {
    double sa = key_score(a), sb = key_score(b);
    if(sa != sb) return sa < sb;
    return key_name(a) < key_name(b);
  });
  std::string cards;
  for(size_t i = 0; i < items.size(); i++) {
    const Item &it = items[i];
    if(!it.first && !it.second) continue;
    std::vector<Obj> now_w;
    if(!it.second && it.first) {
      for(auto &w : const_cast<Model &>(m).warnings(*it.first, nullptr, ctx, now)) {
        Obj x = Obj::new_dict();
        x.set("code", Obj::str(w.code)); x.set("level", Obj::str(w.level)); x.set("text", Obj::str(w.text));
        x.set("since", w.time != INT64_MIN ? Obj::str(iso(w.time)) : Obj::none());
        now_w.push_back(x);
      }
    }
    cards += card(std::to_string(i + 1), it, m, now_w);
  }
  std::vector<std::string> missing;
  for(auto &p : wl.products) if(!res.row(p) && !book.get("active")->has(p)) missing.push_back(p);
  std::string missing_note;
  if(!missing.empty()) {
    std::string listed;
    for(size_t i = 0; i < missing.size(); i++) {
      std::string why = "no data";
      for(auto &f : res.failed) if(f.first == missing[i]) { why = f.second; break; }
      if(i) listed += ", ";
      listed += missing[i] + " (" + why + ")";
    }
    missing_note = "<p class=\"oca-note\">No analysis for " + esc_s(listed) + ". Check the symbols (Coinbase USD pairs) "
                   "and that the coin has enough history.</p>";
  }
  std::vector<Item> present;
  for(auto &it : items) if(it.first || it.second) present.push_back(it);
  std::string top_page = "../../../../screeners/" + m.key + "/reports/" + m.key + "_top10.html";
  const Obj &closed = *book.get("closed");
  std::string body = pages::crumbs({{m.title, top_page}, {wl.user + " watch lists", ""}, {wl.name, ""}}) + "\n"
      "<h1>" + esc_s(wl.name) + ": " + esc_s(m.title) + "</h1>\n"
      "<p class=\"oca-sub\">" + esc_s(m.watchlist_text) + " Watch list <b>" + esc_s(wl.stem) + "</b> of <b>" + esc_s(wl.user) + "</b>, " +
      std::to_string(wl.products.size()) + " coins.</p>\n"
      "<p class=\"oca-runinfo\">Updated " + esc_s(generated) + " ET &middot; times are US Eastern</p>\n" + m.market_html(ctx) + "\n" +
      pages::sortable_table("oca-" + m.key + "-wl", SUMMARY_COLUMNS(), summary_rows(present), "Rank", false, false) + "\n" + missing_note + "\n"
      "<div class=\"oca-dt-grid oca-hp-grid\">" + cards + "</div>\n"
      "<h2 style=\"margin-top:22px\">Closed plans</h2>\n" + scoreboard(closed) + "\n" + closed_table(closed, "oca-" + m.key + "-wl-closed") + "\n" +
      m.notes_html() + "\n" + pages::TABLE_SCRIPT;
  return pages::fragment(m.key + "-watchlist", body, m.product, m.product_long);
}

// ---- public.py: the open site's copy ----
inline bool public_enabled() {     // OCA_PUBLIC_FRAGMENTS=off skips the open site's copy
  const char *e = getenv("OCA_PUBLIC_FRAGMENTS");
  std::string v = e ? e : "on";
  size_t a = v.find_first_not_of(" \t\n\r"), b = v.find_last_not_of(" \t\n\r");
  v = a == std::string::npos ? "" : v.substr(a, b - a + 1);
  for(auto &c : v) c = (char)tolower((unsigned char)c);
  return !(v == "off" || v == "0" || v == "no" || v == "false");
}
inline std::string clean(const Obj *text) {        // '' when the text quotes a price or a vendor number
  static const std::regex number(R"(\d+\.\d|\$\s*\d|\d{3,})");
  std::string t = tr(text) ? text->pystr() : "";
  return std::regex_search(t, number) ? "" : t;
}
inline std::string clean_s(const std::string &t) { Obj o = Obj::str(t); return clean(&o); }
inline std::string rel(const Obj *value, double base) {
  opt v = num(value);
  return !v || !base || std::isnan(base) ? "&ndash;" : py::pct(*v / base - 1, 1, true);
}

inline std::string pub_plan_grid(const Obj &plan) {
  double top = fnum(plan, "entry_high");
  std::string hit = " <span class=\"oca-hp-hit\">bought</span>";
  std::string adds;
  for(auto &a : plan.get("adds")->list)
    adds += "<li><b>" + esc(a.get("label")) + ": buy " + py::pct(fnum(a, "weight"), 0) + "</b> " + rel(a.get("price"), top) + (tr(a.get("filled")) ? hit : "") + "</li>";
  std::string sells;
  for(auto &t : plan.get("targets")->list) {
    std::string w = tr(t.get("hit")) ? "reached " + ftime(t.get("hit")) : "around " + ftime(t.get("eta"));
    sells += "<li><b>" + esc(t.get("label")) + ": sell " + py::pct(fnum(t, "part"), 0) + " of the holding</b> " + rel(t.get("price"), top) +
             "<span class=\"oca-hp-eta\">" + esc_s(w) + "</span></li>";
  }
  bool bought = false;
  for(auto &e : plan.get("events")->list) if(sv(e.get("kind")) == "buy") { bought = true; break; }
  std::string entry = bought ? "<span>Bought</span>" : "<span>Buy by</span><em>" + esc_s(ftime(plan.get("entry_by"))) + "</em>";
  return "<div class=\"oca-dt-plan oca-hp-plan\">\n"
         "<div class=\"oca-dt-buy\"><span>Entry: buy " + py::pct(fnum(plan, "entry_weight"), 0) + "</span><b>zone " + rel(plan.get("entry_low"), top) +
         " to the top</b>\n" + entry + "</div>\n"
         "<div class=\"oca-dt-stop\"><span>Stop (" + stop_note(plan) + ")" + raised(plan) + "</span><b>" + rel(plan.get("current_stop"), top) + "</b></div>\n"
         "<div class=\"oca-hp-adds\"><span>Average down (only before " + esc(plan.get("targets")->list[0].get("label")) + ")</span><ol>" + adds + "</ol></div>\n"
         "<div class=\"oca-dt-sell\"><span>Sell points</span><ol>" + sells + "</ol></div>\n"
         "</div>";
}

inline std::string pub_times_html(const Obj &plan) {
  std::string items = "<li><span>Issued</span> " + esc_s(ftime(plan.get("issued"))) + "</li>";
  if(tr(plan.get("time_stop"))) items += "<li><span>Time stop</span> " + esc_s(ftime(plan.get("time_stop"))) + "</li>";
  items += "<li><span>Max hold</span> sell what is left by " + esc_s(ftime(plan.get("max_hold"))) + "</li>";
  items += reviews_li(plan);
  return "<ul class=\"oca-hp-times\">" + items + "</ul>";
}

inline std::string pub_warn_html(std::vector<Obj> items) {
  sort_by_level(items);
  std::string lis;
  for(auto &w : items) {
    std::string lv = sv(w.get("level"));
    std::string text = clean(w.get("text"));
    if(text.empty()) text = lv == "SELL" ? "Time to sell." : lv == "TRIM" ? "Time to trim." : "Watch it.";
    std::string since = tr(w.get("since")) ? " <span class=\"oca-muted\">since " + esc_s(ftime(w.get("since"))) + "</span>" : "";
    lis += "<li>" + badge(lv, level_badge(lv)) + " " + esc_s(text) + since + "</li>";
  }
  return lis.empty() ? "" : "<div class=\"oca-dt-warn oca-hp-warn\"><b>Sell warnings</b><ul>" + lis + "</ul></div>";
}

inline std::string pub_card(const std::string &rank, const Item &it, const Model &m) {
  Obj product = product_of(it);
  const Obj *nm = rget(it, "Name");
  Obj name = tr(nm) ? *nm : tr(pget(it, "name")) ? *pget(it, "name") : Obj::str("");
  opt score = num(rget(it, "Score"));
  const Obj *rating = rget(it, "Rating");
  std::pair<std::string, std::string> st;
  if(it.second) st = act(*it.second, rget(it, "Price"));
  std::string badges = badges_of(st.first, it.second != nullptr, rating);
  std::string head_rank = !rank.empty() ? "<span class=\"oca-dt-rank\">" + esc_s(rank) + "</span>" : "";
  std::string body;
  if(it.second) {
    std::string now = clean_s(st.second);
    body = (now.empty() ? "" : "<p class=\"oca-hp-now\"><b>Now:</b> " + esc_s(now) + "</p>") + pub_plan_grid(*it.second) + pub_times_html(*it.second) +
           pub_warn_html(plan_warnings(*it.second));
  } else {
    body = "<p class=\"oca-hp-now\"><b>No entry plan</b> (rated " + (tr(rating) ? esc(rating) : std::string("n/a")) + ")</p>";
  }
  return "<div class=\"oca-card oca-dt oca-hp\" id=\"oca-hp-" + esc(product) + "\">\n"
         "<div class=\"oca-dt-head\">" + head_rank + "<h3>" + esc(product) + "</h3><span class=\"oca-muted oca-dt-company\">" + esc(name) + "</span>\n" +
         score_html(m, score) + "</div>\n"
         "<div class=\"oca-badges\">" + badges + "</div>\n" + body + "</div>";
}

inline std::vector<Obj> pub_summary_rows(const std::vector<Item> &items) {
  std::vector<Obj> out;
  long long i = 1;
  for(auto &it : items) {
    Obj product = product_of(it);
    Obj rec = Obj::new_dict();
    opt score = num(rget(it, "Score"));
    rec.set("Rank", Obj::integer(i++)); rec.set("Product", product); rec.set("href", Obj::str("#oca-hp-" + product.pystr()));
    rec.set("Score", score ? Obj::number(*score) : Obj::none());
    if(it.second) {
      const Obj &plan = *it.second;
      auto st = act(plan, rget(it, "Price"));
      double top = fnum(plan, "entry_high");
      const Obj &first = plan.get("targets")->list[0];
      auto ws = plan_warnings(plan);
      sort_by_level(ws);
      const Obj *worst = ws.empty() ? nullptr : &ws[0];
      rec.set("Status", Obj::str(st.first));
      rec.set("Zone", Obj::str(rel(plan.get("entry_low"), top) + " to the top"));
      rec.set("Entry_By", Obj::str(sv(plan.get("status")) == "WAITING" ? from4(ftime(plan.get("entry_by"))) : "bought"));
      rec.set("Stop", Obj::str(rel(plan.get("current_stop"), top))); rec.set("Sell_1", Obj::str(rel(first.get("price"), top)));
      rec.set("Sell_1_ETA", Obj::str(tr(first.get("hit")) ? "reached" : from4(ftime(first.get("eta"), true))));
      std::string wt;
      if(worst) { std::string c = clean(worst->get("text")); wt = worst->get("level")->pystr() + ": " + (c.empty() ? "see the card" : c); }
      rec.set("Warning", Obj::str(wt));
    } else {
      rec.set("Status", val(rget(it, "Rating")));
      rec.set("Warning", Obj::str(clean(rget(it, "No_Plan"))));
    }
    out.push_back(rec);
  }
  return out;
}

inline std::string render_public_top(const Model &m, const std::vector<Item> &picks, const std::vector<Item> &still, const Obj &closed,
                                     const std::string &generated, const std::vector<std::pair<std::string, Row>> &rows) {
  std::string cards, still_cards;
  for(size_t i = 0; i < picks.size(); i++) cards += pub_card(std::to_string(i + 1), picks[i], m);
  for(auto &it : still) still_cards += pub_card("", it, m);
  std::vector<Obj> closed_rows;
  for(size_t i = 0; i < closed.list.size() && i < 60; i++) {
    const Obj &p = closed.list[i];
    Obj r = Obj::new_dict();
    r.set("product", val(p.get("product")));
    r.set("issued_text", Obj::str(from4(ftime(p.get("issued"))))); r.set("closed_text", Obj::str(from4(ftime(p.get("closed")))));
    r.set("status", val(p.get("status"))); r.set("result_pct", val(p.get("result_pct")));
    r.set("close_reason", Obj::str(clean(p.get("close_reason"))));
    closed_rows.push_back(r);
  }
  std::set<std::string> top;
  for(auto &it : picks) top.insert(product_of(it).pystr());
  std::vector<Obj> all_rows;
  for(const Row *r : analyzed_sorted(rows, true)) {
    Obj x = Obj::new_dict();
    opt s = num(r->r.get("Score"));
    x.set("Product", val(r->r.get("Product"))); x.set("Score", s ? Obj::number(*s) : Obj::none()); x.set("Rating", val(r->r.get("Rating")));
    x.set("Top10", Obj::str(top.count(r->r.get("Product")->pystr()) ? "yes" : ""));
    all_rows.push_back(x);
  }
  std::string still_html = still.empty() ? "" : still_section(still_cards);
  static const std::regex vendor(R"(\s*Fundamentals come from [A-Za-z.]+\.)");
  std::string notes = std::regex_replace(m.notes_html(), vendor, "");
  std::string body = pages::crumbs({{m.title, ""}}) + "\n"
      "<h1>" + esc_s(m.title) + "</h1>\n" + m.intro_html() + "\n"
      "<p class=\"oca-sub\">Each plan's levels are shown as percentages from the top of its entry zone, with its dates. Prices\n"
      "and charts are not shown here. Education and research only, not financial advice.</p>\n"
      "<p class=\"oca-runinfo\">Updated " + esc_s(generated) + " ET &middot; " + std::to_string(rows.size()) + " coins analyzed &middot; times are US Eastern</p>\n"
      "<h2 style=\"margin-top:22px\">Top " + std::to_string(picks.empty() ? 10 : picks.size()) + " " + esc_s(m.noun) + "</h2>\n" +
      pages::sortable_table("oca-" + m.key + "-top", PUBLIC_SUMMARY(), pub_summary_rows(picks), "Rank", false, false,
                            "No coin scored high enough for a plan this run.") + "\n"
      "<div class=\"oca-dt-grid oca-hp-grid\">" + cards + "</div>\n" + still_html + "\n"
      "<h2 style=\"margin-top:22px\">Closed plans</h2>\n" + scoreboard(closed) + "\n" +
      pages::sortable_table("oca-" + m.key + "-closed", CLOSED_COLUMNS(), closed_rows, "closed_text", true, true, "No closed plans yet.") + "\n"
      "<h2 style=\"margin-top:22px\">Every analyzed coin</h2>\n" +
      pages::sortable_table("oca-" + m.key + "-all", PUBLIC_ANALYZED(), all_rows, "Score") + "\n" + notes + "\n" + pages::TABLE_SCRIPT;
  return pages::fragment(m.key, body, m.product, m.product_long);
}

}  // namespace hp
}  // namespace hold
}  // namespace oca

#endif  // __OCA_PAGES_HOLD_PAGES_H__
