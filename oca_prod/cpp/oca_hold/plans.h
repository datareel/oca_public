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
// plans.h: swing (TAM) and long hold (FAM) plans (oca_public python/oca_hold/plans.py's twin, the same plan book):
// creation, hour by hour tracking (the entry, the adds, the stop before the sell points, the sell points), the
// weekly stop (FAM), the model's warnings (WATCH / TRIM / SELL), the time limits, the plan book with its cooldowns.
// A plan is a Python-typed dict (py::Obj) so the book file is the same bytes. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_HOLD_PLANS_H__
#define __OCA_HOLD_PLANS_H__

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "py_fmt.h"
#include "pyobj.h"

namespace oca {
namespace hold {

using py::Obj;
namespace fs = std::filesystem;

const double FEE = 0.006, TRIM_PART = 1.0 / 3;
const int KEEP_CLOSED = 300;

inline bool active(const std::string &st) { return st == "WAITING" || st == "OPEN"; }

// et(ts).isoformat() of an instant: 2026-11-18T22:04:49-05:00
inline std::string iso(int64_t t) { return clock::to_et(t).stamp(); }
// when(text): an ISO time with its offset (or Z) -> the instant; INT64_MIN for '' / None
inline int64_t when(const std::string &s) {
  if(s.empty()) return INT64_MIN;
  int y, mo, d, h, mi, se;
  if(sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &se) != 6) return INT64_MIN;
  int64_t local = clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + se;
  size_t p = 19;
  if(p < s.size() && s[p] == '.') { p++; while(p < s.size() && isdigit((unsigned char)s[p])) p++; }
  if(p >= s.size() || s[p] == 'Z') return local;
  int sign = s[p] == '-' ? -1 : 1, oh = 0, om = 0;
  sscanf(s.c_str() + p + 1, "%2d:%2d", &oh, &om);
  return local - sign * (oh * 3600 + om * 60);
}
inline int64_t when(const Obj *o) { return o && o->kind == Obj::STR ? when(o->s) : INT64_MIN; }

// 'Fri Oct 30 2026 20:00 ET'
inline std::string fmt_time(const std::string &text, bool date_only = false) {
  int64_t t = when(text);
  if(t == INT64_MIN) return "";
  static const char *wd[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
  static const char *mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  clock::Local l = clock::to_et(t);
  char b[64];
  if(date_only) snprintf(b, sizeof(b), "%s %s %02u %04d", wd[l.weekday], mo[l.month - 1], l.day, l.year);
  else snprintf(b, sizeof(b), "%s %s %02u %04d %02d:%02d ET", wd[l.weekday], mo[l.month - 1], l.day, l.year, l.hour, l.minute);
  return b;
}

inline Obj num_or_none(const double *v) { return v ? Obj::number(*v) : Obj::none(); }
inline double fnum(const Obj &o, const char *k) { const Obj *v = o.get(k); return v ? v->num() : NAN; }
inline bool hit_any(const Obj &plan) {
  for(auto &t : plan.get("targets")->list) if(t.get("hit")->truthy()) return true;
  return false;
}

inline void event(Obj &plan, int64_t t, const std::string &kind, const std::string &text, const Obj &price) {
  Obj e = Obj::new_dict();
  e.set("time", Obj::str(iso(t))); e.set("kind", Obj::str(kind)); e.set("text", Obj::str(text));
  e.set("price", price.is_none() ? Obj::none() : Obj::number(price.num()));
  plan["events"].push(e);
}

inline Obj average_cost(const Obj &plan) {
  double fw = fnum(plan, "filled_weight");
  return fw > 0 ? Obj::number(fnum(plan, "cost") / fw) : Obj::none();
}

inline Obj result(const Obj &plan, const Obj &mark_in) {
  if(fnum(plan, "cost") <= 0) return Obj::none();
  Obj mark = mark_in.is_none() ? (plan.get("close_price") ? *plan.get("close_price") : Obj::none()) : mark_in;
  double m = mark.truthy() ? mark.num() : 0.0;
  double held_value = fnum(plan, "held") * m;
  return Obj::number((fnum(plan, "proceeds") + held_value) / fnum(plan, "cost") - 1);
}

inline void fill(Obj &plan, const std::string &label, double price, double weight, int64_t t) {
  plan.set("cost", Obj::number(fnum(plan, "cost") + weight * price));
  plan.set("filled_weight", Obj::number(fnum(plan, "filled_weight") + weight));
  plan.set("held", Obj::number(fnum(plan, "held") + weight));
  if(plan["status"].text() == "WAITING") { plan.set("status", Obj::str("OPEN")); plan.set("entered", Obj::str(iso(t))); }
  event(plan, t, "buy", label + ": bought " + py::pct(weight, 0) + " of the full size at " + py::g(price, 6), Obj::number(price));
}

inline double sell(Obj &plan, const std::string &label, double price, double part, int64_t t) {
  double qty = fnum(plan, "held") * part;
  double held = fnum(plan, "held") - qty;
  if(held < 1e-9) held = 0.0;
  plan.set("held", Obj::number(held));
  plan.set("proceeds", Obj::number(fnum(plan, "proceeds") + qty * price));
  event(plan, t, "sell", label + ": sold " + py::pct(part, 0) + " of the holding (" + py::pct(qty, 0) + " of the full size) at " + py::g(price, 6),
        Obj::number(price));
  return qty;
}

// close(plan, reason, price, time): what is still held is sold at the price
inline void close(Obj &plan, const std::string &reason, const Obj &price, int64_t t, const std::string &status = "CLOSED") {
  if(fnum(plan, "held") > 0 && !price.is_none()) sell(plan, reason, price.num(), 1.0, t);
  plan.set("status", Obj::str(status)); plan.set("closed", Obj::str(iso(t))); plan.set("close_reason", Obj::str(reason));
  plan.set("close_price", price.is_none() ? Obj::none() : Obj::number(price.num()));
  plan.set("result_pct", result(plan, price));
  event(plan, t, "close", reason, price);
}

// One hourly bar (US Eastern bar start t). false once the plan is no longer active.
inline bool bar(Obj &plan, int64_t t, double open_, double high, double low) {
  if(plan["status"].text() == "WAITING") {
    if(t > when(plan.get("entry_by"))) {
      close(plan, "Expired: the entry zone was not reached by the buy-by time", Obj::none(), when(plan.get("entry_by")), "EXPIRED");
      return false;
    }
    double eh = fnum(plan, "entry_high");
    if(low <= eh) fill(plan, "Entry", open_ < eh ? open_ : eh, fnum(plan, "entry_weight"), t);
  }
  if(plan["status"].text() != "OPEN") return true;
  if(!hit_any(plan))
    for(auto &add : plan["adds"].list)
      if(add.get("filled")->is_none() && low <= add.get("price")->num()) {
        add.set("filled", Obj::str(iso(t)));
        double ap = add.get("price")->num();
        fill(plan, add.get("label")->text(), open_ < ap ? open_ : ap, add.get("weight")->num(), t);
      }
  double cs = fnum(plan, "current_stop");
  if(plan["stop_rule"].text() == "low" && low <= cs) {
    close(plan, "Stop hit at " + py::g(cs, 6), Obj::number(open_ < cs ? open_ : cs), t, "STOPPED");
    return false;
  }
  int i = 0;
  for(auto &tg : plan["targets"].list) {
    i++;
    double tp = tg.get("price")->num();
    if(tg.get("hit")->is_none() && high >= tp) {
      tg.set("hit", Obj::str(iso(t)));
      sell(plan, tg.get("label")->text(), open_ > tp ? open_ : tp, tg.get("part")->num(), t);
      const Obj *ba = plan.get("breakeven_after");
      if(ba && ba->kind == Obj::INT && ba->i == i) {
        double stop = average_cost(plan).num() * (1 + 2 * FEE);
        if(stop > fnum(plan, "current_stop")) {
          plan.set("current_stop", Obj::number(stop));
          event(plan, t, "stop", "Stop raised to break-even " + py::g(stop, 6) + " after " + tg.get("label")->text(), Obj::number(stop));
        }
      }
    }
  }
  if(fnum(plan, "held") <= 0 && fnum(plan, "filled_weight") > 0) {
    close(plan, "Every sell point reached", Obj::none(), t, "CLOSED");
    return false;
  }
  return true;
}

struct HourBars { std::vector<int64_t> time; std::vector<double> open, high, low, close; size_t size() const { return time.size(); } };

inline int64_t floor_hour(int64_t t) { return t - ((t % 3600) + 3600) % 3600; }

inline void track(Obj &plan, const HourBars &b, int64_t now) {
  if(!active(plan["status"].text())) return;
  int64_t checked = when(plan.get("checked")), issued = when(plan.get("issued"));
  for(size_t k = 0; k < b.size(); k++) {
    int64_t t = b.time[k];
    if(t + 3600 <= checked || t < floor_hour(issued) + 3600) continue;
    if(!bar(plan, t, b.open[k], b.high[k], b.low[k])) break;
  }
  plan.set("checked", Obj::str(iso(now)));
}

struct WeekBars { std::vector<int64_t> label; std::vector<double> close; size_t size() const { return label.size(); } };

// FAM: the plan closes at the first weekly close below the stop after the entry
inline void weekly_stop(Obj &plan, const WeekBars &w) {
  if(plan["status"].text() != "OPEN" || plan["stop_rule"].text() != "weekly_close" || !w.size()) return;
  int64_t entered = when(plan.get("entered"));
  for(size_t k = 0; k < w.size(); k++) {
    int64_t t = w.label[k] + 86400;          // close_time(label)
    if(t <= entered || t <= when(plan.get("checked")) - 8 * 86400) continue;
    double c = w.close[k], cs = fnum(plan, "current_stop");
    if(c < cs) {
      close(plan, "Weekly close " + py::g(c, 6) + " below the stop " + py::g(cs, 6), Obj::number(c), t, "STOPPED");
      return;
    }
  }
}

// One model warning: {code, level, text, time (instant or none), price}
struct Warning { std::string code, level, text; int64_t time = INT64_MIN; Obj price; };

inline int64_t last_event_time(const Obj &plan, int64_t dflt) {
  int64_t m = INT64_MIN;
  bool any = false;
  for(auto &e : plan.get("events")->list) { int64_t t = when(e.get("time")); if(!any || t > m) { m = t; any = true; } }
  return any ? m : dflt;
}

inline void apply_warnings(Obj &plan, const std::vector<Warning> &warnings, int64_t now, double price) {
  if(!active(plan["status"].text())) return;
  Obj old = plan.get("warnings") && plan.get("warnings")->truthy() ? *plan.get("warnings") : Obj::new_dict();
  Obj current = Obj::new_dict();
  int64_t entered = when(plan.get("entered"));
  for(auto &w : warnings) {
    if(plan["status"].text() == "WAITING" && w.level == "TRIM") continue;
    if(entered != INT64_MIN && w.time != INT64_MIN && w.time <= entered) continue;
    const Obj *o = old.get(w.code);
    std::string since = o && o->get("since") && o->get("since")->truthy() ? o->get("since")->text() : iso(w.time != INT64_MIN ? w.time : now);
    Obj c = Obj::new_dict();
    c.set("level", Obj::str(w.level)); c.set("text", Obj::str(w.text)); c.set("since", Obj::str(since));
    current.set(w.code, c);
    if(!old.has(w.code)) event(plan, when(since), "warning", w.level + ": " + w.text, w.price);
  }
  plan.set("warnings", current);
  std::vector<std::string> new_trims;
  for(auto &kv : current.dict) {
    const Obj *o = old.get(kv.first);
    std::string ol = o && o->get("level") ? o->get("level")->text() : "";
    if(kv.second.get("level")->text() == "TRIM" && ol != "TRIM") new_trims.push_back(kv.first);
  }
  auto price_of = [&](const std::string &code) -> Obj { for(auto &w : warnings) if(w.code == code) return w.price; return Obj::none(); };
  if(plan["status"].text() == "OPEN" && !new_trims.empty() && fnum(plan, "held") > 0) {
    std::string k = new_trims[0];
    int64_t t = when(current.get(k)->get("since"));
    Obj p = price_of(k);
    bool pnone = p.is_none() || p.is_nan() || std::isinf(p.num());
    int64_t last = last_event_time(plan, t);
    double pv = pnone ? 0 : p.num();
    if(pnone || t < last) { t = now; pv = price; }
    sell(plan, "Trim (" + current.get(k)->get("text")->text() + ")", pv, TRIM_PART, t);
    Obj tr = Obj::new_dict();
    tr.set("time", Obj::str(iso(t))); tr.set("price", Obj::number(pv));
    Obj codes = Obj::new_list();
    for(auto &c : new_trims) codes.push(Obj::str(c));
    tr.set("codes", codes);
    plan.set("trimmed", tr);
  }
  const Obj *sv = nullptr;
  std::string scode;
  for(auto &kv : current.dict) if(kv.second.get("level")->text() == "SELL") { sv = &kv.second; scode = kv.first; break; }
  if(!sv) return;
  if(plan["status"].text() == "WAITING") {
    close(plan, "Cancelled before the entry: " + sv->get("text")->text(), Obj::none(), now, "CANCELLED");
    return;
  }
  std::string stime = sv->get("since")->text(), stext = sv->get("text")->text();
  int64_t t = stime.empty() ? now : when(stime);
  Obj p = price_of(scode);
  bool pnone = p.is_none() || p.is_nan() || std::isinf(p.num());
  int64_t last = last_event_time(plan, t);
  double pv = pnone ? 0 : p.num();
  if(pnone || t < last) { t = now; pv = price; }
  close(plan, "Sell signal: " + stext, Obj::number(pv), t, "SOLD");
}

inline void time_checks(Obj &plan, int64_t now, double price) {
  std::string st = plan["status"].text();
  if(st == "WAITING" && now > when(plan.get("entry_by"))) {
    close(plan, "Expired: the entry zone was not reached by the buy-by time", Obj::none(), when(plan.get("entry_by")), "EXPIRED");
  } else if(st == "OPEN") {
    int64_t stop_at = when(plan.get("time_stop"));
    if(stop_at != INT64_MIN && now >= stop_at && !hit_any(plan))
      close(plan, "Time stop: " + plan["targets"].list[0].get("label")->text() + " not reached by " + fmt_time(plan.get("time_stop")->text()),
            Obj::number(price), now, "SOLD");
    else if(now >= when(plan.get("max_hold")))
      close(plan, "Max hold reached (" + fmt_time(plan.get("max_hold")->text(), true) + ")", Obj::number(price), now, "SOLD");
  }
}

inline void update(Obj &plan, const HourBars *bars, const std::vector<Warning> &warnings, int64_t now, double price, const WeekBars *weekly) {
  if(bars) track(plan, *bars, now);
  if(weekly) weekly_stop(plan, *weekly);
  apply_warnings(plan, warnings, now, price);
  time_checks(plan, now, price);
  if(active(plan["status"].text())) plan.set("checked", Obj::str(iso(now)));
}

// ---- the plan book ----
inline Obj load_book(const std::string &path) {
  Obj book = Obj::new_dict();
  book.set("active", Obj::new_dict()); book.set("closed", Obj::new_list()); book.set("cooldown", Obj::new_dict());
  if(!fs::is_regular_file(path)) return book;
  try {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    Obj data = py::loads(ss.str());
    for(const char *k : {"active", "closed", "cooldown"}) {
      const Obj *v = data.get(k);
      if(v && v->kind == book[k].kind) book.set(k, *v);
    }
  } catch(...) {
    std::error_code ec;
    fs::rename(path, path.substr(0, path.size() - 5) + ".json.bad", ec);
  }
  return book;
}

inline Obj clean(const Obj &o) {     // clean_for_json: NaN / inf -> null
  Obj c = o;
  if(c.kind == Obj::FLOAT && !std::isfinite(c.f)) return Obj::none();
  for(auto &x : c.list) x = clean(x);
  for(auto &kv : c.dict) kv.second = clean(kv.second);
  return c;
}

inline void atomic_write(const std::string &path, const std::string &text) {
  fs::create_directories(fs::path(path).parent_path());
  std::string tmp = path + "." + std::to_string(getpid()) + ".tmp";
  { std::ofstream f(tmp, std::ios::binary); f << text; }
  fs::rename(tmp, path);
}

inline void save_book(const std::string &path, Obj &book) {
  Obj &closed = book["closed"];
  if(closed.list.size() > (size_t)KEEP_CLOSED) closed.list.resize(KEEP_CLOSED);
  atomic_write(path, clean(book).dumps(1));
}

inline bool broken(const Obj &plan) {
  std::string st = plan.get("status")->text();
  if(st == "STOPPED" || st == "SOLD") return true;
  const Obj *r = plan.get("close_reason");
  return st == "CANCELLED" && r && r->text().rfind("Cancelled before the entry:", 0) == 0;
}

inline void retire(Obj &book, int64_t now) {
  std::vector<std::string> done;
  for(auto &kv : book["active"].dict) if(!active(kv.second.get("status")->text())) done.push_back(kv.first);
  for(auto &p : done) {
    Obj plan = *book["active"].get(p);
    book["active"].pop(p);
    book["closed"].list.insert(book["closed"].list.begin(), plan);
    if(broken(plan)) {
      const Obj *cd = plan.get("cooldown_days");
      double days = cd ? cd->num() : 3;
      book["cooldown"].set(plan.get("product")->text(), Obj::str(iso(now + (int64_t)std::llround(days * 86400))));
    }
  }
  Obj keep = Obj::new_dict();
  for(auto &kv : book["cooldown"].dict) if(when(kv.second.text()) > now) keep.set(kv.first, kv.second);
  book.set("cooldown", keep);
}

inline bool cooling(const Obj &book, const std::string &product, int64_t now) {
  const Obj *c = book.get("cooldown")->get(product);
  int64_t until = c ? when(c->text()) : INT64_MIN;
  return until != INT64_MIN && until > now;
}

// action(plan, price): (status label, what to do now)
inline std::pair<std::string, std::string> action(const Obj &plan, const double *price) {
  std::string st = plan.get("status")->text();
  if(!active(st)) {
    const Obj *res = plan.get("result_pct");
    std::string tail = res && !res->is_none() ? " Result " + py::pct(res->num(), 1, true) + "." : "";
    return {st, plan.get("close_reason")->text() + " (" + fmt_time(plan.get("closed")->text()) + ")." + tail};
  }
  std::string worst;
  int wr = 0;
  for(auto &kv : plan.get("warnings")->dict) {
    std::string lv = kv.second.get("level")->text();
    int r = lv == "WATCH" ? 1 : lv == "TRIM" ? 2 : lv == "SELL" ? 3 : 0;
    if(worst.empty() || r > wr) { worst = lv; wr = r; }
  }
  if(st == "WAITING") {
    std::string zone = py::g(fnum(plan, "entry_low"), 6) + " to " + py::g(fnum(plan, "entry_high"), 6);
    if(price && *price <= fnum(plan, "entry_high"))
      return {"BUY NOW", "In the buy zone (" + zone + "): buy " + py::pct(fnum(plan, "entry_weight"), 0) + " of the full size by " +
                             fmt_time(plan.get("entry_by")->text()) + "."};
    return {"WAIT FOR ENTRY", "Buy " + py::pct(fnum(plan, "entry_weight"), 0) + " of the full size in the zone " + zone + " by " +
                                  fmt_time(plan.get("entry_by")->text()) + "; skip the trade if it is not reached by then."};
  }
  const Obj *nxt = nullptr;
  for(auto &t : plan.get("targets")->list) if(t.get("hit")->is_none()) { nxt = &t; break; }
  Obj avg = average_cost(plan);
  std::string held = avg.truthy() ? "Holding " + py::pct(fnum(plan, "held"), 0) + " of the full size at an average " + py::g(avg.num(), 6) : "Holding";
  if(worst == "TRIM") {
    const Obj *done = plan.get("trimmed");
    std::string took = done && done->truthy() ? " A third was sold at " + py::g(done->get("price")->num(), 6) + " on " + fmt_time(done->get("time")->text()) + "."
                                              : " Take some profit: sell about a third of what you hold now.";
    return {"TRIM", held + "." + took + " See the warnings."};
  }
  std::string step;
  const Obj *runner = plan.get("runner");
  if(nxt) step = "next: sell " + py::pct(nxt->get("part")->num(), 0) + " of the holding at " + py::g(nxt->get("price")->num(), 6) + " (" +
                 nxt->get("label")->text() + ", around " + fmt_time(nxt->get("eta")->text(), true) + ")";
  else step = runner && runner->truthy() ? "the rest rides: " + runner->text() : "every sell point reached";
  std::string stop = "stop " + py::g(fnum(plan, "current_stop"), 6) + (plan.get("stop_rule")->text() == "weekly_close" ? " on a weekly close" : "");
  return {"HOLD", held + "; " + step + "; " + stop + "."};
}

}  // namespace hold
}  // namespace oca

#endif  // __OCA_HOLD_PLANS_H__
