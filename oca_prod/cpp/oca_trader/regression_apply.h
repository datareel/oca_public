// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/20/2026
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
// regression_apply.h: the CIP regression corrections in the trader, only when the owner turned them on (oca_public
// oca_regression/human.py + apply.apply_row's twin): $OCA_DATA/db/regression/cip/human.json {"apply", "strength",
// "freeze", "reason"} and frozen.json. No file, an unreadable one or apply false: the plan as CIP wrote it. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_REGRESSION_APPLY_H__
#define __OCA_TRADER_REGRESSION_APPLY_H__

#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_regression/regression.h"

namespace oca {
namespace trader {
namespace regapply {

using py::Obj;
namespace rg = oca::regression;

struct Override { bool apply = false, freeze = false; double strength = 1.0; std::string reason; };

inline std::string override_file(const std::string &data_dir, const std::string &name) { return data_dir + "/db/regression/cip/" + name; }

inline bool read_obj(const std::string &path, Obj &out, std::string &err, bool &missing) {
  missing = false;
  std::ifstream in(path);
  if(!in) { missing = true; return false; }
  std::stringstream ss;
  ss << in.rdbuf();
  try { out = py::loads(ss.str()); return true; } catch(const std::exception &e) { err = e.what(); return false; }
}

inline Override load(const std::string &data_dir) {
  Override o;
  Obj d;
  std::string err;
  bool missing;
  if(!read_obj(override_file(data_dir, "human.json"), d, err, missing) || d.kind != Obj::DICT) return o;
  const Obj *a = d.get("apply"), *f = d.get("freeze"), *r = d.get("reason");
  o.apply = a && a->kind == Obj::BOOL && a->b;
  o.freeze = f && f->kind == Obj::BOOL && f->b;
  rg::opt s = rg::num(d.get("strength"));
  o.strength = s ? rg::clamp(*s, 0.0, 1.0) : 1.0;
  o.reason = r && r->truthy() ? r->pystr() : "";
  return o;
}

inline std::string note(const Override &o) {
  if(!o.apply) return "not applied (turned off)";
  std::vector<std::string> parts;
  if(o.freeze) parts.push_back("frozen fit");
  if(o.strength < 1) parts.push_back("strength " + py::f(o.strength, 2));
  if(parts.empty()) parts.push_back("on");
  std::string s;
  for(size_t i = 0; i < parts.size(); i++) s += (i ? ", " : "") + parts[i];
  return "human: " + s + (o.reason.empty() ? "" : " (" + o.reason + ")");
}

// store.read_path: (fit, '') or ({}, why not)
inline Obj read_path(const std::string &path, int64_t now, double max_age_hours, std::string &why) {
  Obj doc;
  std::string err;
  bool missing;
  if(!read_obj(path, doc, err, missing)) { why = missing ? "no corrections file yet" : "unreadable corrections file: " + err; return Obj(); }
  const Obj *sc = doc.get("schema"), *md = doc.get("model");
  if(doc.kind != Obj::DICT || !sc || sc->kind != Obj::INT || sc->i != rg::SCHEMA || !md || md->text() != "cip") {
    why = "corrections file of another schema or model";
    return Obj();
  }
  std::string gen = doc.get("generated") ? doc.get("generated")->pystr() : "";
  int y, mo, d, h, mi, s, oh = 0, om = 0;
  char sign = '+';
  if(sscanf(gen.c_str(), "%d-%d-%dT%d:%d:%d%c%d:%d", &y, &mo, &d, &h, &mi, &s, &sign, &oh, &om) < 6) {
    why = "corrections file without a time";
    return Obj();
  }
  int64_t made = clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + s - (sign == '-' ? -1 : 1) * (oh * 3600 + om * 60);
  double age = (double)(now - made) / 3600;
  if(age > max_age_hours) { why = "corrections are " + py::f(age, 0) + " h old (over " + py::f(max_age_hours, 0) + " h): not used"; return Obj(); }
  if(age < -1) { why = "corrections file from the future (clock?)"; return Obj(); }
  why.clear();
  return doc;
}

inline Obj scale(const Obj &fit, double strength) {
  if(strength >= 1) return fit;
  Obj out = fit;
  Obj *lst = out.getp("list");
  if(!lst || !lst->truthy() || lst->kind != Obj::DICT) return out;
  if(rg::num(lst->get("score_offset"))) lst->set("score_offset", Obj::number(lst->get("score_offset")->num() * strength));
  for(const char *k : {"dip_factor", "target_factor", "stop_factor"}) {
    rg::opt f = rg::num(lst->get(k));
    if(f) lst->set(k, Obj::number(1 + (*f - 1) * strength));
  }
  if(Obj *fs = lst->getp("features"))
    for(auto &kv : fs->dict)
      if(kv.second.kind == Obj::DICT && rg::num(kv.second.get("points_per_sd")))
        kv.second.set("points_per_sd", Obj::number(kv.second.get("points_per_sd")->num() * strength));
  return out;
}

// cip_corrections: the fit to apply (none when off) and the source in words ('' when off)
inline Obj cip_corrections(const std::string &data_dir, int64_t now, std::string &source) {
  Override o = load(data_dir);
  source.clear();
  if(!o.apply) return Obj();
  std::string why;
  Obj doc = o.freeze ? read_path(override_file(data_dir, "frozen.json"), now, std::numeric_limits<double>::infinity(), why)
                     : read_path(data_dir + "/var/oca_regression/cip/corrections.json", now, rg::MAX_AGE_HOURS, why);
  if(!why.empty()) {
    if(o.freeze) why = "frozen fit: " + why;
    if(why.find(" h old ") != std::string::npos) why = "the fit is over " + py::f(rg::MAX_AGE_HOURS, 0) + " h old: not used";   // one line, not one an hour
    source = "none (" + why + "); " + note(o);
    return Obj();
  }
  const Obj *g = doc.get("generated"), *h = doc.get("host");
  source = "CIP fit of " + (g ? g->pystr() : "None") + " (" + (h ? h->pystr() : "None") + "); " + note(o);
  return scale(doc, o.strength);
}

// apply.apply_row: the row with Regression_Adj, a corrected Day_Trade_Score and the level factors around Buy_Start
inline Obj apply_row(const Obj &fit, const Obj &row) {
  Obj out = row;
  auto aw = rg::score_adjustment(fit, row);
  std::string why;
  for(size_t i = 0; i < aw.second.size(); i++) why += (i ? "; " : "") + aw.second[i];
  rg::opt score = rg::num(row.get("Day_Trade_Score"));
  out.set("Regression_Adj", Obj::number(aw.first));
  out.set("Regression_Why", Obj::str(why));
  if(score) out.set("Day_Trade_Score", Obj::number(py::round(*score + aw.first, 1)));
  const Obj *lp = fit.get("list");
  Obj lst = lp && lp->truthy() ? *lp : Obj::new_dict();
  auto factor = [&](const char *k) { const Obj *v = lst.get(k); return v ? v->num() : 1.0; };
  rg::opt ref = rg::num(row.get("Reference_Price")), buy = rg::num(row.get("Buy_Start"));
  if(ref && buy) {
    double nb = *ref - (*ref - *buy) * factor("dip_factor");
    out.set("Buy_Start", Obj::number(nb));
    for(const char *k : {"Sell_Target_1", "Sell_Target_2", "Sell_Target_3", "Sell_Target_4"}) {
      rg::opt t = rg::num(row.get(k));
      if(t) out.set(k, Obj::number(nb + (*t - *buy) * factor("target_factor")));
    }
    rg::opt stop = rg::num(row.get("Stop_Exit"));
    if(stop) out.set("Stop_Exit", Obj::number(nb - (*buy - *stop) * factor("stop_factor")));
  }
  return out;
}

}  // namespace regapply
}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_REGRESSION_APPLY_H__
